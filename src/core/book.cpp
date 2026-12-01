#include "core/book.h"

#include "core/util.h"
#include "core/zip.h"

#include <algorithm>
#include <fstream>
#include <map>

namespace Reader
{
	// ---- Book ----

	void Book::Finish()
	{
		charsBefore.assign(paras.size() + 1, 0);
		for (std::size_t i = 0; i < paras.size(); ++i) charsBefore[i + 1] = charsBefore[i] + int(CodePoints(paras[i].text)) + 1;
		if (chapterStarts.empty() || chapterStarts.front() != 0) chapterStarts.insert(chapterStarts.begin(), 0);
		std::sort(chapterStarts.begin(), chapterStarts.end());
		chapterStarts.erase(std::unique(chapterStarts.begin(), chapterStarts.end()), chapterStarts.end());
		const int last = std::max(0, int(paras.size()) - 1);
		for (auto& c : chapterStarts) c = std::min(c, last);
		chapterStarts.erase(std::unique(chapterStarts.begin(), chapterStarts.end()), chapterStarts.end());
		for (auto& t : toc) t.para = std::clamp(t.para, 0, last);
	}

	double Book::Fraction(int a_para) const
	{
		if (charsBefore.size() < 2 || charsBefore.back() == 0) return 0.0;
		const int p = std::clamp(a_para, 0, int(charsBefore.size()) - 1);
		return double(charsBefore[std::size_t(p)]) / double(charsBefore.back());
	}

	int Book::TocIndexFor(int a_para) const
	{
		int best = -1;
		for (int i = 0; i < int(toc.size()); ++i) {
			if (toc[std::size_t(i)].para <= a_para && (best < 0 || toc[std::size_t(i)].para >= toc[std::size_t(best)].para)) best = i;
		}
		return best;
	}

	namespace
	{
		// ---- long paragraphs ----

		std::size_t CutPoint(const std::string& t, std::size_t a_max)
		{
			// the last sentence end in the second half of the window, else the last space, else a code point boundary
			const std::size_t lo = a_max / 2;
			for (std::size_t i = a_max; i > lo; --i) {
				const char c = t[i - 1];
				if ((c == '.' || c == '!' || c == '?' || c == ';') && i < t.size() && t[i] == ' ') return i;
			}
			for (std::size_t i = a_max; i > lo; --i)
				if (t[i] == ' ') return i;
			std::size_t i = a_max;
			while (i > 0 && (static_cast<unsigned char>(t[i]) & 0xC0) == 0x80) --i;
			return i;
		}

		// appends a paragraph, split when long; returns the index of its first piece
		int Append(Book& b, Para p)
		{
			const int first = int(b.paras.size());
			while (p.kind == Para::kText && p.text.size() > kMaxParaBytes) {
				const auto cut = CutPoint(p.text, kMaxParaBytes);
				b.paras.push_back({ Trim(p.text.substr(0, cut)), Para::kText });
				p.text = Trim(p.text.substr(cut));
			}
			if (!p.text.empty()) b.paras.push_back(std::move(p));
			return first;
		}

		// ---- EPUB package ----

		struct Item
		{
			std::string href, type, props;
		};

		struct Package
		{
			std::string                 opf;  // path of the .opf file
			std::string                 title, author, language;
			std::map<std::string, Item> items;  // by id, href resolved to an archive path
			std::vector<std::string>    spine;  // archive paths in reading order
			std::string                 ncx, nav, cover;
		};

		std::string Container(const Zip& z)
		{
			if (const auto c = z.Read("META-INF/container.xml")) {
				for (const auto& t : Tokenize(*c)) {
					if (t.kind != Token::Kind::kText && t.name == "rootfile") {
						const auto path = t.Attr("full-path");
						if (!path.empty() && z.Has(path)) return path;
					}
				}
			}
			for (const auto& n : z.Names())
				if (EndsWith(Lower(n), ".opf")) return n;
			return {};
		}

		bool ReadPackage(const Zip& z, Package& p)
		{
			p.opf = Container(z);
			if (p.opf.empty()) return false;
			const auto opf = z.Read(p.opf);
			if (!opf) return false;
			const auto  tokens = Tokenize(*opf);
			std::string capture, text, coverId;
			std::vector<std::string> creators;
			std::vector<std::string> spineIds;
			for (const auto& t : tokens) {
				if (t.kind == Token::Kind::kText) {
					if (!capture.empty()) text += t.text;
					continue;
				}
				if (t.kind == Token::Kind::kClose) {
					if (!capture.empty() && t.name == capture) {
						auto v = Collapse(CleanText(text));
						if (capture == "title" && p.title.empty()) p.title = v;
						else if (capture == "creator" && !v.empty()) creators.push_back(v);
						else if (capture == "language" && p.language.empty()) p.language = v;
						capture.clear();
					}
					continue;
				}
				const auto& n = t.name;
				if ((n == "title" || n == "creator" || n == "language") && t.qname.rfind("dc:", 0) == 0 && t.kind == Token::Kind::kOpen) {
					capture = n;
					text.clear();
				} else if (n == "meta" && Lower(t.Attr("name")) == "cover") {
					coverId = t.Attr("content");
				} else if (n == "item") {
					Item it{ ResolveHref(p.opf, t.Attr("href")), Lower(t.Attr("media-type")), Lower(t.Attr("properties")) };
					p.items[t.Attr("id")] = it;
					if (it.props.find("cover-image") != std::string::npos && p.cover.empty()) p.cover = it.href;
					if (it.props.find("nav") != std::string::npos && p.nav.empty()) p.nav = it.href;
				} else if (n == "spine") {
					p.ncx = t.Attr("toc");
				} else if (n == "itemref") {
					if (Lower(t.Attr("linear")) != "no") spineIds.push_back(t.Attr("idref"));
				}
			}
			if (creators.size() > 2) creators.resize(2);
			for (const auto& c : creators) p.author += (p.author.empty() ? "" : ", ") + c;
			for (const auto& id : spineIds) {
				const auto it = p.items.find(id);
				if (it != p.items.end() && z.Has(it->second.href)) p.spine.push_back(it->second.href);
			}
			if (!p.ncx.empty()) {
				const auto it = p.items.find(p.ncx);
				p.ncx = it != p.items.end() ? it->second.href : std::string();
			}
			if (p.ncx.empty()) {
				for (const auto& [id, it] : p.items)
					if (it.type == "application/x-dtbncx+xml") p.ncx = it.href;
			}
			// the cover: EPUB 3 property, EPUB 2 <meta name="cover">, an image named "cover", or the picture on the
			// first page when that page is a cover page
			auto isImage = [](const Item& it) { return it.type.rfind("image/", 0) == 0 && it.type != "image/svg+xml"; };
			if (p.cover.empty() && !coverId.empty()) {
				if (const auto it = p.items.find(coverId); it != p.items.end() && isImage(it->second)) p.cover = it->second.href;
				else if (z.Has(ResolveHref(p.opf, coverId))) p.cover = ResolveHref(p.opf, coverId);
			}
			if (p.cover.empty()) {
				for (const auto& [id, it] : p.items) {
					if (isImage(it) && (Lower(id).find("cover") != std::string::npos || Lower(it.href).find("cover") != std::string::npos)) {
						p.cover = it.href;
						break;
					}
				}
			}
			if (p.cover.empty() && !p.spine.empty()) {
				if (const auto first = z.Read(p.spine.front(), 1u << 20)) {
					const bool coverPage = Lower(p.spine.front()).find("cover") != std::string::npos || first->size() < 4000;
					for (const auto& t : Tokenize(*first)) {
						if (!coverPage || t.kind == Token::Kind::kText || t.kind == Token::Kind::kClose) continue;
						auto src = t.name == "img" ? t.Attr("src") : t.name == "image" ? t.Attr("xlink:href") : std::string();
						if (t.name == "image" && src.empty()) src = t.Attr("href");
						if (!src.empty()) {
							p.cover = ResolveHref(p.spine.front(), src);
							break;
						}
					}
				}
			}
			if (!p.cover.empty() && !z.Has(p.cover)) p.cover.clear();
			return !p.spine.empty();
		}

		struct RawToc
		{
			std::string title, target;  // target: archive path [+ "#" fragment]
			int         depth = 0;
		};

		std::vector<RawToc> ReadNav(const Zip& z, const std::string& a_nav)
		{
			std::vector<RawToc> out;
			const auto          doc = z.Read(a_nav, 8u << 20);
			if (!doc) return out;
			const auto tokens = Tokenize(*doc);
			// the <nav epub:type="toc">, else the first <nav>
			bool hasTocNav = false;
			for (const auto& t : tokens)
				if (t.kind == Token::Kind::kOpen && t.name == "nav" && Lower(t.Attr("epub:type")).find("toc") != std::string::npos) hasTocNav = true;
			int         navDepth = 0, ol = 0, inA = 0;
			bool        inToc = false, done = false;
			std::string text, href;
			for (const auto& t : tokens) {
				if (done) break;
				if (t.kind == Token::Kind::kText) {
					if (inA) text += t.text;
					continue;
				}
				if (t.name == "nav") {
					if (t.kind == Token::Kind::kOpen) {
						++navDepth;
						if (!inToc && (!hasTocNav || Lower(t.Attr("epub:type")).find("toc") != std::string::npos)) inToc = true;
					} else if (t.kind == Token::Kind::kClose) {
						--navDepth;
						if (inToc && navDepth == 0) done = true;
					}
					continue;
				}
				if (!inToc) continue;
				if (t.name == "ol" || t.name == "ul") {
					ol += t.kind == Token::Kind::kOpen ? 1 : t.kind == Token::Kind::kClose ? -1 : 0;
				} else if (t.name == "a" || t.name == "span") {
					if (t.kind == Token::Kind::kOpen) {
						if (!inA) {
							text.clear();
							href = t.name == "a" ? t.Attr("href") : std::string();
						}
						++inA;
					} else if (t.kind == Token::Kind::kClose && inA) {
						if (--inA == 0 && !href.empty()) {
							std::string frag;
							const auto  path = ResolveHref(a_nav, href, &frag);
							out.push_back({ Collapse(CleanText(text)), frag.empty() ? path : path + "#" + frag, std::max(0, ol - 1) });
						}
					}
				}
			}
			return out;
		}

		std::vector<RawToc> ReadNcx(const Zip& z, const std::string& a_ncx)
		{
			std::vector<RawToc> out;
			const auto          doc = z.Read(a_ncx, 8u << 20);
			if (!doc) return out;
			int                 depth = 0;
			bool                inLabel = false;
			std::vector<std::size_t> open;  // out index of each open navPoint
			std::string         text;
			for (const auto& t : Tokenize(*doc)) {
				if (t.kind == Token::Kind::kText) {
					if (inLabel) text += t.text;
					continue;
				}
				if (t.name == "navpoint") {
					if (t.kind == Token::Kind::kOpen) {
						open.push_back(out.size());
						out.push_back({ "", "", depth++ });
					} else if (t.kind == Token::Kind::kClose && depth > 0) {
						--depth;
						open.pop_back();
					}
				} else if (t.name == "navlabel" && !open.empty()) {
					if (t.kind == Token::Kind::kOpen) {
						inLabel = true;
						text.clear();
					} else if (t.kind == Token::Kind::kClose) {
						inLabel = false;
						if (out[open.back()].title.empty()) out[open.back()].title = Collapse(CleanText(text));
					}
				} else if (t.name == "content" && !open.empty() && out[open.back()].target.empty()) {
					std::string frag;
					const auto  path = ResolveHref(a_ncx, t.Attr("src"), &frag);
					out[open.back()].target = frag.empty() ? path : path + "#" + frag;
				}
			}
			std::erase_if(out, [](const RawToc& r) { return r.target.empty(); });
			return out;
		}

		// ---- TXT ----

		bool IsChapterLine(const std::string& a_line)
		{
			if (a_line.empty() || CodePoints(a_line) > 70) return false;
			const auto l = Lower(a_line);
			static const char* kWords[] = { "kapitel", "chapter", "teil ", "part ", "buch ", "book ", "prolog", "epilog", "einleitung",
				"vorwort", "nachwort", "introduction", "preface", "akt ", "act ", "abschnitt", "section " };
			for (const char* w : kWords) {
				const std::string_view sw(w);
				if (StartsWith(l, sw)) {
					// "Kapitel 3", "Chapter IV: ...", "Prolog": the word alone or followed by a number / space / punctuation
					if (l.size() == sw.size() || sw.back() == ' ') return true;
					const char c = l[sw.size()];
					if (c == ' ' || c == ':' || c == '.' || c == '-' || (c >= '0' && c <= '9')) return true;
				}
			}
			// "IV", "IV.", "12", "12." alone
			const auto t = Trim(a_line);
			std::string core = t.size() > 1 && t.back() == '.' ? t.substr(0, t.size() - 1) : t;
			if (core.empty() || core.size() > 6) return false;
			if (std::all_of(core.begin(), core.end(), [](char c) { return c >= '0' && c <= '9'; })) return true;
			return std::all_of(core.begin(), core.end(), [](char c) { return std::string_view("IVXLC").find(c) != std::string_view::npos; });
		}

		std::string HeaderValue(const std::string& a_text, std::string_view a_key)
		{
			// Project Gutenberg: "Title: ...", "Author: ..." in the first lines
			const auto head = a_text.substr(0, std::min<std::size_t>(a_text.size(), 6000));
			for (const auto& line : Split(head, '\n')) {
				if (StartsWith(line, a_key)) return Trim(line.substr(a_key.size()));
			}
			return {};
		}

		std::string NormalizeNewlines(std::string t)
		{
			std::string o;
			o.reserve(t.size());
			for (std::size_t i = 0; i < t.size(); ++i) {
				if (t[i] == '\r') {
					o += '\n';
					if (i + 1 < t.size() && t[i + 1] == '\n') ++i;
				} else {
					o += t[i];
				}
			}
			return o;
		}
	}

	// ---- EPUB ----

	bool ReadEpubMeta(const std::string& a_bytes, BookMeta& m)
	{
		Zip z;
		if (!z.Open(a_bytes)) return false;
		Package p;
		if (!ReadPackage(z, p)) return false;
		m.format = "EPUB";
		m.title = p.title;
		m.author = p.author;
		m.language = p.language;
		if (!p.cover.empty())
			if (auto c = z.Read(p.cover, 16u << 20)) m.coverBytes = std::move(*c);
		return true;
	}

	std::shared_ptr<Book> LoadEpub(const std::string& a_bytes, std::string& a_error)
	{
		Zip z;
		if (!z.Open(a_bytes)) {
			a_error = "not a ZIP file";
			return nullptr;
		}
		{
			// fonts may be obfuscated (allowed, those use their own algorithms); text encrypted with AES is DRM
			const auto enc = z.Read("META-INF/encryption.xml").value_or("");
			if (z.Has("META-INF/rights.xml") || z.Has("META-INF/sinf.xml") || enc.find("xmlenc#aes") != std::string::npos) {
				a_error = "the book is DRM protected";
				return nullptr;
			}
		}
		Package p;
		if (!ReadPackage(z, p)) {
			a_error = "no readable package (content.opf / spine)";
			return nullptr;
		}
		auto b = std::make_shared<Book>();
		b->meta.format = "EPUB";
		b->meta.title = p.title;
		b->meta.author = p.author;
		b->meta.language = p.language;
		if (!p.cover.empty())
			if (auto c = z.Read(p.cover, 16u << 20)) b->meta.coverBytes = std::move(*c);

		std::map<std::string, int> targets;  // "path" and "path#id" -> paragraph
		for (const auto& file : p.spine) {
			const auto doc = z.Read(file, 32u << 20);
			if (!doc) continue;
			const auto       html = HtmlToText(*doc);
			const int        start = int(b->paras.size());
			std::vector<int> global(html.paras.size());
			for (std::size_t i = 0; i < html.paras.size(); ++i) global[i] = Append(*b, html.paras[i]);
			targets.emplace(file, start);
			for (const auto& [id, local] : html.anchors)
				targets.emplace(file + "#" + id, local >= 0 && local < int(global.size()) ? global[std::size_t(local)] : start);
			if (int(b->paras.size()) > start) b->chapterStarts.push_back(start);
		}
		if (b->paras.empty()) {
			a_error = "no text in the book";
			return nullptr;
		}

		auto raw = p.nav.empty() ? std::vector<RawToc>{} : ReadNav(z, p.nav);
		if (raw.empty() && !p.ncx.empty()) raw = ReadNcx(z, p.ncx);
		for (const auto& r : raw) {
			auto it = targets.find(r.target);
			if (it == targets.end()) it = targets.find(r.target.substr(0, r.target.find('#')));
			if (it == targets.end()) continue;
			b->toc.push_back({ r.title, r.depth, it->second });
		}
		if (b->toc.empty()) {
			// no table of contents: the headings
			for (int i = 0; i < int(b->paras.size()); ++i)
				if (b->paras[std::size_t(i)].kind == Para::kHeading) b->toc.push_back({ Shorten(b->paras[std::size_t(i)].text, 60), 0, i });
		}
		b->Finish();
		return b;
	}

	// ---- TXT ----

	std::shared_ptr<Book> LoadTxt(const std::string& a_bytes, const std::string& a_stem, std::string& a_error)
	{
		std::string text = NormalizeNewlines(CleanText(ToUtf8(a_bytes)));
		auto        b = std::make_shared<Book>();
		b->meta.format = "TXT";
		b->meta.title = HeaderValue(text, "Title:");
		b->meta.author = HeaderValue(text, "Author:");
		if (b->meta.title.empty()) b->meta.title = a_stem;
		// Project Gutenberg frame: keep what is between "*** START OF" and "*** END OF"
		if (const auto s = text.find("*** START OF"); s != std::string::npos && s < 20000) {
			const auto nl = text.find('\n', s);
			text.erase(0, nl == std::string::npos ? text.size() : nl + 1);
		}
		if (const auto e = text.find("*** END OF"); e != std::string::npos) text.erase(e);

		const auto lines = Split(text, '\n');
		std::size_t blank = 0, filled = 0;
		for (const auto& l : lines) (Trim(l).empty() ? blank : filled)++;
		// paragraphs separated by blank lines (lines inside joined: hard-wrapped text), or one paragraph per line
		const bool blocks = filled > 0 && blank * 8 >= filled;
		std::vector<std::string> paras;
		std::string              cur;
		for (const auto& l : lines) {
			const auto t = Trim(l);
			if (blocks) {
				if (t.empty()) {
					if (!cur.empty()) paras.push_back(std::move(cur));
					cur.clear();
				} else if (IsChapterLine(t) && cur.empty()) {
					paras.push_back(t);  // a heading line is its own paragraph even without a blank line after it
				} else {
					cur += (cur.empty() ? "" : " ") + t;
				}
			} else if (!t.empty()) {
				paras.push_back(t);
			}
		}
		if (!cur.empty()) paras.push_back(std::move(cur));
		for (auto& t : paras) {
			t = Collapse(t);
			if (IsChapterLine(t)) {
				const int at = Append(*b, { t, Para::kHeading });
				b->chapterStarts.push_back(at);
				b->toc.push_back({ t, 0, at });
			} else {
				Append(*b, { t, Para::kText });
			}
		}
		if (b->paras.empty()) {
			a_error = "the file has no text";
			return nullptr;
		}
		b->Finish();
		return b;
	}

	std::shared_ptr<Book> BookFromPages(const std::string& a_title, const std::vector<std::string>& a_pages)
	{
		auto b = std::make_shared<Book>();
		b->meta.format = "GAME";
		b->meta.title = a_title;
		for (const auto& page : a_pages) {
			bool first = true;
			for (const auto& line : Split(NormalizeNewlines(CleanText(page)), '\n')) {
				auto t = Collapse(line);
				if (t.empty()) continue;
				const int at = Append(*b, { t, Para::kText });
				if (first) b->chapterStarts.push_back(at);
				first = false;
			}
		}
		if (b->paras.empty()) b->paras.push_back({ "-", Para::kText });
		b->Finish();
		return b;
	}

	// ---- files ----

	std::string SideCover(const std::string& a_path)
	{
		const auto p = PathFromUtf8(a_path);
		for (const char* ext : { ".jpg", ".jpeg", ".png", ".JPG", ".JPEG", ".PNG" }) {
			auto c = p;
			c.replace_extension(ext);
			std::error_code ec;
			if (std::filesystem::is_regular_file(c, ec)) return Utf8(c);
		}
		return {};
	}

	std::shared_ptr<Book> LoadBookFile(const std::string& a_path, std::string& a_error)
	{
		const auto path = PathFromUtf8(a_path);
		const auto ext = Lower(Utf8(path.extension()));
		const auto bytes = ReadFile(path);
		if (!bytes) {
			a_error = "cannot read the file";
			return nullptr;
		}
		std::shared_ptr<Book> b;
		if (ext == ".epub") b = LoadEpub(*bytes, a_error);
		else if (ext == ".txt") b = LoadTxt(*bytes, Utf8(path.stem()), a_error);
		else a_error = "unknown file type";
		if (!b) return nullptr;
		if (b->meta.title.empty()) b->meta.title = Utf8(path.stem());
		if (const auto side = SideCover(a_path); !side.empty())
			if (auto c = ReadFile(PathFromUtf8(side), 32u << 20)) b->meta.coverBytes = std::move(*c);
		return b;
	}

	bool ReadBookMeta(const std::string& a_path, BookMeta& m)
	{
		const auto path = PathFromUtf8(a_path);
		const auto ext = Lower(Utf8(path.extension()));
		if (ext == ".epub") {
			const auto bytes = ReadFile(path);
			if (!bytes || !ReadEpubMeta(*bytes, m)) return false;
		} else if (ext == ".txt") {
			m.format = "TXT";
			std::ifstream f(path, std::ios::binary);
			if (!f) return false;
			std::string head(16384, '\0');
			f.read(head.data(), std::streamsize(head.size()));
			head.resize(std::size_t(f.gcount()));
			// a cut UTF-8 sequence at the end would make the head look like Windows-1252
			while (!head.empty() && (static_cast<unsigned char>(head.back()) & 0x80)) head.pop_back();
			const auto text = NormalizeNewlines(ToUtf8(head));
			m.title = HeaderValue(text, "Title:");
			m.author = HeaderValue(text, "Author:");
		} else {
			return false;
		}
		if (m.title.empty()) m.title = Utf8(path.stem());
		if (const auto side = SideCover(a_path); !side.empty())
			if (auto c = ReadFile(PathFromUtf8(side), 32u << 20)) m.coverBytes = std::move(*c);
		return true;
	}
}

#include "core/app.h"

#include "core/audioview.h"
#include "core/gametext.h"
#include "core/util.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <map>

namespace Reader
{
	namespace
	{
		constexpr int         kBudget[4] = { 2200, 1500, 1000, 700 };  // characters per page by text size
		constexpr const char* kSizeCode[4] = { "s", "m", "l", "xl" };
		constexpr int         kThumbW = 96, kThumbH = 144;
		constexpr int         kCoverW = 420, kCoverH = 630;
		constexpr int         kTileW = 240, kTileH = 360;  // covers in the tile view (shown about 210 x 315)

		// the special tiles after the books
		enum Special { kSortTile, kRescanTile, kSettingsTile, kSpecials };

		const std::string kOne = "1";

		std::string HexId(uint32_t a_id)
		{
			char buf[16];
			std::snprintf(buf, sizeof(buf), "%08X", a_id);
			return buf;
		}
		constexpr std::size_t kMaxTocLinks = 400;

		std::string Num(long long a_n) { return std::to_string(a_n); }

		// { "h": ... } / { "p": ... } and friends
		std::string Block(const char* a_kind, const std::string& a_text, const std::string& a_more = "")
		{
			return std::string("{ \"") + a_kind + "\": " + Json(a_text) + a_more + " }";
		}

		std::string Link(const std::string& a_text, const std::string& a_to, const std::string& a_sub = "", const std::string& a_more = "")
		{
			std::string s = "{ \"link\": " + Json(a_text) + ", \"to\": " + Json(a_to);
			if (!a_sub.empty()) s += ", \"sub\": " + Json(a_sub);
			return s + a_more + " }";
		}

		std::string Page(const std::string& a_id, const std::string& a_title, const std::string& a_back, const char* a_anim,
			const std::vector<std::string>& a_blocks)
		{
			std::string s = "{ \"id\": " + Json(a_id);
			if (!a_title.empty()) s += ", \"title\": " + Json(a_title);
			if (!a_back.empty()) s += ", \"back\": " + Json(a_back);
			if (a_anim && *a_anim) s += ", \"anim\": " + Json(a_anim);
			s += ", \"blocks\": [\n";
			for (std::size_t i = 0; i < a_blocks.size(); ++i) s += (i ? ",\n" : "") + a_blocks[i];
			return s + "\n] }";
		}

		std::string Lowered(const std::string& a) { return Lower(a); }

		// the relative path of a deep link or a file, compared without case, extension and with '/' separators
		std::string LinkKey(std::string a)
		{
			std::replace(a.begin(), a.end(), '\\', '/');
			a = Lower(a);
			for (const char* ext : { ".epub", ".txt" })
				if (EndsWith(a, ext)) a.erase(a.size() - std::string_view(ext).size());
			return a;
		}
	}

	// ---- settings ----

	std::string Settings::Save() const
	{
		return "size=" + Num(size) + ";lang=" + Num(language) + ";sort=" + Num(sort) + ";view=" + Num(view) + ";widget=" + (widget ? "1" : "0") +
		       ";solnet=" + (solnet ? "1" : "0") + ";gsort=" + Num(gameSort) + ";pick=" + Num(pickup) + ";aview=" + Num(audioStyle) + ";cat=" + Num(cat);
	}

	void Settings::Load(const std::string& a_text)
	{
		for (const auto& part : Split(a_text, ';')) {
			const auto eq = part.find('=');
			if (eq == std::string::npos) continue;
			const auto k = part.substr(0, eq);
			const int  v = std::atoi(part.c_str() + eq + 1);
			if (k == "size") size = std::clamp(v, 0, 3);
			else if (k == "lang") language = std::clamp(v, 0, 2);
			else if (k == "sort") sort = std::clamp(v, 0, 3);
			else if (k == "view") view = std::clamp(v, 0, 1);
			else if (k == "widget") widget = v != 0;
			else if (k == "solnet") solnet = v != 0;
			else if (k == "gsort") gameSort = std::clamp(v, 0, 1);
			else if (k == "pick") pickup = std::clamp(v, 0, 2);  // "pickup" (up to 0.3.8, a message first) is left behind on purpose
			else if (k == "cat") cat = std::clamp(v, 0, 2);
			else if (k == "aview") audioStyle = std::clamp(v, 0, 2);  // "astyle" (0.3.7, bars first) is left behind on purpose
		}
	}

	// ---- pages ----

	std::vector<int> Paginate(const Book& b, int a_size)
	{
		const int        budget = kBudget[std::clamp(a_size, 0, 3)];
		std::vector<int> starts;
		std::size_t      chapter = 0;  // next index into chapterStarts
		int              used = 0;
		for (int i = 0; i < int(b.paras.size()); ++i) {
			const auto& p = b.paras[std::size_t(i)];
			const int   cost = int(CodePoints(p.text)) + (p.kind == Para::kHeading ? 120 : 40);
			bool        chapterStart = false;
			while (chapter < b.chapterStarts.size() && b.chapterStarts[chapter] <= i) {
				chapterStart = b.chapterStarts[chapter] == i;
				++chapter;
			}
			if (starts.empty() || (chapterStart && used > 0) || (used > 0 && used + cost > budget)) {
				starts.push_back(i);
				used = 0;
			}
			used += cost;
		}
		if (starts.empty()) starts.push_back(0);
		return starts;
	}

	App::App(Host& a_host, std::string a_booksDir, std::string a_solnetFile) :
		m_host(a_host), m_booksDir(std::move(a_booksDir)), m_solnetFile(std::move(a_solnetFile))
	{}

	bool App::German() const { return m_settings.language == 1 || (m_settings.language == 0 && m_host.PreferGerman()); }

	std::string App::T(const char* a_de, const char* a_en) const { return German() ? a_de : a_en; }

	std::string App::Percent(double f) const
	{
		const int p = int(std::floor(std::clamp(f, 0.0, 1.0) * 100.0 + 1e-9));
		return Num(p) + " %";
	}

	void App::Start()
	{
		std::string s;
		if (m_host.StoreGet("settings", s)) m_settings.Load(s);
		if (m_settings.cat > 0) m_view = View::kGame;  // opens where the player was last (asked for when the phone opens)
		m_host.Subscribe("item_added");  // to know when a book or note comes into the inventory
		Show();
		Scan();
	}

	// ---- library ----

	void App::LoadProgress(LibraryEntry& e)
	{
		std::string s;
		e.para = 0, e.fraction = 0.0, e.lastRead = 0;
		if (!m_host.StoreGet("p:" + e.key, s)) return;
		const auto parts = Split(s, ';');
		if (parts.size() >= 3) {
			e.para = std::max(0, std::atoi(parts[0].c_str()));
			e.fraction = std::clamp(std::atof(parts[1].c_str()) / 1000.0, 0.0, 1.0);
			e.lastRead = std::atoll(parts[2].c_str());
		}
	}

	void App::SortLibrary()
	{
		auto byTitle = [](const LibraryEntry& a, const LibraryEntry& b) { return Lowered(a.meta.title) < Lowered(b.meta.title); };
		if (m_settings.sort == 0) {
			std::stable_sort(m_lib.begin(), m_lib.end(), [&](const LibraryEntry& a, const LibraryEntry& b) {
				if (a.lastRead != b.lastRead) return a.lastRead > b.lastRead;
				return byTitle(a, b);
			});
		} else if (m_settings.sort == 1) {
			std::stable_sort(m_lib.begin(), m_lib.end(), byTitle);
		} else if (m_settings.sort == 3) {
			// newest first: first seen by the library, then the file's time (books found in the same scan)
			std::stable_sort(m_lib.begin(), m_lib.end(), [&](const LibraryEntry& a, const LibraryEntry& b) {
				if (a.added != b.added) return a.added > b.added;
				if (a.modified != b.modified) return a.modified > b.modified;
				return byTitle(a, b);
			});
		} else {
			std::stable_sort(m_lib.begin(), m_lib.end(), [&](const LibraryEntry& a, const LibraryEntry& b) {
				const auto la = Lowered(a.meta.author), lb = Lowered(b.meta.author);
				if (la.empty() != lb.empty()) return lb.empty();  // books without author last
				if (la != lb) return la < lb;
				return byTitle(a, b);
			});
		}
	}

	void App::Scan()
	{
		if (m_scanning) return;
		m_scanning = true;
		const std::string dir = m_booksDir, solnetFile = m_settings.solnet ? m_solnetFile : std::string();
		Host&             host = m_host;
		host.Post([this, dir, solnetFile, &host]() -> std::function<void()> {
			struct Found
			{
				LibraryEntry e;
				Image        thumb;
			};
			// the pictures are decoded once here: a small one for the list, a larger one for the tiles
			auto            found = std::make_shared<std::vector<Found>>();
			std::error_code ec;
			const auto      root = PathFromUtf8(dir);
			std::filesystem::create_directories(root, ec);
			std::vector<std::filesystem::path> files;
			for (auto it = std::filesystem::recursive_directory_iterator(root, std::filesystem::directory_options::skip_permission_denied, ec);
				 !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
				if (it.depth() > 3) it.disable_recursion_pending();
				if (!it->is_regular_file(ec)) continue;
				const auto ext = Lower(Utf8(it->path().extension()));
				if (ext == ".epub" || ext == ".txt") files.push_back(it->path());
			}
			for (const auto& f : files) {
				Found fo;
				fo.e.path = Utf8(f);
				fo.e.rel = Utf8(std::filesystem::relative(f, root, ec));
				if (ec || fo.e.rel.empty()) fo.e.rel = Utf8(f.filename());
				std::replace(fo.e.rel.begin(), fo.e.rel.end(), '\\', '/');
				fo.e.key = HashHex(Lower(fo.e.rel));
				const auto mtime = std::filesystem::last_write_time(f, ec);
				if (!ec) fo.e.modified = std::chrono::duration_cast<std::chrono::seconds>(mtime.time_since_epoch()).count();
				ec.clear();
				if (!ReadBookMeta(fo.e.path, fo.e.meta)) {
					host.Log("library: skipped " + fo.e.rel + " (not a readable EPUB / TXT)");
					continue;
				}
				if (fo.e.meta.coverBytes.empty() || !DecodeFit(fo.e.meta.coverBytes, kThumbW, kThumbH, fo.thumb)) {
					fo.thumb = DrawCover(fo.e.meta.title, kThumbW, kThumbH);
				} else {
					auto tile = std::make_shared<Image>();
					if (DecodeFit(fo.e.meta.coverBytes, kTileW, kTileH, *tile)) fo.e.tile = std::move(tile);
				}
				fo.e.meta.coverBytes.clear();
				found->push_back(std::move(fo));
			}
			// the SolNet site lists the books (read by the phone at the next game start); written only when it changed
			if (!solnetFile.empty()) {
				std::vector<LibraryEntry> entries;
				for (const auto& fo : *found) entries.push_back(fo.e);
				std::sort(entries.begin(), entries.end(), [](const LibraryEntry& a, const LibraryEntry& b) { return Lower(a.meta.title) < Lower(b.meta.title); });
				const auto site = SolNetSite(entries);
				const auto old = ReadFile(PathFromUtf8(solnetFile));
				if ((!old || *old != site) && !WriteFile(PathFromUtf8(solnetFile), site)) host.Log("library: could not write " + solnetFile);
			}
			host.Log("library: " + Num(static_cast<long long>(found->size())) + " books in " + dir);
			return [this, found]() {
				for (const auto& old : m_lib) m_host.SetImage("t" + old.key, nullptr);
				m_lib.clear();
				for (auto& fo : *found) {
					m_host.SetImage("t" + fo.e.key, &fo.thumb);
					LoadProgress(fo.e);
					std::string added;
					if (m_host.StoreGet("a:" + fo.e.key, added) && std::atoll(added.c_str()) > 0) {
						fo.e.added = std::atoll(added.c_str());
					} else {
						fo.e.added = m_host.Now();
						const auto v = Num(static_cast<long long>(fo.e.added));
						m_host.StoreSet("a:" + fo.e.key, &v);
					}
					m_lib.push_back(std::move(fo.e));
				}
				SortLibrary();
				m_scanning = false;
				m_scanned = true;
				UpdateWidget();
				if (!m_pendingDeepLink.empty()) {
					const auto link = std::move(m_pendingDeepLink);
					m_pendingDeepLink.clear();
					OpenDeepLink(link);
					return;
				}
				m_tileSel = std::clamp(m_tileSel, 0, TileCount() - 1);
				if (m_view == View::kLibrary || m_view == View::kSettings) Show();
			};
		});
	}

	std::string App::SolNetSite(const std::vector<LibraryEntry>& a_lib)
	{
		nlohmann::json blocks = nlohmann::json::array();
		blocks.push_back({ { "p", { { "en", "The books in your eBook reader. Pick one to open it." }, { "de", "Die Bücher in deinem eBook-Reader. Wähle eines aus, um es zu öffnen." } } } });
		for (const auto& e : a_lib) {
			nlohmann::json l = { { "link", e.meta.title }, { "to", std::string("app:") + kAppId + "/book/" + e.rel }, { "icon", "E82D" } };
			if (!e.meta.author.empty()) l["sub"] = e.meta.author;
			blocks.push_back(l);
		}
		if (a_lib.empty())
			blocks.push_back({ { "note", { { "en", "No books yet: put EPUB or TXT files into Data\\SFSE\\Plugins\\StarPhoneReader\\books" },
											{ "de", "Noch keine Bücher: Lege EPUB- oder TXT-Dateien in Data\\SFSE\\Plugins\\StarPhoneReader\\books" } } } });
		nlohmann::json site = {
			{ "id", "ebooks" },
			{ "title", { { "en", "eBook Library" }, { "de", "eBook-Bibliothek" } } },
			{ "sub", { { "en", "Your books on the StarPhone" }, { "de", "Deine Bücher auf dem StarPhone" } } },
			{ "icon", "E82D" },
			{ "pages", { { "home", { { "title", { { "en", "eBook Library" }, { "de", "eBook-Bibliothek" } } }, { "blocks", blocks } } } } },
		};
		return site.dump(2, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
	}

	LibraryEntry* App::Entry(const std::string& a_key)
	{
		for (auto& e : m_lib)
			if (e.key == a_key) return &e;
		return nullptr;
	}

	void App::UpdateWidget()
	{
		std::string text;
		if (m_settings.widget) {
			const LibraryEntry* last = nullptr;
			for (const auto& e : m_lib)
				if (e.lastRead > 0 && (!last || e.lastRead > last->lastRead)) last = &e;
			if (last && last->fraction < 0.995) text = Shorten(last->meta.title, 28) + " \xC2\xB7 " + Percent(last->fraction);
		}
		m_host.SetWidget(text);
	}

	void App::SaveSettings()
	{
		const auto s = m_settings.Save();
		m_host.StoreSet("settings", &s);
	}

	// ---- books ----

	void App::ShowInfo(const std::string& a_key, const char* a_anim)
	{
		m_settings.cat = 0;
		LibraryEntry* e = Entry(a_key);
		if (!e) return;
		m_selKey = a_key;
		if (m_coverKey != a_key) {
			if (!m_coverKey.empty()) m_host.SetImage("c" + m_coverKey, nullptr);
			m_coverKey = a_key;
			const std::string path = e->path, title = e->meta.title, key = a_key;
			m_host.Post([this, path, title, key]() -> std::function<void()> {
				BookMeta meta;
				auto     img = std::make_shared<Image>();
				if (!ReadBookMeta(path, meta) || meta.coverBytes.empty() || !DecodeFit(meta.coverBytes, kCoverW, kCoverH, *img))
					*img = DrawCover(title, kCoverW * 2 / 3, kCoverW);
				return [this, img, key]() {
					if (m_coverKey == key) m_host.SetImage("c" + key, img.get());
				};
			});
		}
		Go(View::kInfo, a_anim);
	}

	void App::OpenBook(const std::string& a_key, View a_then, int a_para)
	{
		m_settings.cat = 0;
		LibraryEntry* e = Entry(a_key);
		if (!e) return;
		if (m_book && m_bookEntryKey == a_key) {
			// already open: the saved position unless asked for another
			if (a_para >= 0) GoToPara(a_para, "push");
			m_readBack = View::kInfo;
			if (a_then == View::kRead) {
				if (a_para < 0) Go(View::kRead, "push");
			} else {
				m_tocBack = View::kInfo;
				Go(a_then, "push");
			}
			return;
		}
		const uint32_t    gen = ++m_loadGen;
		const std::string path = e->path, key = a_key;
		m_loadingTitle = e->meta.title;
		Go(View::kLoading, "push");
		m_host.Post([this, gen, path, key, a_then, a_para]() -> std::function<void()> {
			std::string error;
			auto        book = LoadBookFile(path, error);
			return [this, gen, book, error, key, a_then, a_para]() {
				if (gen != m_loadGen) return;  // the player went elsewhere meanwhile
				if (!book) {
					m_host.Log("open: book " + key + ": " + error);
					Fail(error == "the book is DRM protected" ? T("Dieses Buch ist kopiergeschützt (DRM) und kann nicht geöffnet werden.",
																	"This book is copy protected (DRM) and cannot be opened.")
															  : T("Das Buch konnte nicht geöffnet werden: ", "The book could not be opened: ") + error);
					return;
				}
				LibraryEntry* en = Entry(key);
				m_bookEntryKey = key;
				m_readBack = View::kInfo;
				m_tocBack = View::kInfo;
				InstallBook(book, key, a_para >= 0 ? a_para : en ? en->para : 0);
				if (a_then == View::kRead) SaveProgress();  // opened to read: now the book read last
				Go(a_then, "push");
			};
		});
	}

	void App::InstallBook(std::shared_ptr<Book> a_book, const std::string& a_storeKey, int a_para)
	{
		m_book = std::move(a_book);
		m_bookStoreKey = a_storeKey;
		m_pages = Paginate(*m_book, m_settings.size);
		LoadMarks();
		const int para = std::clamp(a_para, 0, std::max(0, int(m_book->paras.size()) - 1));
		m_page = int(std::upper_bound(m_pages.begin(), m_pages.end(), para) - m_pages.begin()) - 1;
		m_page = std::clamp(m_page, 0, int(m_pages.size()) - 1);
	}

	void App::GoToPara(int a_para, const char* a_anim)
	{
		if (!m_book) return;
		const int para = std::clamp(a_para, 0, std::max(0, int(m_book->paras.size()) - 1));
		m_page = std::clamp(int(std::upper_bound(m_pages.begin(), m_pages.end(), para) - m_pages.begin()) - 1, 0, int(m_pages.size()) - 1);
		SaveProgress();
		Go(View::kRead, a_anim);
	}

	void App::TurnPage(int a_delta)
	{
		const int next = m_page + a_delta;
		if (!m_book || next < 0 || next >= int(m_pages.size())) {
			m_host.Sound("back");  // first or last page
			return;
		}
		m_page = next;
		SaveProgress();
		Show(a_delta > 0 ? "push" : "pop");
	}

	void App::SaveProgress()
	{
		if (!m_book || m_bookStoreKey.empty()) return;
		const int    para = m_pages[std::size_t(m_page)];
		const bool   last = m_page == int(m_pages.size()) - 1;
		const double f = last ? 1.0 : m_book->Fraction(para);
		const auto   now = m_host.Now();
		const auto   v = Num(para) + ";" + Num(std::lround(f * 1000.0)) + ";" + Num(now);
		m_host.StoreSet("p:" + m_bookStoreKey, &v);
		if (LibraryEntry* e = Entry(m_bookEntryKey)) {
			e->para = para;
			e->fraction = f;
			e->lastRead = now;
		}
		UpdateWidget();
	}

	void App::LoadMarks()
	{
		m_marks.clear();
		std::string s;
		if (m_bookStoreKey.empty() || !m_host.StoreGet("m:" + m_bookStoreKey, s)) return;
		for (const auto& p : Split(s, ','))
			if (!p.empty()) m_marks.push_back(std::atoi(p.c_str()));
		std::sort(m_marks.begin(), m_marks.end());
		m_marks.erase(std::unique(m_marks.begin(), m_marks.end()), m_marks.end());
	}

	void App::SaveMarks()
	{
		if (m_bookStoreKey.empty()) return;
		std::string s;
		for (const int m : m_marks) s += (s.empty() ? "" : ",") + Num(m);
		m_host.StoreSet("m:" + m_bookStoreKey, s.empty() ? nullptr : &s);
	}

	std::string App::ChapterTitle(int a_para) const
	{
		if (!m_book) return {};
		const int t = m_book->TocIndexFor(a_para);
		if (t >= 0 && !m_book->toc[std::size_t(t)].title.empty()) return m_book->toc[std::size_t(t)].title;
		return m_book->meta.title;
	}

	void App::OpenDeepLink(const std::string& a_path)
	{
		if (!m_scanned) {
			m_pendingDeepLink = a_path;
			Go(View::kLoading, "");
			return;
		}
		const auto want = LinkKey(a_path);
		for (const auto& e : m_lib) {
			if (LinkKey(e.rel) == want || LinkKey(std::filesystem::path(e.rel).filename().string()) == want) {
				const auto key = e.key;
				m_selKey = key;
				OpenBook(key, View::kRead, -1);
				return;
			}
		}
		Fail(T("Dieses Buch ist nicht (mehr) in der Bibliothek: ", "This book is not in the library: ") + a_path);
	}

	void App::Fail(const std::string& a_text)
	{
		m_message = a_text;
		Go(View::kMessage, "");
	}

	// ---- page JSON ----

	void App::Go(View a_view, const char* a_anim)
	{
		m_view = a_view;
		Show(a_anim);
	}

	void App::Show(const char* a_anim)
	{
		std::string page;
		switch (m_view) {
		case View::kLibrary:
			if (Tiles()) {
				// the whole page is our picture; the phone sends us every key
				m_host.SetPage(std::string("{ \"id\": \"tiles\", \"canvas\": \"mem:grid\", \"blocks\": [] }"));
				RedrawTiles();
				return;
			}
			m_host.SetPage(std::string("{ \"id\": \"list\", \"canvas\": \"mem:list\", \"blocks\": [] }"));
			RedrawList();
			return;
		case View::kInfo: page = InfoPage(); break;
		case View::kToc: page = TocPage(); break;
		case View::kRead: page = ReadPage(); break;
		case View::kMenu: page = MenuPage(); break;
		case View::kMarks: page = MarksPage(); break;
		case View::kSettings: page = SettingsPage(); break;
		case View::kGame:
			m_host.SetPage(std::string("{ \"id\": \"list\", \"canvas\": \"mem:list\", \"blocks\": [] }"));
			RedrawList();
			return;
		case View::kAudio:
			m_host.SetPage(std::string("{ \"id\": \"audio\", \"canvas\": \"mem:audio\", \"blocks\": [] }"));
			m_host.SetTimer("audio", m_audioPlaying ? 100 : 0);
			RedrawAudio();
			return;
		case View::kLoading: page = LoadingPage(); break;
		case View::kMessage: page = MessagePage(); break;
		}
		// the anim goes in after the id (Page() takes it, but the builders do not know it)
		if (a_anim && *a_anim) {
			const auto at = page.find(", \"blocks\"");
			if (at != std::string::npos) page.insert(at, ", \"anim\": " + Json(a_anim));
		}
		m_host.SetPage(page);
	}

	std::string App::InfoPage() const
	{
		const LibraryEntry* e = nullptr;
		for (const auto& x : m_lib)
			if (x.key == m_selKey) e = &x;
		if (!e) return Page("info", "eBooks", "lib", "", { Block("p", T("Buch nicht gefunden.", "Book not found.")) });
		std::vector<std::string> b;
		b.push_back(Block("img", "mem:c" + e->key));
		b.push_back(Block("h", e->meta.title));
		if (!e->meta.author.empty()) b.push_back(Block("p", e->meta.author));
		if (e->lastRead > 0) b.push_back("{ \"kv\": [" + Json(T("Fortschritt", "Progress")) + ", " + Json(Percent(e->fraction)) + ", " + std::to_string(e->fraction) + "] }");
		const bool started = e->lastRead > 0 && e->fraction < 0.995;
		b.push_back(Link(started ? T("Weiterlesen", "Continue reading") : T("Lesen", "Read"), "read", "", ", \"icon\": \"E736\""));
		b.push_back(Link(T("Inhaltsverzeichnis", "Contents"), "toc", "", ", \"icon\": \"E8FD\""));
		b.push_back(Link(T("Lesezeichen", "Bookmarks"), "marks", "", ", \"icon\": \"E8A4\""));
		if (e->lastRead > 0) b.push_back(Link(T("Von vorn beginnen", "Start over"), "restart", "", ", \"icon\": \"E72C\""));
		b.push_back("{ \"kv\": [" + Json(T("Format", "Format")) + ", " + Json(e->meta.format) + "] }");
		b.push_back(Block("note", e->rel));
		return Page("info:" + e->key, Shorten(e->meta.title, 40), "lib", "", b);
	}

	std::string App::TocPage() const
	{
		std::vector<std::string> b;
		if (!m_book) return Page("toc", T("Inhalt", "Contents"), "lib", "", b);
		const int  here = m_pages.empty() ? 0 : m_pages[std::size_t(m_page)];
		const int  cur = m_book->TocIndexFor(here);
		const auto pageOf = [&](int para) { return int(std::upper_bound(m_pages.begin(), m_pages.end(), para) - m_pages.begin()); };
		if (!m_book->toc.empty()) {
			for (std::size_t i = 0; i < m_book->toc.size() && i < kMaxTocLinks; ++i) {
				const auto& t = m_book->toc[i];
				std::string title = t.title.empty() ? T("Abschnitt ", "Section ") + Num(static_cast<long long>(i + 1)) : t.title;
				std::string indent;
				for (int d = 0; d < std::min(t.depth, 3); ++d) indent += "\xE2\x80\x83";  // em space per level
				std::string sub = T("Seite ", "Page ") + Num(pageOf(t.para)) + " \xC2\xB7 " + Percent(m_book->Fraction(t.para));
				if (int(i) == cur) sub = T("Hier bist du \xC2\xB7 ", "You are here \xC2\xB7 ") + sub;
				b.push_back(Link(indent + Shorten(title, 70), "go:" + Num(t.para), sub, int(i) == cur ? ", \"icon\": \"E7B7\"" : ""));
			}
		} else {
			b.push_back(Block("note", T("Dieses Buch hat kein Inhaltsverzeichnis. Hier sind seine Abschnitte.", "This book has no table of contents. These are its sections.")));
			for (std::size_t i = 0; i < m_book->chapterStarts.size() && i < kMaxTocLinks; ++i) {
				const int p = m_book->chapterStarts[i];
				b.push_back(Link(T("Abschnitt ", "Section ") + Num(static_cast<long long>(i + 1)), "go:" + Num(p), Shorten(m_book->paras[std::size_t(p)].text, 50)));
			}
		}
		return Page("toc", T("Inhalt", "Contents"), m_tocBack == View::kMenu ? "menu" : m_tocBack == View::kRead ? "read" : "info", "", b);
	}

	std::string App::ReadPage() const
	{
		std::vector<std::string> b;
		if (!m_book || m_pages.empty()) return Page("read", "eBooks", "lib", "", { Block("p", "-") });
		const int start = m_pages[std::size_t(m_page)];
		const int end = m_page + 1 < int(m_pages.size()) ? m_pages[std::size_t(m_page) + 1] : int(m_book->paras.size());
		const std::string size = std::string(", \"size\": \"") + kSizeCode[m_settings.size] + "\"";
		for (int i = start; i < end; ++i) {
			const auto& p = m_book->paras[std::size_t(i)];
			if (p.kind == Para::kHeading) b.push_back(Block("h", p.text));
			else if (p.kind == Para::kBreak) b.push_back(Block("p", "\xE2\x80\x83\xE2\x80\x83\xE2\x80\x83* * *", size));
			else b.push_back(Block("p", p.text, size));
		}
		const bool marked = std::binary_search(m_marks.begin(), m_marks.end(), start);
		const bool last = m_page == int(m_pages.size()) - 1;
		std::string foot = T("Seite ", "Page ") + Num(m_page + 1) + " / " + Num(static_cast<long long>(m_pages.size())) + " \xC2\xB7 " +
		                   Percent(last ? 1.0 : m_book->Fraction(start)) + (marked ? T(" \xC2\xB7 Lesezeichen", " \xC2\xB7 bookmarked") : "");
		if (last) b.push_back(Block("note", T("— Ende —", "— The end —")));
		b.push_back(Block("note", foot + T("   \xE2\x86\x90 \xE2\x86\x92 blättern \xC2\xB7 Enter: Menü", "   \xE2\x86\x90 \xE2\x86\x92 turn pages \xC2\xB7 Enter: menu"), ", \"size\": \"s\""));
		const std::string back = m_readBack == View::kGame ? "game" : "info";
		return Page("r" + Num(m_page) + "s" + Num(m_settings.size), Shorten(ChapterTitle(start), 40), back, "", b);
	}

	std::string App::MenuPage() const
	{
		std::vector<std::string> b;
		if (!m_book) return Page("menu", "eBooks", "lib", "", b);
		const int  start = m_pages[std::size_t(m_page)];
		const bool last = m_page == int(m_pages.size()) - 1;
		const double f = last ? 1.0 : m_book->Fraction(start);
		b.push_back(Block("h", m_book->meta.title));
		b.push_back("{ \"kv\": [" + Json(ChapterTitle(start) == m_book->meta.title ? T("Fortschritt", "Progress") : Shorten(ChapterTitle(start), 40)) + ", " +
					Json(Percent(f)) + ", " + std::to_string(f) + "] }");
		b.push_back(Link(T("Weiterlesen", "Continue reading"), "read", "", ", \"icon\": \"E736\""));
		b.push_back("{ \"choice\": [\"A-\", \"A\", \"A+\", \"A++\"], \"to\": \"size:{i}\", \"selected\": " + Num(m_settings.size) +
					", \"label\": " + Json(T("Schriftgröße (links / rechts, Enter)", "Text size (Left / Right, Enter)")) + " }");
		const bool marked = std::binary_search(m_marks.begin(), m_marks.end(), start);
		b.push_back(Link(marked ? T("Lesezeichen entfernen", "Remove bookmark") : T("Lesezeichen setzen", "Add bookmark"), "mark", "", ", \"icon\": \"E8A4\""));
		b.push_back(Link(T("Inhaltsverzeichnis", "Contents"), "toc", Shorten(ChapterTitle(start), 50), ", \"icon\": \"E8FD\""));
		b.push_back(Link(T("Lesezeichen", "Bookmarks") + " (" + Num(static_cast<long long>(m_marks.size())) + ")", "marks", "", ", \"icon\": \"E728\""));
		b.push_back("{ \"input\": " + Json(T("Springe zu Prozent", "Go to percent")) + ", \"to\": \"goto\", \"value\": \"\", \"hint\": \"0 - 100\", \"max\": 3 }");
		b.push_back(Link(T("Zur Bibliothek", "Library"), "lib", "", ", \"icon\": \"E8F1\""));
		return Page("menu", Shorten(m_book->meta.title, 40), "read", "", b);
	}

	std::string App::MarksPage() const
	{
		std::vector<std::string> b;
		if (!m_book) return Page("marks", T("Lesezeichen", "Bookmarks"), "lib", "", b);
		if (m_marks.empty()) {
			b.push_back(Block("p", T("Noch keine Lesezeichen. Beim Lesen öffnet Enter das Menü, dort kannst du eines setzen.",
										 "No bookmarks yet. While reading, Enter opens the menu where you can add one.")));
		}
		for (std::size_t i = 0; i < m_marks.size(); ++i) {
			const int p = std::clamp(m_marks[i], 0, int(m_book->paras.size()) - 1);
			b.push_back(Link(Shorten(m_book->paras[std::size_t(p)].text, 70), "bm:" + Num(static_cast<long long>(i)),
				Shorten(ChapterTitle(p), 30) + " \xC2\xB7 " + Percent(m_book->Fraction(p)), ", \"icon\": \"E8A4\""));
		}
		return Page("marks", T("Lesezeichen", "Bookmarks"), m_tocBack == View::kMenu ? "menu" : m_tocBack == View::kRead ? "read" : "info", "", b);
	}

	std::string App::SettingsPage() const
	{
		std::vector<std::string> b;
		b.push_back("{ \"choice\": [\"A-\", \"A\", \"A+\", \"A++\"], \"to\": \"size:{i}\", \"selected\": " + Num(m_settings.size) +
					", \"label\": " + Json(T("Schriftgröße beim Lesen", "Text size while reading")) + " }");
		b.push_back("{ \"choice\": [" + Json(T("Kacheln", "Tiles")) + ", " + Json(T("Liste", "List")) + "], \"to\": \"view:{i}\", \"selected\": " +
					Num(m_settings.view) + ", \"label\": " + Json(T("Ansicht der Bibliothek", "Library view")) + " }");
		b.push_back("{ \"choice\": [" + Json(T("Automatisch", "Automatic")) + ", \"Deutsch\", \"English\"], \"to\": \"lang:{i}\", \"selected\": " +
					Num(m_settings.language) + ", \"label\": " + Json(T("Sprache der App", "App language")) + " }");
		b.push_back("{ \"toggle\": " + Json(T("Fortschritt auf dem Startbildschirm", "Progress on the home screen")) + ", \"to\": \"widget:{on}\", \"on\": " +
					(m_settings.widget ? "true" : "false") + ", \"sub\": " + Json(T("Zeigt das zuletzt gelesene Buch", "Shows the book you read last")) + " }");
		b.push_back("{ \"toggle\": " + Json(T("SolNet-Seite eBook-Bibliothek", "SolNet site eBook Library")) + ", \"to\": \"solnet:{on}\", \"on\": " +
					(m_settings.solnet ? "true" : "false") + ", \"sub\": " +
					Json(T("Listet deine Bücher in SolNet (ab dem nächsten Spielstart)", "Lists your books in SolNet (from the next game start)")) + " }");
		b.push_back("{ \"choice\": [" + Json(T("Nichts", "Nothing")) + ", " + Json(T("Nachricht", "Message")) + ", " + Json(T("Öffnen", "Open")) +
					"], \"to\": \"pickup:{i}\", \"selected\": " + Num(m_settings.pickup) + ", \"label\": " +
					Json(T("Buch, Notiz oder Audio-Log aufgesammelt", "Book, note or audio log picked up")) + " }");
		b.push_back("{ \"choice\": [" + Json(T("Oszilloskop", "Oscilloscope")) + ", " + Json(T("Balken", "Bars")) + ", " + Json("Ring") + "], \"to\": \"aview:{i}\", \"selected\": " +
					Num(m_settings.audioStyle) + ", \"label\": " + Json(T("Anzeige der Audio-Logs", "Audio log display")) + " }");
		b.push_back(Link(T("Bibliothek neu einlesen", "Read the library again"), "rescan", m_scanning ? T("läuft …", "running …") : Num(static_cast<long long>(m_lib.size())) + T(" Bücher", " books"),
			", \"icon\": \"E72C\""));
		b.push_back(Block("note", T("Bücher-Ordner: ", "Books folder: ") + std::string("Data\\SFSE\\Plugins\\StarPhoneReader\\books")));
		b.push_back(Block("note", std::string("StarPhone Reader ") + kVersion));
		return Page("settings", T("Einstellungen", "Settings"), m_settingsFromSystem ? "" : m_settings.cat > 0 ? "game" : "lib", "", b);
	}

	std::string App::LoadingPage() const
	{
		return Page("loading", "eBooks", m_settings.cat > 0 ? "game" : "lib", "",
			{ Block("h", m_loadingTitle.empty() ? T("Einen Moment …", "One moment …") : Shorten(m_loadingTitle, 60)),
				Block("p", T("Wird geöffnet …", "Opening …")) });
	}

	std::string App::MessagePage() const
	{
		const std::string home = m_settings.cat > 0 ? "game" : "lib";
		return Page("message", "eBooks", home, "", { Block("p", m_message), Link(T("Zurück zur Liste", "Back to the list"), home) });
	}

	// ---- categories and the compact list ----

	std::vector<std::string> App::TabNames() const { return { "eBooks", T("Datenlogs", "Data logs"), T("Audiologs", "Audio logs") }; }

	std::string App::TileKeyOf(int a_index) const
	{
		if (a_index >= 0 && a_index < int(m_lib.size())) return "book:" + m_lib[std::size_t(a_index)].key;
		return "#" + Num(static_cast<long long>(a_index - int(m_lib.size())));
	}

	std::vector<ListRow> App::ListRows(int a_cat) const
	{
		std::vector<ListRow> rows;
		auto                 action = [&](std::string a_title, std::string a_sub, uint32_t a_icon, std::string a_target) {
            ListRow r;
            r.kind = ListRow::kAction;
            r.title = std::move(a_title);
            r.sub = std::move(a_sub);
            r.icon = a_icon;
            r.target = std::move(a_target);
            rows.push_back(std::move(r));
		};
		if (a_cat == 0) {
			for (const auto& e : m_lib) {
				ListRow r;
				r.kind = ListRow::kBook;
				r.title = e.meta.title;
				r.cover = e.tile;
				const std::string status = e.lastRead == 0 ? T("neu", "new") : e.fraction >= 0.995 ? T("gelesen", "finished") : Percent(e.fraction);
				r.badge = status;
				r.sub = (e.meta.author.empty() ? e.meta.format : e.meta.author) + "  \xC2\xB7  " + status;
				r.target = "book:" + e.key;
				rows.push_back(std::move(r));
			}
			const char* sorts[4][2] = { { "Zuletzt gelesen", "Recently read" }, { "Titel", "Title" }, { "Autor", "Author" }, { "Neueste", "Newest" } };
			action(T("Sortieren: ", "Sort: ") + T(sorts[m_settings.sort][0], sorts[m_settings.sort][1]), T("Enter wechselt die Sortierung", "Enter changes the order"), 0xE8CB,
				"sortnext");
			action(T("Neu einlesen", "Read again"), T("Ordner: Data\\SFSE\\Plugins\\StarPhoneReader\\books", "Folder: Data\\SFSE\\Plugins\\StarPhoneReader\\books"), 0xE72C,
				"rescan");
			action(T("Einstellungen", "Settings"), T("Ansicht, Schriftgröße, Sprache", "View, text size, language"), 0xE713, "settings");
			return rows;
		}
		const bool audio = a_cat == 2;
		for (const auto& [id, name] : m_gameBooks) {
			if (IsAudioId(id) != audio) continue;
			const bool fresh = m_gameNew.count(id) != 0;
			const bool playing = audio && m_audioPlaying && id == m_audioId;
			ListRow    r;
			r.kind = audio ? ListRow::kAudio : ListRow::kData;
			r.title = name;
			r.target = "gb:" + id;
			std::string seenAt;
			const bool  seen = m_host.StoreGet("r:" + id, seenAt);
			r.unseen = !seen;
			if (playing) r.badge = T("läuft", "playing"), r.badgeStyle = 2;
			else if (fresh && !seen) r.badge = T("NEU", "NEW"), r.badgeStyle = 1;
			std::string what = audio ? T("Audiolog", "Audio log") : T("Datenlog", "Data log");
			if (playing) what += "  \xC2\xB7  " + T("läuft", "playing");
			else if (seen) what += "  \xC2\xB7  " + (audio ? T("angehört", "listened to") : T("gelesen", "read"));
			else what += "  \xC2\xB7  " + (fresh ? T("neu", "new") : (audio ? T("noch nicht angehört", "not listened to yet") : T("noch nicht gelesen", "not read yet")));
			r.sub = what;
			rows.push_back(std::move(r));
		}
		action(T("Sortieren: ", "Sort: ") + (m_settings.gameSort == 0 ? T("Neueste", "Newest") : T("Name", "Name")), T("Enter wechselt die Sortierung", "Enter changes the order"),
			0xE8CB, "gsortnext");
		action(T("Erneut suchen", "Look again"), T("Das Inventar neu lesen", "Read the inventory again"), 0xE72C, "gamerefresh");
		action(T("Einstellungen", "Settings"), T("Anzeige der Audiologs, Aufsammeln", "Audio log display, picking up"), 0xE713, "settings");
		return rows;
	}

	void App::RedrawList()
	{
		const int  cat = m_view == View::kLibrary ? 0 : std::clamp(m_settings.cat, 1, 2);
		const auto ci = std::size_t(cat);
		ListView   v;
		v.tabs = TabNames();
		v.tab = cat;
		v.rows = ListRows(cat);
		if (cat == 0) {
			if (m_lib.empty())
				v.emptyText = m_scanning ? T("Die Bibliothek wird eingelesen …", "Reading the library …")
				                         : T("Noch keine Bücher. Lege EPUB- oder TXT-Dateien in den Ordner Data\\SFSE\\Plugins\\StarPhoneReader\\books.",
											   "No books yet. Put EPUB or TXT files into the folder Data\\SFSE\\Plugins\\StarPhoneReader\\books.");
		} else if (m_gameState <= 1) {
			v.emptyText = T("Suche im Inventar …", "Looking in your inventory …");
		} else if (m_gameState == 3) {
			v.emptyText = T("Das Inventar konnte nicht gelesen werden: ", "The inventory could not be read: ") + m_gameError;
		} else {
			v.emptyText = cat == 1 ? T("Du trägst gerade keine Bücher, Notizen oder Datenlogs bei dir.", "You carry no books, notes or data logs right now.")
			                       : T("Du trägst gerade keine Audiologs bei dir.", "You carry no audio logs right now.");
		}
		// the same row as before, wherever it went; while the inventory is still read, the row it had is kept
		const int n = int(v.rows.size());
		bool      found = false, anyItem = false;
		for (int i = 0; i < n; ++i) {
			anyItem = anyItem || v.rows[std::size_t(i)].kind != ListRow::kAction;
			if (!found && !m_listKey[ci].empty() && v.rows[std::size_t(i)].target == m_listKey[ci]) m_listSel[ci] = i, found = true;
		}
		m_listSel[ci] = std::clamp(m_listSel[ci], 0, std::max(0, n - 1));
		const bool waiting = cat > 0 && m_gameState <= 1 && !anyItem;
		if (!found && !waiting && n > 0) m_listKey[ci] = v.rows[std::size_t(m_listSel[ci])].target;
		m_host.CanvasSize(m_canvasW, m_canvasH);
		m_canvasW = std::clamp(m_canvasW, 64, 2048);
		m_canvasH = std::clamp(m_canvasH, 64, 2048);
		const ListLayout L = LayoutList(m_canvasW, m_canvasH);
		m_listTop[ci] = ScrollList(L, n, m_listSel[ci], m_listTop[ci]);
		v.sel = m_listSel[ci];
		v.top = m_listTop[ci];
		v.prompts = { { "\xE2\x86\x91\xE2\x86\x93", T("Wählen", "Choose") }, { "\xE2\x86\x90\xE2\x86\x92", T("Kategorie", "Category") },
			{ "Enter", T("Öffnen", "Open") } };
		const uint32_t gen = ++m_drawGen;
		const int      w = m_canvasW, h = m_canvasH;
		m_host.Post([this, v = std::move(v), gen, w, h]() -> std::function<void()> {
			auto img = std::make_shared<Image>(DrawList(v, w, h));
			return [this, img, gen]() {
				if (gen == m_drawGen) m_host.SetImage("list", img.get());
			};
		});
	}

	int App::ListKey(int a_key)
	{
		const int  cat = m_view == View::kLibrary ? 0 : std::clamp(m_settings.cat, 1, 2);
		const auto ci = std::size_t(cat);
		const auto rows = ListRows(cat);
		const int  n = int(rows.size());
		switch (a_key) {
		case kUp:
		case kDown: {
			const int sel = std::clamp(m_listSel[ci] + (a_key == kDown ? 1 : -1), 0, std::max(0, n - 1));
			if (sel == m_listSel[ci]) return 1;
			m_listSel[ci] = sel;
			if (sel < n) m_listKey[ci] = rows[std::size_t(sel)].target;
			RedrawList();
			return 1;
		}
		case kLeft: SwitchCategory(-1); return 1;
		case kRight: SwitchCategory(1); return 1;
		case kEnter: {
			if (m_listSel[ci] < 0 || m_listSel[ci] >= n) return 1;
			const auto target = rows[std::size_t(m_listSel[ci])].target;
			if (target == "sortnext") {
				OnEvent({ kLink, "sort:" + Num(static_cast<long long>((m_settings.sort + 1) % 4)), 0, 0, "" });
			} else if (target == "gsortnext") {
				OnEvent({ kLink, "gsort:" + Num(static_cast<long long>(1 - m_settings.gameSort)), 0, 0, "" });
			} else {
				OnEvent({ kLink, target, 0, 0, "" });
			}
			return 1;
		}
		default: return 0;  // Back: the phone leaves the app
		}
	}

	void App::SwitchCategory(int a_delta)
	{
		const int from = m_view == View::kLibrary ? 0 : std::clamp(m_settings.cat, 1, 2);
		const int to = std::clamp(from + a_delta, 0, 2);
		if (to == from) return;
		m_settings.cat = to;
		SaveSettings();
		if (to == 0) {
			m_tabFocus = false;  // back on the book that was chosen before
			Go(View::kLibrary, "");
			return;
		}
		m_tabFocus = false;
		if (from == 0 || m_gameState == 0 || m_gameState == 3) {
			m_gameState = 1;
			m_host.Fetch("inventory:BOOK", "inv");
		}
		Go(View::kGame, "");
	}

	// ---- tiles ----

	int App::TileCount() const { return int(m_lib.size()) + kSpecials; }

	void App::RedrawTiles()
	{
		TileView v;
		v.header = "eBooks";
		v.tabs = TabNames();
		v.tab = 0;
		v.tabFocus = m_tabFocus;
		v.count = Num(static_cast<long long>(m_lib.size())) + (m_lib.size() == 1 ? T(" Buch", " book") : T(" Bücher", " books"));
		if (m_scanning && m_lib.empty()) v.count = T("wird eingelesen …", "reading …");
		if (m_tabFocus)
			v.prompts = { { "\xE2\x86\x90\xE2\x86\x92", T("Kategorie", "Category") }, { "\xE2\x86\x93", T("Zu den Büchern", "To the books") } };
		else
			v.prompts = { { "\xE2\x86\x90\xE2\x86\x91\xE2\x86\x93\xE2\x86\x92", T("Wählen", "Choose") }, { "Enter", T("Öffnen", "Open") },
				{ T("Rücktaste", "Backspace"), T("Zurück", "Back") } };
		for (const auto& e : m_lib) {
			Tile t;
			t.title = e.meta.title;
			t.author = e.meta.author;
			t.cover = e.tile;
			t.started = e.lastRead > 0;
			t.fraction = e.fraction;
			t.status = e.lastRead == 0 ? T("neu", "new") : e.fraction >= 0.995 ? T("gelesen", "finished") : Percent(e.fraction) + T(" gelesen", " read");
			v.tiles.push_back(std::move(t));
		}
		const char* sorts[4][2] = { { "Zuletzt gelesen", "Recently read" }, { "Titel", "Title" }, { "Autor", "Author" }, { "Neueste", "Newest" } };
		const auto  sortName = T(sorts[m_settings.sort][0], sorts[m_settings.sort][1]);
		v.tiles.push_back({ T("Sortieren", "Sort"), "", T("Jetzt: ", "Now: ") + sortName + T(" \xC2\xB7 Enter wechselt", " \xC2\xB7 Enter changes it"), 0, false, nullptr, 0xE8CB });
		v.tiles.push_back({ T("Neu einlesen", "Read again"), "", T("Neue Bücher im Ordner suchen", "Look for new books in the folder"), 0, false, nullptr, 0xE72C });
		v.tiles.push_back({ T("Einstellungen", "Settings"), "", T("Ansicht, Schriftgröße, Sprache", "View, text size, language"), 0, false, nullptr, 0xE713 });
		if (m_lib.empty())
			v.tiles[std::size_t(kRescanTile)].status = T("Ordner: Data\\SFSE\\Plugins\\StarPhoneReader\\books", "Folder: Data\\SFSE\\Plugins\\StarPhoneReader\\books");
		m_host.CanvasSize(m_canvasW, m_canvasH);
		m_canvasW = std::clamp(m_canvasW, 64, 2048);
		m_canvasH = std::clamp(m_canvasH, 64, 2048);
		// the same book (or special tile) as before, wherever the sorting put it
		for (int i = 0; i < TileCount(); ++i)
			if (!m_tileKey.empty() && TileKeyOf(i) == m_tileKey) m_tileSel = i;
		m_tileSel = std::clamp(m_tileSel, 0, TileCount() - 1);
		if (!m_lib.empty()) m_tileKey = TileKeyOf(m_tileSel);  // (an empty library: the books still to come keep the place)
		m_tileTop = ScrollRow(LayoutTiles(m_canvasW, m_canvasH), TileCount(), m_tileSel, m_tileTop);
		v.sel = m_tileSel;
		v.topRow = m_tileTop;
		// drawn on the worker (a few milliseconds of text): the newest picture wins
		const uint32_t gen = ++m_drawGen;
		const int w = m_canvasW, h = m_canvasH;
		m_host.Post([this, v = std::move(v), gen, w, h]() -> std::function<void()> {
			auto img = std::make_shared<Image>(DrawTiles(v, w, h));
			return [this, img, gen]() {
				if (gen == m_drawGen) m_host.SetImage("grid", img.get());
			};
		});
	}

	int App::TileKey(int a_key)
	{
		const int cols = LayoutTiles(m_canvasW, m_canvasH).cols;
		const int n = TileCount(), old = m_tileSel;
		if (m_tabFocus) {
			// on the category tabs: Left / Right change it, Down (or Enter) goes back to the books
			switch (a_key) {
			case kLeft: SwitchCategory(-1); return 1;
			case kRight: SwitchCategory(1); return 1;
			case kDown:
			case kEnter:
				m_tabFocus = false;
				RedrawTiles();
				return 1;
			case kUp: return 1;
			default: return 0;
			}
		}
		switch (a_key) {
		case kLeft: m_tileSel = std::max(0, m_tileSel - 1); break;
		case kRight:
			// at the right edge (or the last tile): on to the next category, from any row
			if (m_tileSel % cols == cols - 1 || m_tileSel == n - 1) {
				SwitchCategory(1);
				return 1;
			}
			m_tileSel = m_tileSel + 1;
			break;
		case kUp:
			if (m_tileSel >= cols) {
				m_tileSel -= cols;
			} else {
				m_tabFocus = true;  // the top row: up to the category tabs
				RedrawTiles();
				return 1;
			}
			break;
		case kDown:
			// into the last row even when it has no tile right below
			if (m_tileSel / cols < (n - 1) / cols) m_tileSel = std::min(n - 1, m_tileSel + cols);
			break;
		case kEnter: TileEnter(); return 1;
		default: return 0;  // Back: the phone leaves the app
		}
		m_tileKey = TileKeyOf(m_tileSel);
		if (m_tileSel != old) RedrawTiles();
		return 1;
	}

	void App::TileEnter()
	{
		const int books = int(m_lib.size());
		if (m_tileSel < books) {
			ShowInfo(m_lib[std::size_t(m_tileSel)].key, "push");
			return;
		}
		switch (m_tileSel - books) {
		case kSortTile:
			m_settings.sort = (m_settings.sort + 1) % 4;
			SaveSettings();
			SortLibrary();
			RedrawTiles();
			break;
		case kRescanTile:
			Scan();
			RedrawTiles();
			break;
		case kSettingsTile: OnEvent({ kLink, "settings", 0, 0, "" }); break;
		}
	}

	// ---- events ----

	int App::OnEvent(const Event& ev)
	{
		const auto& t = ev.target;
		switch (ev.type) {
		case kOpen:
			if (t == "settings") {
				m_settingsFromSystem = true;
				Go(View::kSettings, "");
			} else if (StartsWith(t, "book/")) {
				m_settingsFromSystem = false;
				OpenDeepLink(t.substr(5));
			} else if (StartsWith(t, "gb/")) {
				// opened for an item just picked up
				m_settingsFromSystem = false;
				const auto id = t.substr(3);
				OpenGameItem(id, id == m_pickupId ? m_pickupName : std::string());
				m_pickupId.clear();
			} else if (!m_pickupId.empty() && m_settings.pickup == 2) {
				// picked up while the phone was away: shown now, once
				m_settingsFromSystem = false;
				const auto id = m_pickupId, name = m_pickupName;
				m_pickupId.clear();
				OpenGameItem(id, name);
			} else {
				if (m_view == View::kSettings && m_settingsFromSystem) m_view = View::kLibrary;
				m_settingsFromSystem = false;
				if (m_view == View::kGame && m_gameState != 1) {
					// the inventory may have changed while the phone was away
					m_gameState = 1;
					m_host.Fetch("inventory:BOOK", "inv");
				}
				Show();
			}
			return 0;
		case kLanguage:
			Show();
			return 0;
		case kClose:
			m_host.SetTimer("audio", 0);
			return 0;
		case kAction:
			if (t == "pickup") {
				// open_app did not work (the phone is away): it opens when the phone is taken out (watched by a timer),
				// or else when the reader opens next
				if (!ev.value) {
					m_host.Log("picked up: opens when the phone is taken out (" + ev.text + ")");
					if (!m_pickupId.empty()) m_host.SetTimer("pickup", 300);
				} else {
					m_pickupId.clear();
				}
			}
			return 0;
		case kTopic:
			if (t == "item_added") {
				// a book or note picked up now: it goes to the top of "newest"
				const auto j = nlohmann::json::parse(ev.text, nullptr, false);
				bool       any = false;
				if (j.is_array()) {
					for (const auto& r : j) {
						if (!r.is_object() || !r.contains("id") || !r["id"].is_string()) continue;
						const auto     id = r["id"].get<std::string>();
						GameBookSource src;
						const bool     typed = r.contains("type") && r["type"].is_string() && r["type"].get<std::string>() == "BOOK";
						if (!typed && !m_host.GameBook(id, src)) continue;
						const auto now = Num(static_cast<long long>(m_host.Now()));
						m_host.StoreSet("i:" + id, &now);
						any = true;
						PickedUp(id, r.contains("name") && r["name"].is_string() ? r["name"].get<std::string>() : std::string());
					}
				}
				if (any && m_view == View::kGame) {
					m_gameState = 1;
					m_host.Fetch("inventory:BOOK", "inv");
				}
			}
			return 0;
		case kTimer:
			if (t == "pickup") {
				if (m_pickupId.empty() || m_settings.pickup != 2) {
					m_host.SetTimer("pickup", 0);
				} else if (m_host.PhoneOut() == 1) {
					m_host.SetTimer("pickup", 0);
					m_host.Action("open_app", "{ \"id\": \"commanderj.reader\", \"path\": " + Json("gb/" + m_pickupId) + " }", "pickup");
				}
				return 0;
			}
			if (t == "audio") {
				if (m_view != View::kAudio) {
					m_host.SetTimer("audio", 0);
				} else if (m_audioPlaying) {
					// the game's answer wins when there is one (after a moment to start); else the estimate
					const double t = AudioTime();
					const int    state = m_host.SceneState(m_audio.scene);
					const bool   ended = state == 0 ? t > 2.0 : state < 0 && m_audio.total > 0.0 && t > m_audio.total + 1.5;
					if (ended) {
						m_audioPlaying = false;
						m_host.SetTimer("audio", 0);
						m_host.Log("audio log " + m_audioId + ": ended after " + Num(static_cast<long long>(t)) + " s" + (state == 0 ? " (the game says so)" : ""));
					}
					RedrawAudio();
				} else {
					RedrawAudio();
				}
			}
			return 0;
		case kKey:
			if (m_view == View::kLibrary && Tiles()) return TileKey(ev.key);
			if (m_view == View::kLibrary || m_view == View::kGame) return ListKey(ev.key);
			if (m_view == View::kAudio) return AudioKey(ev.key);
			if (m_view != View::kRead) return 0;
			if (ev.key == kRight) TurnPage(1);
			else if (ev.key == kLeft) TurnPage(-1);
			else if (ev.key == kEnter) Go(View::kMenu, "push");
			else return 0;
			return 1;
		case kText:
			if (t == "goto" && ev.value == 1 && m_book) {
				const auto s = Trim(ev.text);
				if (!s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; })) {
					const double f = std::clamp(std::atoi(s.c_str()), 0, 100) / 100.0;
					int          para = 0;
					while (para + 1 < int(m_book->paras.size()) && m_book->Fraction(para + 1) <= f) ++para;
					GoToPara(para, "pop");
					return 0;
				}
			}
			Show();
			return 0;
		case kDialog:
			if (StartsWith(t, "bm:") && m_book) {
				const auto i = std::size_t(std::atoi(t.c_str() + 3));
				if (i < m_marks.size() && ev.value == 0) {
					GoToPara(m_marks[i], "pop");
				} else if (i < m_marks.size() && ev.value == 1) {
					m_marks.erase(m_marks.begin() + std::ptrdiff_t(i));
					SaveMarks();
					Show();
				}
			}
			return 0;
		case kFetch:
			if (t == "inv" || t == "invall") {
				// "invall": the whole inventory, asked when "inventory:BOOK" came back empty (an older phone may not
				// filter by type); only its BOOK rows count
				const bool all = t == "invall";
				m_host.Log("inventory answer (" + t + ", " + (ev.value ? "ok" : "failed") + ", " + Num(static_cast<long long>(ev.text.size())) +
						   " bytes): " + ev.text.substr(0, 300));
				m_gameBooks.clear();
				if (!ev.value) {
					m_gameState = 3;
					m_gameError = ev.text;
				} else {
					m_gameState = 2;
					const auto j = nlohmann::json::parse(ev.text, nullptr, false);
					const nlohmann::json* rows = &j;
					if (j.is_object()) {
						for (const char* k : { "items", "rows", "books" })
							if (j.contains(k) && j[k].is_array()) rows = &j[k];
					}
					if (rows->is_array()) {
						for (const auto& r : *rows) {
							if (!r.is_object() || !r.contains("id")) continue;
							const auto id = r["id"].is_string() ? r["id"].get<std::string>() : std::string();
							if (id.empty()) continue;
							// a BOOK row, or (the phone's type may be wrong) a form the reader itself finds to be a book
							GameBookSource src;
							const bool     typed = r.contains("type") && r["type"].is_string() && r["type"].get<std::string>() == "BOOK";
							if (all && !typed && !m_host.GameBook(id, src)) continue;
							if (std::any_of(m_gameBooks.begin(), m_gameBooks.end(), [&](const auto& b) { return b.first == id; })) continue;
							const auto name = r.contains("name") && r["name"].is_string() ? r["name"].get<std::string>() : id;
							m_gameBooks.emplace_back(id, name.empty() ? id : name);
						}
					}
				}
				if (!all && m_gameState == 2 && m_gameBooks.empty()) {
					m_gameState = 1;
					m_host.Fetch("inventory", "invall");
					return 0;
				}
				if (all) {
					m_host.Log("inventory: " + Num(static_cast<long long>(m_gameBooks.size())) + " books in the whole inventory");
					// what the inventory holds instead: items per type, and every name of the types books could hide in
					const auto j = nlohmann::json::parse(ev.text, nullptr, false);
					if (j.is_array()) {
						std::map<std::string, int>         perType;
						std::map<std::string, std::string> names;
						for (const auto& r : j) {
							if (!r.is_object()) continue;
							const auto type = r.contains("type") && r["type"].is_string() ? r["type"].get<std::string>() : std::string("?");
							++perType[type];
							if (type == "BOOK" || type == "MISC" || type == "OTHR") {
								const auto name = r.contains("name") && r["name"].is_string() ? r["name"].get<std::string>() : std::string();
								const auto id = r.contains("id") && r["id"].is_string() ? r["id"].get<std::string>() : std::string();
								auto&      line = names[type];
								if (line.size() < 6000) line += (line.empty() ? "" : " | ") + name + " (" + id + ")";
							}
						}
						std::string counts;
						for (const auto& [type, n] : perType) counts += (counts.empty() ? "" : ", ") + type + " " + Num(n);
						m_host.Log("inventory types: " + counts);
						for (const auto& [type, line] : names) m_host.Log("inventory " + type + ": " + line);
					}
				}
				if (m_gameState == 2) {
					std::vector<std::string> order;
					for (const auto& [id, name] : m_gameBooks) order.push_back(id);
					NoteGameTimes(order);
					SortGameBooks();
				}
				CheckAudioIds();
				if (m_view == View::kGame) Show();
			} else if (StartsWith(t, "gb:")) {
				const auto id = t.substr(3);
				if (m_view != View::kLoading) return 0;  // the player went elsewhere
				if (!ev.value) {
					Fail(T("Dieses Buch kann nicht gelesen werden: ", "This book cannot be read: ") + ev.text);
					return 0;
				}
				const auto               j = nlohmann::json::parse(ev.text, nullptr, false);
				std::vector<std::string> pages;
				if (j.is_object() && j.contains("pages") && j["pages"].is_array())
					for (const auto& p : j["pages"])
						if (p.is_string()) pages.push_back(p.get<std::string>());
				std::string name = m_loadingTitle;
				if (j.is_object() && j.contains("name") && j["name"].is_string() && !j["name"].get<std::string>().empty()) name = j["name"].get<std::string>();
				InstallGameBook(id, name, pages);
			}
			return 0;
		case kLink: break;
		default: return 0;
		}

		// links
		if (t == "lib") {
			++m_loadGen;    // a book still loading stays closed
			SortLibrary();  // "recently read" changes while reading
			m_settings.cat = 0;
			Go(View::kLibrary, "pop");
		} else if (StartsWith(t, "book:")) {
			ShowInfo(t.substr(5), "push");
		} else if (StartsWith(t, "continue:")) {
			m_selKey = t.substr(9);
			OpenBook(m_selKey, View::kRead, -1);
		} else if (StartsWith(t, "sort:")) {
			m_settings.sort = std::clamp(std::atoi(t.c_str() + 5), 0, 3);
			SaveSettings();
			SortLibrary();
			Show();
		} else if (t == "info") {
			if (Entry(m_selKey)) ShowInfo(m_selKey, "pop");
			else Go(View::kLibrary, "pop");
		} else if (t == "read") {
			if (m_view == View::kInfo) {
				OpenBook(m_selKey, View::kRead, -1);
			} else if (m_book) {
				Go(View::kRead, m_view == View::kMenu || m_view == View::kToc || m_view == View::kMarks ? "pop" : "push");
			}
		} else if (t == "restart") {
			OpenBook(m_selKey, View::kRead, 0);
		} else if (t == "toc" || t == "marks") {
			const View target = t == "toc" ? View::kToc : View::kMarks;
			if (m_view == View::kInfo) {
				OpenBook(m_selKey, target, -1);
				m_tocBack = View::kInfo;
			} else {
				m_tocBack = m_view == View::kMenu ? View::kMenu : View::kRead;
				Go(target, "push");
			}
		} else if (t == "menu") {
			Go(View::kMenu, "pop");
		} else if (StartsWith(t, "go:")) {
			GoToPara(std::atoi(t.c_str() + 3), "push");
		} else if (StartsWith(t, "bm:")) {
			m_host.Dialog(t, T("Lesezeichen", "Bookmark"), T("Zu dieser Stelle springen oder das Lesezeichen löschen?", "Go to this place or delete the bookmark?"),
				T("Springen", "Go"), T("Löschen", "Delete"));
			return 0;
		} else if (t == "mark") {
			if (m_book) {
				const int  start = m_pages[std::size_t(m_page)];
				const auto it = std::lower_bound(m_marks.begin(), m_marks.end(), start);
				if (it != m_marks.end() && *it == start) m_marks.erase(it);
				else m_marks.insert(it, start);
				SaveMarks();
				m_host.Sound("ok");
				Show();
			}
		} else if (StartsWith(t, "size:")) {
			const int s = std::clamp(std::atoi(t.c_str() + 5), 0, 3);
			if (s != m_settings.size) {
				m_settings.size = s;
				SaveSettings();
				if (m_book) {
					const int para = m_pages[std::size_t(m_page)];
					m_pages = Paginate(*m_book, s);
					m_page = std::clamp(int(std::upper_bound(m_pages.begin(), m_pages.end(), para) - m_pages.begin()) - 1, 0, int(m_pages.size()) - 1);
				}
			}
			Show();
		} else if (StartsWith(t, "view:")) {
			m_settings.view = std::clamp(std::atoi(t.c_str() + 5), 0, 1);
			SaveSettings();
			Show();
		} else if (StartsWith(t, "pickup:")) {
			m_settings.pickup = std::clamp(std::atoi(t.c_str() + 7), 0, 2);
			SaveSettings();
			Show();
		} else if (StartsWith(t, "aview:")) {
			m_settings.audioStyle = std::clamp(std::atoi(t.c_str() + 6), 0, 2);
			SaveSettings();
			Show();
		} else if (StartsWith(t, "gsort:")) {
			m_settings.gameSort = std::clamp(std::atoi(t.c_str() + 6), 0, 1);
			SaveSettings();
			SortGameBooks();
			Show();
		} else if (StartsWith(t, "lang:")) {
			m_settings.language = std::clamp(std::atoi(t.c_str() + 5), 0, 2);
			SaveSettings();
			Show();
		} else if (StartsWith(t, "widget:")) {
			m_settings.widget = t.back() == '1';
			SaveSettings();
			UpdateWidget();
			Show();
		} else if (StartsWith(t, "solnet:")) {
			m_settings.solnet = t.back() == '1';
			SaveSettings();
			if (!m_settings.solnet && !m_solnetFile.empty()) {
				std::error_code ec;
				std::filesystem::remove(PathFromUtf8(m_solnetFile), ec);
			} else {
				Scan();
			}
			Show();
		} else if (t == "rescan") {
			Scan();
			Show();
		} else if (t == "settings") {
			m_settingsFromSystem = false;
			Go(View::kSettings, "push");
		} else if (t == "gamerefresh") {
			m_gameState = 1;
			m_host.Fetch("inventory:BOOK", "inv");
			Show();
		} else if (t == "game") {
			if (m_settings.cat == 0) m_settings.cat = 1;
			if (m_view == View::kLibrary || m_gameState != 2) {
				m_gameState = 1;
				m_host.Fetch("inventory:BOOK", "inv");
			}
			Go(View::kGame, m_view == View::kLibrary ? "push" : "pop");
		} else if (StartsWith(t, "gb:")) {
			const auto id = t.substr(3);
			// Back comes to this row of its category
			m_settings.cat = IsAudioId(id) ? 2 : 1;
			m_listKey[std::size_t(m_settings.cat)] = t;
			for (const auto& [bid, name] : m_gameBooks)
				if (bid == id) m_loadingTitle = name;
			const uint32_t gen = ++m_loadGen;
			Go(View::kLoading, "push");
			GameBookSource src;
			if (!m_host.GameBook(id, src)) {
				m_host.Fetch("book:" + id, t);  // the phone reads it
				return 0;
			}
			// the reader reads the text itself from the game's string files
			const std::string dir = m_host.GameDataDir(), lang = m_host.GameLanguage(), player = m_host.PlayerName(), name = m_loadingTitle;
			m_host.Post([this, gen, id, name, src, dir, lang, player]() -> std::function<void()> {
				std::vector<std::string> pages;
				std::string              err;
				const uint32_t           formId = uint32_t(std::strtoul(id.c_str(), nullptr, 16));
				if (IsAudioLog(dir, src.plugin, formId)) {
					AudioLog log;
					if (ReadAudioLog(dir, src.plugin, formId, lang, player, log, err)) {
						return [this, gen, id, name, log, err]() {
							if (gen != m_loadGen || m_view != View::kLoading) return;
							InstallAudio(id, name, log, err);
						};
					}
				}
				const bool ok = ReadGameBookPages(dir, src.plugin, formId, src.textId, lang, player, pages, err);
				return [this, gen, id, name, pages, err, ok, src]() {
					if (gen != m_loadGen || m_view != View::kLoading) return;
					if (!ok) {
						m_host.Log("game book " + id + " (" + src.plugin + "): " + err);
						Fail(T("Dieses Buch kann nicht gelesen werden: ", "This book cannot be read: ") + err);
						return;
					}
					InstallGameBook(id, name, pages);
				};
			});
		}
		return 0;
	}

	void App::InstallGameBook(const std::string& a_id, const std::string& a_name, const std::vector<std::string>& a_pages)
	{
		m_bookEntryKey.clear();
		m_readBack = View::kGame;
		m_host.StoreSet("r:" + a_id, &kOne);
		if (m_settings.cat == 2) {
			m_settings.cat = 1;
			m_listKey[1] = "gb:" + a_id;
		}
		m_tocBack = View::kRead;
		std::string saved;
		int         para = 0;
		if (m_host.StoreGet("p:g" + a_id, saved)) para = std::atoi(saved.c_str());
		InstallBook(BookFromPages(a_name, a_pages), "g" + a_id, para);
		Go(View::kRead, "push");
	}

	// ---- audio logs ----

	void App::CheckAudioIds()
	{
		// which books are audio logs, and which have nothing to read: the plugin files are read on the worker
		std::vector<std::pair<std::string, GameBookSource>> books;
		for (const auto& [id, name] : m_gameBooks) {
			GameBookSource src;
			if (m_host.GameBook(id, src)) books.emplace_back(id, src);
		}
		if (books.empty()) return;
		const std::string dir = m_host.GameDataDir();
		m_host.Post([this, books, dir]() -> std::function<void()> {
			std::set<std::string> audio, empty;
			for (const auto& [id, src] : books) {
				const uint32_t formId = uint32_t(std::strtoul(id.c_str(), nullptr, 16));
				if (IsAudioLog(dir, src.plugin, formId)) audio.insert(id);
				else if (IsEmptyBook(dir, src.plugin, formId)) empty.insert(id);
			}
			return [this, audio, empty]() {
				// books with nothing to read (skill magazines) leave the list
				const auto before = m_gameBooks.size();
				m_gameBooks.erase(std::remove_if(m_gameBooks.begin(), m_gameBooks.end(), [&](const auto& b) { return empty.count(b.first) != 0; }),
					m_gameBooks.end());
				if (m_gameBooks.size() != before) m_host.Log("inventory: " + Num(static_cast<long long>(before - m_gameBooks.size())) + " without text left out");
				if (audio == m_audioIds && m_gameBooks.size() == before) return;
				m_audioIds = audio;
				if (m_view == View::kGame) Show();
			};
		});
	}

	void App::InstallAudio(const std::string& a_id, const std::string& a_name, const AudioLog& a_log, const std::string& a_error)
	{
		if (!a_error.empty()) m_host.Log("audio log " + a_id + ": " + a_error);
		if (!a_log.debug.empty()) m_host.Log("audio log " + a_id + ": " + a_log.debug);
		m_host.Log("audio log " + a_id + ": scene " + HexId(a_log.scene) + ", " + Num(static_cast<long long>(a_log.lines.size())) + " lines, about " +
				   Num(static_cast<long long>(a_log.total)) + " s");
		if (a_id != m_audioId) {
			if (m_audioPlaying) m_host.PlayScene(m_audio.scene, false);  // one at a time
			m_audioPlaying = false;
			m_audioId = a_id;
			m_audio = a_log;
			m_audioTitle = a_name;
			m_audioStatus.clear();
		}
		m_audioIds.insert(a_id);
		m_host.StoreSet("r:" + a_id, &kOne);
		m_settings.cat = 2;
		m_listKey[2] = "gb:" + a_id;
		if (!m_audio.scene) m_audioStatus = T("Zu diesem Audio-Log fehlt die Szene im Spiel.", "The game scene of this audio log is unknown.");
		Go(View::kAudio, "push");
	}

	double App::AudioTime() const { return m_audioPlaying ? double(m_host.NowMs() - m_audioStartMs) / 1000.0 : 0.0; }

	void App::AudioToggle()
	{
		if (m_audioPlaying) {
			m_host.PlayScene(m_audio.scene, false);
			m_audioPlaying = false;
			m_host.SetTimer("audio", 0);
			m_host.Sound("back");
		} else if (m_audio.scene) {
			if (m_host.PlayScene(m_audio.scene, true)) {
				m_audioPlaying = true;
				m_audioStartMs = m_host.NowMs();
				m_audioStatus.clear();
				m_host.SetTimer("audio", 100);
			} else {
				m_audioStatus = T("Das Spiel hat die Aufnahme nicht gestartet. Details stehen in der StarPhoneReader.log.",
					"The game did not start the recording. See StarPhoneReader.log.");
			}
		}
		RedrawAudio();
	}

	int App::AudioKey(int a_key)
	{
		switch (a_key) {
		case kEnter: AudioToggle(); return 1;
		case kLeft:
		case kRight:
			m_settings.audioStyle = (m_settings.audioStyle + (a_key == kRight ? 1 : 2)) % 3;
			SaveSettings();
			RedrawAudio();
			return 1;
		case kBack:
			m_host.SetTimer("audio", 0);  // it plays on in the game
			Go(View::kGame, "pop");
			return 1;
		default: return 1;
		}
	}

	void App::RedrawAudio()
	{
		if (m_view != View::kAudio) return;
		if (m_audioDrawing) {
			m_audioDirty = true;  // one picture at a time: the newest state goes next
			return;
		}
		AudioView v;
		v.label = T("AUDIO-LOG", "AUDIO LOG");
		v.title = m_audioTitle;
		v.headerLeft = m_audio.headerLeft;
		v.headerRight = m_audio.headerRight;
		v.lines = m_audio.lines;
		v.total = m_audio.total;
		v.t = AudioTime();
		v.playing = m_audioPlaying;
		v.style = m_settings.audioStyle;
		v.status = m_audioStatus;
		v.emptyText = T("Für dieses Audio-Log wurde kein Text gefunden. Abspielen geht trotzdem.",
			"No transcript was found for this audio log. It can still play.");
		v.approx = T("ca. ", "about ");
		v.prompts = { { "Enter", m_audioPlaying ? T("Stopp", "Stop") : T("Abspielen", "Play") }, { "\xE2\x86\x90\xE2\x86\x92", T("Anzeige", "Display") },
			{ T("Rücktaste", "Backspace"), T("Zurück", "Back") } };
		m_host.CanvasSize(m_canvasW, m_canvasH);
		const int w = std::clamp(m_canvasW, 64, 2048), h = std::clamp(m_canvasH, 64, 2048);
		m_audioDrawing = true;
		m_host.Post([this, v = std::move(v), w, h]() -> std::function<void()> {
			auto img = std::make_shared<Image>(DrawAudio(v, w, h));
			return [this, img]() {
				m_audioDrawing = false;
				if (m_view == View::kAudio) m_host.SetImage("audio", img.get());
				if (m_audioDirty) {
					m_audioDirty = false;
					RedrawAudio();
				}
			};
		});
	}

	// ---- books you carry: newest first ----

	void App::NoteGameTimes(const std::vector<std::string>& a_order)
	{
		// when each book came in: from the item_added topic, else the first time the reader saw it in the inventory.
		// Books seen for the first time together are ordered as the inventory lists them (later = newer).
		const int64_t now = m_host.Now();
		std::string   v;
		int64_t       lastLook = 0;
		if (m_host.StoreGet("gv", v)) lastLook = std::atoll(v.c_str());
		std::map<std::string, int64_t> times;
		m_gameNew.clear();
		for (std::size_t i = 0; i < a_order.size(); ++i) {
			const auto& id = a_order[i];
			int64_t     t = 0;
			if (m_host.StoreGet("i:" + id, v)) t = std::atoll(v.c_str());
			if (t <= 0) {
				t = now;
				const auto s = Num(static_cast<long long>(t));
				m_host.StoreSet("i:" + id, &s);
				if (lastLook > 0) m_gameNew.insert(id);  // not on the very first look: then everything would be "new"
			} else if (lastLook > 0 && t > lastLook) {
				m_gameNew.insert(id);
			}
			times[id] = t * 100000 + int64_t(i);  // same second: the inventory's order
		}
		// books no longer carried are forgotten (picked up again later, they count as new)
		for (const auto& [id, t] : m_gameTimes)
			if (!times.count(id)) {
				m_host.StoreSet("i:" + id, nullptr);
				m_host.StoreSet("r:" + id, nullptr);
			}
		m_gameTimes = std::move(times);
		const auto s = Num(static_cast<long long>(now));
		m_host.StoreSet("gv", &s);
	}

	void App::SortGameBooks()
	{
		if (m_settings.gameSort == 1) {
			std::stable_sort(m_gameBooks.begin(), m_gameBooks.end(), [](const auto& a, const auto& b) { return Lower(a.second) < Lower(b.second); });
			return;
		}
		std::stable_sort(m_gameBooks.begin(), m_gameBooks.end(), [this](const auto& a, const auto& b) {
			const auto ta = m_gameTimes.count(a.first) ? m_gameTimes.at(a.first) : 0, tb = m_gameTimes.count(b.first) ? m_gameTimes.at(b.first) : 0;
			if (ta != tb) return ta > tb;
			return Lower(a.second) < Lower(b.second);
		});
	}

	// ---- items picked up ----

	void App::PickedUp(const std::string& a_id, const std::string& a_name)
	{
		const std::string name = a_name.empty() ? T("Neues Fundstück", "New find") : a_name;
		m_host.Log("picked up " + a_id + " (" + name + ")");
		if (m_settings.pickup == 1) {
			m_host.Action("message",
				"{ \"title\": " + Json(T("Reader", "Reader")) + ", \"text\": " +
					Json(T("Neu im Inventar: ", "New in your inventory: ") + name + T(". Lies es im Reader unter „Aus dem Inventar“.", ". Read it in the Reader under \u201cBooks you carry\u201d.")) + " }",
				"msg");
		} else if (m_settings.pickup == 2) {
			// open it now if the phone is in hand; else when the reader opens next
			m_pickupId = a_id;
			m_pickupName = name;
			m_host.Action("open_app", "{ \"id\": \"commanderj.reader\", \"path\": " + Json("gb/" + a_id) + " }", "pickup");
		}
	}

	void App::OpenGameItem(const std::string& a_id, const std::string& a_name)
	{
		if (!std::any_of(m_gameBooks.begin(), m_gameBooks.end(), [&](const auto& b) { return b.first == a_id; }))
			m_gameBooks.insert(m_gameBooks.begin(), { a_id, a_name.empty() ? a_id : a_name });
		m_gameState = 0;  // Back shows the list asked anew
		m_view = View::kGame;
		OnEvent({ kLink, "gb:" + a_id, 0, 0, "" });
	}
}

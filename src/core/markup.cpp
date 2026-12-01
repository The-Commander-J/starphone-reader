#include "core/markup.h"

#include "core/util.h"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <unordered_map>

namespace Reader
{
	namespace
	{
		const std::unordered_map<std::string_view, uint32_t>& Entities()
		{
			static const std::unordered_map<std::string_view, uint32_t> k = {
				{ "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 },
				{ "shy", 0xAD }, { "ensp", 0x2002 }, { "emsp", 0x2003 }, { "thinsp", 0x2009 }, { "zwnj", 0x200C }, { "zwj", 0x200D },
				{ "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "sbquo", 0x201A },
				{ "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bdquo", 0x201E }, { "laquo", 0xAB }, { "raquo", 0xBB },
				{ "lsaquo", 0x2039 }, { "rsaquo", 0x203A }, { "hellip", 0x2026 }, { "bull", 0x2022 }, { "middot", 0xB7 },
				{ "copy", 0xA9 }, { "reg", 0xAE }, { "trade", 0x2122 }, { "deg", 0xB0 }, { "sect", 0xA7 }, { "para", 0xB6 },
				{ "dagger", 0x2020 }, { "Dagger", 0x2021 }, { "prime", 0x2032 }, { "Prime", 0x2033 }, { "times", 0xD7 },
				{ "divide", 0xF7 }, { "plusmn", 0xB1 }, { "frac12", 0xBD }, { "frac14", 0xBC }, { "frac34", 0xBE },
				{ "sup1", 0xB9 }, { "sup2", 0xB2 }, { "sup3", 0xB3 }, { "euro", 0x20AC }, { "pound", 0xA3 }, { "yen", 0xA5 },
				{ "cent", 0xA2 }, { "iexcl", 0xA1 }, { "iquest", 0xBF }, { "szlig", 0xDF }, { "auml", 0xE4 }, { "ouml", 0xF6 },
				{ "uuml", 0xFC }, { "Auml", 0xC4 }, { "Ouml", 0xD6 }, { "Uuml", 0xDC }, { "aacute", 0xE1 }, { "eacute", 0xE9 },
				{ "iacute", 0xED }, { "oacute", 0xF3 }, { "uacute", 0xFA }, { "Aacute", 0xC1 }, { "Eacute", 0xC9 },
				{ "Iacute", 0xCD }, { "Oacute", 0xD3 }, { "Uacute", 0xDA }, { "agrave", 0xE0 }, { "egrave", 0xE8 },
				{ "igrave", 0xEC }, { "ograve", 0xF2 }, { "ugrave", 0xF9 }, { "Agrave", 0xC0 }, { "Egrave", 0xC8 },
				{ "acirc", 0xE2 }, { "ecirc", 0xEA }, { "icirc", 0xEE }, { "ocirc", 0xF4 }, { "ucirc", 0xFB }, { "Ecirc", 0xCA },
				{ "atilde", 0xE3 }, { "otilde", 0xF5 }, { "ntilde", 0xF1 }, { "Ntilde", 0xD1 }, { "ccedil", 0xE7 },
				{ "Ccedil", 0xC7 }, { "euml", 0xEB }, { "iuml", 0xEF }, { "yuml", 0xFF }, { "aring", 0xE5 }, { "Aring", 0xC5 },
				{ "aelig", 0xE6 }, { "AElig", 0xC6 }, { "oslash", 0xF8 }, { "Oslash", 0xD8 }, { "oelig", 0x153 },
				{ "OElig", 0x152 }, { "scaron", 0x161 }, { "Scaron", 0x160 }, { "zcaron", 0x17E }, { "Zcaron", 0x17D },
				{ "larr", 0x2190 }, { "rarr", 0x2192 }, { "uarr", 0x2191 }, { "darr", 0x2193 }, { "harr", 0x2194 },
				{ "le", 0x2264 }, { "ge", 0x2265 }, { "ne", 0x2260 }, { "asymp", 0x2248 }, { "infin", 0x221E },
				{ "minus", 0x2212 }, { "alpha", 0x3B1 }, { "beta", 0x3B2 }, { "gamma", 0x3B3 }, { "delta", 0x3B4 },
				{ "pi", 0x3C0 }, { "mu", 0x3BC }, { "Omega", 0x3A9 }, { "omega", 0x3C9 }, { "lambda", 0x3BB },
			};
			return k;
		}

		std::string LowerName(std::string_view s)
		{
			std::string o = Lower(s);
			return o;
		}

		std::string Local(const std::string& q)
		{
			const auto c = q.find(':');
			return c == std::string::npos ? q : q.substr(c + 1);
		}

		bool NameChar(char c) { return !(c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '/' || c == '>' || c == '='); }
	}

	std::string DecodeEntities(std::string_view s)
	{
		if (s.find('&') == std::string_view::npos) return std::string(s);
		std::string o;
		o.reserve(s.size());
		for (std::size_t i = 0; i < s.size(); ++i) {
			if (s[i] != '&') {
				o += s[i];
				continue;
			}
			const auto semi = s.find(';', i + 1);
			if (semi == std::string_view::npos || semi - i > 12) {
				o += '&';
				continue;
			}
			const auto name = s.substr(i + 1, semi - i - 1);
			uint32_t   cp = 0;
			if (!name.empty() && name[0] == '#') {
				const bool  hex = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
				std::string digits(name.substr(hex ? 2 : 1));
				char*       end = nullptr;
				cp = digits.empty() ? 0 : uint32_t(std::strtoul(digits.c_str(), &end, hex ? 16 : 10));
				if (!end || *end) cp = 0;
			} else if (const auto it = Entities().find(name); it != Entities().end()) {
				cp = it->second;
			}
			if (!cp) {
				o += '&';
				continue;
			}
			AppendUtf8(o, cp);
			i = semi;
		}
		return o;
	}

	std::vector<Token> Tokenize(std::string_view x)
	{
		std::vector<Token> out;
		std::size_t        i = 0;
		auto               text = [&](std::string_view t) {
            if (t.empty()) return;
            if (!out.empty() && out.back().kind == Token::Kind::kText) {
                out.back().text += DecodeEntities(t);
                return;
            }
            Token k;
            k.text = DecodeEntities(t);
            out.push_back(std::move(k));
		};
		while (i < x.size()) {
			const auto lt = x.find('<', i);
			if (lt == std::string_view::npos) {
				text(x.substr(i));
				break;
			}
			text(x.substr(i, lt - i));
			i = lt;
			if (x.substr(i, 4) == "<!--") {
				const auto e = x.find("-->", i + 4);
				i = e == std::string_view::npos ? x.size() : e + 3;
				continue;
			}
			if (x.substr(i, 9) == "<![CDATA[") {
				const auto e = x.find("]]>", i + 9);
				const auto body = x.substr(i + 9, (e == std::string_view::npos ? x.size() : e) - i - 9);
				Token      k;
				k.text = std::string(body);
				if (!out.empty() && out.back().kind == Token::Kind::kText) out.back().text += k.text;
				else out.push_back(std::move(k));
				i = e == std::string_view::npos ? x.size() : e + 3;
				continue;
			}
			if (x.substr(i, 2) == "<?" || x.substr(i, 2) == "<!") {
				const auto e = x.find('>', i);
				i = e == std::string_view::npos ? x.size() : e + 1;
				continue;
			}
			// a tag: find its end, minding quoted attribute values
			std::size_t j = i + 1;
			char        quote = 0;
			for (; j < x.size(); ++j) {
				if (quote) {
					if (x[j] == quote) quote = 0;
				} else if (x[j] == '"' || x[j] == '\'') {
					quote = x[j];
				} else if (x[j] == '>') {
					break;
				}
			}
			const auto body = x.substr(i + 1, j - i - 1);
			i = j < x.size() ? j + 1 : x.size();
			if (body.empty() || body[0] == ' ') {
				text("<");  // a stray "<"
				i = lt + 1;
				continue;
			}
			Token k;
			std::size_t p = 0;
			if (body[0] == '/') {
				k.kind = Token::Kind::kClose;
				p = 1;
			} else {
				k.kind = Token::Kind::kOpen;
			}
			std::size_t n = p;
			while (n < body.size() && NameChar(body[n])) ++n;
			k.qname = LowerName(body.substr(p, n - p));
			k.name = Local(k.qname);
			if (k.kind == Token::Kind::kOpen) {
				std::size_t a = n;
				while (a < body.size()) {
					while (a < body.size() && (body[a] == ' ' || body[a] == '\t' || body[a] == '\n' || body[a] == '\r')) ++a;
					if (a >= body.size()) break;
					if (body[a] == '/') {
						if (a == body.size() - 1) k.kind = Token::Kind::kEmpty;
						++a;
						continue;
					}
					std::size_t an = a;
					while (an < body.size() && NameChar(body[an])) ++an;
					const auto aname = LowerName(body.substr(a, an - a));
					a = an;
					while (a < body.size() && (body[a] == ' ' || body[a] == '\t' || body[a] == '\n' || body[a] == '\r')) ++a;
					std::string value;
					if (a < body.size() && body[a] == '=') {
						++a;
						while (a < body.size() && (body[a] == ' ' || body[a] == '\t' || body[a] == '\n' || body[a] == '\r')) ++a;
						if (a < body.size() && (body[a] == '"' || body[a] == '\'')) {
							const char q = body[a];
							const auto e = body.find(q, a + 1);
							value = std::string(body.substr(a + 1, (e == std::string_view::npos ? body.size() : e) - a - 1));
							a = e == std::string_view::npos ? body.size() : e + 1;
						} else {
							std::size_t e = a;
							while (e < body.size() && NameChar(body[e])) ++e;
							value = std::string(body.substr(a, e - a));
							a = e;
						}
					}
					if (an == a && value.empty() && aname.empty()) ++a;  // never stall
					if (!aname.empty()) k.attrs[aname] = DecodeEntities(value);
				}
			}
			if (k.name.empty()) continue;
			out.push_back(std::move(k));
		}
		return out;
	}

	namespace
	{
		const std::set<std::string_view> kBlocks = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6", "li", "ul", "ol", "dl", "dd", "dt",
			"blockquote", "section", "article", "header", "footer", "aside", "main", "nav", "figure", "figcaption", "table", "tr",
			"thead", "tbody", "tfoot", "caption", "pre", "address", "center", "body", "html", "hgroup", "details", "summary" };
		const std::set<std::string_view> kSkip = { "head", "script", "style", "svg", "math", "noscript", "template", "object" };

		bool IsHeading(const std::string& n) { return n.size() == 2 && n[0] == 'h' && n[1] >= '1' && n[1] <= '6'; }

		// "* * *", "***", "# # #", "~", "§" ...: a scene break
		bool IsBreakText(const std::string& t)
		{
			if (t.empty() || CodePoints(t) > 12) return false;
			for (std::size_t i = 0; i < t.size();) {
				const auto c = static_cast<unsigned char>(t[i]);
				if (c == '*' || c == '#' || c == '~' || c == ' ' || c == '-' || c == '=' || c == '+' || c == 'o' || c == '.') {
					++i;
					continue;
				}
				// U+2022 bullet, U+00B7 middle dot, U+2042 asterism, U+2014 em dash, U+00A7 section sign, U+2726..U+2731 stars
				if (t.compare(i, 3, "\xE2\x80\xA2") == 0 || t.compare(i, 3, "\xE2\x81\x82") == 0 || t.compare(i, 3, "\xE2\x80\x94") == 0 ||
					(t.compare(i, 2, "\xE2\x9C") == 0 && i + 2 < t.size())) {
					i += 3;
					continue;
				}
				if (t.compare(i, 2, "\xC2\xB7") == 0 || t.compare(i, 2, "\xC2\xA7") == 0) {
					i += 2;
					continue;
				}
				return false;
			}
			return t.find_first_not_of(" .-o") != std::string::npos;
		}
	}

	HtmlText HtmlToText(std::string_view a_xhtml)
	{
		HtmlText                 r;
		const auto               tokens = Tokenize(a_xhtml);
		std::string              buf;
		int                      skip = 0, heading = 0, pre = 0, inTitle = 0;
		std::vector<std::string> anchorsWaiting;

		auto push = [&](std::string text, uint8_t kind) {
			for (auto& id : anchorsWaiting) r.anchors.emplace(id, int(r.paras.size()));
			anchorsWaiting.clear();
			if (kind == Para::kText && IsBreakText(text)) {
				// one scene break, not two in a row
				if (!r.paras.empty() && r.paras.back().kind == Para::kBreak) return;
				r.paras.push_back({ "* * *", Para::kBreak });
				return;
			}
			r.paras.push_back({ std::move(text), kind });
		};
		auto flush = [&]() {
			if (buf.empty()) return;
			const auto kind = heading > 0 ? Para::kHeading : Para::kText;
			if (pre > 0) {
				for (auto& line : Split(CleanText(buf), '\n')) {
					auto t = Collapse(line);
					if (!t.empty()) push(std::move(t), kind);
				}
			} else {
				auto t = Collapse(CleanText(buf));
				if (!t.empty() && t != "\xE2\x80\xA2") push(std::move(t), kind);
			}
			buf.clear();
		};

		for (const auto& t : tokens) {
			if (t.kind == Token::Kind::kText) {
				if (inTitle) r.title += t.text;
				else if (!skip) buf += t.text;
				continue;
			}
			const auto& n = t.name;
			if (t.kind != Token::Kind::kClose) {
				if (n == "title" && skip) {
					inTitle += t.kind == Token::Kind::kOpen;
					continue;
				}
				if (kSkip.count(n)) {
					if (t.kind == Token::Kind::kOpen) ++skip;
					continue;
				}
				if (skip) continue;
				const auto id = t.Attr("id");
				if (n == "br") {
					flush();
					if (!id.empty()) anchorsWaiting.push_back(id);
					continue;
				}
				if (n == "hr") {
					flush();
					if (!id.empty()) anchorsWaiting.push_back(id);
					push("* * *", Para::kText);
					continue;
				}
				if (n == "img" || n == "image") {
					if (!id.empty()) anchorsWaiting.push_back(id);
					continue;
				}
				if (kBlocks.count(n) || IsHeading(n)) {
					flush();
					if (IsHeading(n) && t.kind == Token::Kind::kOpen) ++heading;
					if (n == "pre" && t.kind == Token::Kind::kOpen) ++pre;
					if (n == "li" && t.kind == Token::Kind::kOpen) buf = "\xE2\x80\xA2 ";
				}
				if (!id.empty()) {
					// an id inside the current paragraph: it starts in the paragraph being collected
					if (buf.empty() || Trim(buf).empty() || buf == "\xE2\x80\xA2 ") anchorsWaiting.push_back(id);
					else r.anchors.emplace(id, int(r.paras.size()));
				}
				if (n == "td" || n == "th") buf += ' ';
				continue;
			}
			// closing tag
			if (n == "title" && inTitle) {
				--inTitle;
				continue;
			}
			if (kSkip.count(n)) {
				if (skip) --skip;
				continue;
			}
			if (skip) continue;
			if (kBlocks.count(n) || IsHeading(n)) {
				flush();
				if (IsHeading(n) && heading) --heading;
				if (n == "pre" && pre) --pre;
			}
			if (n == "td" || n == "th") buf += ' ';
		}
		flush();
		for (auto& id : anchorsWaiting) r.anchors.emplace(id, int(r.paras.size()));
		const int last = std::max(0, int(r.paras.size()) - 1);
		for (auto& [id, at] : r.anchors) at = std::min(at, last);
		r.title = Collapse(CleanText(r.title));
		return r;
	}
}

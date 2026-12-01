#include "core/util.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace Reader
{
	namespace
	{
		// decodes one code point at a_i (advanced); invalid sequences give U+FFFD and advance one byte
		uint32_t Next(std::string_view s, std::size_t& i)
		{
			const auto c = static_cast<unsigned char>(s[i]);
			int        len = 0;
			uint32_t   cp = 0;
			if (c < 0x80) {
				++i;
				return c;
			} else if ((c >> 5) == 0x6) {
				len = 2, cp = c & 0x1F;
			} else if ((c >> 4) == 0xE) {
				len = 3, cp = c & 0x0F;
			} else if ((c >> 3) == 0x1E) {
				len = 4, cp = c & 0x07;
			} else {
				++i;
				return 0xFFFD;
			}
			if (i + std::size_t(len) > s.size()) {
				++i;
				return 0xFFFD;
			}
			for (int k = 1; k < len; ++k) {
				const auto d = static_cast<unsigned char>(s[i + std::size_t(k)]);
				if ((d >> 6) != 0x2) {
					++i;
					return 0xFFFD;
				}
				cp = (cp << 6) | (d & 0x3F);
			}
			// overlong forms and surrogates are invalid
			if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
				(cp >= 0xD800 && cp <= 0xDFFF)) {
				++i;
				return 0xFFFD;
			}
			i += std::size_t(len);
			return cp;
		}

		bool IsSpace(uint32_t cp)
		{
			return cp == ' ' || cp == '\t' || cp == '\n' || cp == '\r' || cp == '\f' || cp == '\v';
		}

		// Windows-1252 bytes 0x80..0x9F
		constexpr uint16_t kCp1252[32] = { 0x20AC, 0xFFFD, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
			0x2039, 0x0152, 0xFFFD, 0x017D, 0xFFFD, 0xFFFD, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122,
			0x0161, 0x203A, 0x0153, 0xFFFD, 0x017E, 0x0178 };
	}

	void AppendUtf8(std::string& o, uint32_t cp)
	{
		if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
		if (cp < 0x80) {
			o += char(cp);
		} else if (cp < 0x800) {
			o += char(0xC0 | (cp >> 6));
			o += char(0x80 | (cp & 0x3F));
		} else if (cp < 0x10000) {
			o += char(0xE0 | (cp >> 12));
			o += char(0x80 | ((cp >> 6) & 0x3F));
			o += char(0x80 | (cp & 0x3F));
		} else {
			o += char(0xF0 | (cp >> 18));
			o += char(0x80 | ((cp >> 12) & 0x3F));
			o += char(0x80 | ((cp >> 6) & 0x3F));
			o += char(0x80 | (cp & 0x3F));
		}
	}

	std::string Json(std::string_view s)
	{
		std::string o;
		o.reserve(s.size() + 2);
		o += '"';
		for (std::size_t i = 0; i < s.size();) {
			const auto c = static_cast<unsigned char>(s[i]);
			if (c < 0x80) {
				++i;
				if (c == '"' || c == '\\') o += '\\', o += char(c);
				else if (c < 0x20 || c == 0x7F) o += ' ';
				else o += char(c);
				continue;
			}
			AppendUtf8(o, Next(s, i));
		}
		o += '"';
		return o;
	}

	std::string Lower(std::string_view s)
	{
		std::string o(s);
		for (auto& c : o)
			if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
		return o;
	}

	std::string Trim(std::string_view s)
	{
		std::size_t b = 0, e = s.size();
		while (b < e && IsSpace(static_cast<unsigned char>(s[b]))) ++b;
		while (e > b && IsSpace(static_cast<unsigned char>(s[e - 1]))) --e;
		return std::string(s.substr(b, e - b));
	}

	std::string Collapse(std::string_view s)
	{
		std::string o;
		o.reserve(s.size());
		bool space = false;
		for (const char c : s) {
			if (IsSpace(static_cast<unsigned char>(c))) {
				space = !o.empty();
				continue;
			}
			if (space) o += ' ';
			space = false;
			o += c;
		}
		return o;
	}

	bool StartsWith(std::string_view t, std::string_view p) { return t.size() >= p.size() && t.substr(0, p.size()) == p; }
	bool EndsWith(std::string_view t, std::string_view x) { return t.size() >= x.size() && t.substr(t.size() - x.size()) == x; }
	bool IEquals(std::string_view a, std::string_view b) { return a.size() == b.size() && Lower(a) == Lower(b); }

	std::string HashHex(std::string_view s)
	{
		uint64_t h = 1469598103934665603ull;
		for (const char c : s) {
			h ^= static_cast<unsigned char>(c);
			h *= 1099511628211ull;
		}
		static const char* kHex = "0123456789abcdef";
		std::string        o(16, '0');
		for (int i = 15; i >= 0; --i, h >>= 4) o[std::size_t(i)] = kHex[h & 0xF];
		return o;
	}

	bool IsUtf8(std::string_view s)
	{
		for (std::size_t i = 0; i < s.size();) {
			const auto c = static_cast<unsigned char>(s[i]);
			if (c < 0x80) {
				++i;
				continue;
			}
			const std::size_t at = i;
			const uint32_t    cp = Next(s, i);
			if (cp == 0xFFFD && !(i - at == 3 && s.substr(at, 3) == "\xEF\xBF\xBD")) return false;
		}
		return true;
	}

	std::string ToUtf8(std::string_view b)
	{
		std::string o;
		auto        utf16 = [&](bool le) {
            for (std::size_t i = 2; i + 1 < b.size(); i += 2) {
                uint32_t u = le ? uint32_t(uint8_t(b[i])) | uint32_t(uint8_t(b[i + 1])) << 8 : uint32_t(uint8_t(b[i])) << 8 | uint8_t(b[i + 1]);
                if (u >= 0xD800 && u <= 0xDBFF && i + 3 < b.size()) {
                    const uint32_t l = le ? uint32_t(uint8_t(b[i + 2])) | uint32_t(uint8_t(b[i + 3])) << 8
                                          : uint32_t(uint8_t(b[i + 2])) << 8 | uint8_t(b[i + 3]);
                    if (l >= 0xDC00 && l <= 0xDFFF) {
                        u = 0x10000 + ((u - 0xD800) << 10) + (l - 0xDC00);
                        i += 2;
                    }
                }
                AppendUtf8(o, u);
            }
		};
		if (b.size() >= 3 && b.substr(0, 3) == "\xEF\xBB\xBF") return std::string(b.substr(3));
		if (b.size() >= 2 && b[0] == '\xFF' && b[1] == '\xFE') {
			utf16(true);
			return o;
		}
		if (b.size() >= 2 && b[0] == '\xFE' && b[1] == '\xFF') {
			utf16(false);
			return o;
		}
		if (IsUtf8(b)) return std::string(b);
		o.reserve(b.size() + b.size() / 8);
		for (const char ch : b) {
			const auto c = static_cast<unsigned char>(ch);
			if (c < 0x80) o += ch;
			else if (c < 0xA0) AppendUtf8(o, kCp1252[c - 0x80]);
			else AppendUtf8(o, c);
		}
		return o;
	}

	std::string CleanText(std::string_view s)
	{
		std::string o;
		o.reserve(s.size());
		for (std::size_t i = 0; i < s.size();) {
			const auto c = static_cast<unsigned char>(s[i]);
			if (c < 0x80) {
				o += s[i++];
				continue;
			}
			const uint32_t cp = Next(s, i);
			if (cp == 0xAD || cp == 0x200B || cp == 0x200C || cp == 0x200D || cp == 0x2060 || cp == 0xFEFF) continue;
			if (cp == 0xA0 || cp == 0x202F || cp == 0x2007 || (cp >= 0x2000 && cp <= 0x200A)) {
				o += ' ';
				continue;
			}
			AppendUtf8(o, cp);
		}
		return o;
	}

	std::size_t CodePoints(std::string_view s)
	{
		std::size_t n = 0;
		for (const char c : s)
			if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
		return n;
	}

	std::string Shorten(std::string_view s, std::size_t a_max)
	{
		if (CodePoints(s) <= a_max) return std::string(s);
		std::size_t n = 0, i = 0;
		for (; i < s.size(); ++i) {
			if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) {
				if (n == a_max - 1) break;
				++n;
			}
		}
		std::string o = Trim(s.substr(0, i));
		return o + "\xE2\x80\xA6";
	}

	std::filesystem::path PathFromUtf8(std::string_view s) { return std::filesystem::path(std::u8string(s.begin(), s.end())); }

	std::string Utf8(const std::filesystem::path& p)
	{
		const auto u = p.u8string();
		return std::string(u.begin(), u.end());
	}

	std::optional<std::string> ReadFile(const std::filesystem::path& p, std::size_t a_max)
	{
		std::ifstream f(p, std::ios::binary);
		if (!f) return std::nullopt;
		f.seekg(0, std::ios::end);
		const auto size = f.tellg();
		if (size < 0 || std::size_t(size) > a_max) return std::nullopt;
		f.seekg(0);
		std::string data(std::size_t(size), '\0');
		if (size > 0 && !f.read(data.data(), size)) return std::nullopt;
		return data;
	}

	bool WriteFile(const std::filesystem::path& p, std::string_view b)
	{
		std::error_code ec;
		if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path(), ec);
		const auto    tmp = std::filesystem::path(p).concat(".tmp");
		std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
		if (!f) return false;
		f.write(b.data(), std::streamsize(b.size()));
		f.close();
		if (!f) return false;
		std::filesystem::rename(tmp, p, ec);
		return !ec;
	}

	std::vector<std::string> Split(std::string_view s, char sep)
	{
		std::vector<std::string> out;
		std::size_t              at = 0;
		while (true) {
			const auto e = s.find(sep, at);
			out.emplace_back(s.substr(at, e == std::string_view::npos ? std::string_view::npos : e - at));
			if (e == std::string_view::npos) break;
			at = e + 1;
		}
		return out;
	}

	std::string ResolveHref(std::string_view a_base, std::string_view a_href, std::string* a_fragment)
	{
		std::string href(a_href);
		if (const auto h = href.find('#'); h != std::string::npos) {
			if (a_fragment) *a_fragment = href.substr(h + 1);
			href.erase(h);
		} else if (a_fragment) {
			a_fragment->clear();
		}
		// percent escapes ("Kapitel%201.xhtml")
		std::string dec;
		for (std::size_t i = 0; i < href.size(); ++i) {
			if (href[i] == '%' && i + 2 < href.size() && std::isxdigit(static_cast<unsigned char>(href[i + 1])) &&
				std::isxdigit(static_cast<unsigned char>(href[i + 2]))) {
				dec += char(std::stoi(href.substr(i + 1, 2), nullptr, 16));
				i += 2;
			} else {
				dec += href[i];
			}
		}
		std::replace(dec.begin(), dec.end(), '\\', '/');
		if (dec.empty()) return std::string(a_base);  // "#frag" alone: the same file
		std::vector<std::string> parts;
		if (dec[0] != '/') {
			const auto slash = a_base.rfind('/');
			if (slash != std::string_view::npos) parts = Split(a_base.substr(0, slash), '/');
		}
		for (const auto& p : Split(dec, '/')) {
			if (p.empty() || p == ".") continue;
			if (p == "..") {
				if (!parts.empty()) parts.pop_back();
				continue;
			}
			parts.push_back(p);
		}
		std::string out;
		for (const auto& p : parts) {
			if (!out.empty()) out += '/';
			out += p;
		}
		return out;
	}
}

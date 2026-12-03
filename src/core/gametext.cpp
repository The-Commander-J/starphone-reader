#include "core/gametext.h"

#include "core/markup.h"
#include "core/util.h"

#include <zlib.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>

namespace Reader
{
	namespace
	{
		template <class T>
		bool Get(std::istream& f, T& v)
		{
			return bool(f.read(reinterpret_cast<char*>(&v), sizeof(T)));
		}

		std::string NormName(std::string s)
		{
			for (auto& c : s) c = c == '\\' ? '/' : c;
			return Lower(s);
		}
	}

	bool ReadBa2File(const std::string& a_archive, const std::string& a_name, std::string& a_out, std::string& a_error)
	{
		const auto      path = PathFromUtf8(a_archive);
		std::error_code ec;
		const auto      fileSize = std::filesystem::file_size(path, ec);
		std::ifstream   f(path, std::ios::binary);
		if (ec || !f) return a_error = "cannot open " + a_archive, false;
		char     magic[4] = {}, type[4] = {};
		uint32_t version = 0, count = 0, compression = 0;
		uint64_t names = 0;
		f.read(magic, 4);
		Get(f, version);
		f.read(type, 4);
		Get(f, count);
		Get(f, names);
		if (!f || std::memcmp(magic, "BTDX", 4) != 0 || std::memcmp(type, "GNRL", 4) != 0) return a_error = a_archive + " is no general BA2 archive", false;
		if (version >= 2) f.ignore(8);
		if (version == 3) Get(f, compression);
		// every number comes from a file a mod may ship: checked against the file size before anything is allocated
		constexpr uint64_t kMaxEntry = 128ull << 20;
		if (uint64_t(count) * 36 > fileSize || names > fileSize) return a_error = a_archive + " is damaged", false;
		struct Entry
		{
			uint64_t offset = 0;
			uint32_t packed = 0, size = 0;
		};
		std::vector<Entry> entries(count);
		for (auto& e : entries) {
			char raw[36];
			if (!f.read(raw, 36)) return a_error = a_archive + " is damaged", false;
			std::memcpy(&e.offset, raw + 16, 8);
			std::memcpy(&e.packed, raw + 24, 4);
			std::memcpy(&e.size, raw + 28, 4);
		}
		f.seekg(std::streamoff(names));
		const auto want = NormName(a_name);
		for (uint32_t i = 0; i < count && f; ++i) {
			uint16_t len = 0;
			if (!Get(f, len)) break;
			std::string name(len, '\0');
			if (len && !f.read(name.data(), len)) break;
			if (NormName(name) != want) continue;
			const auto&    e = entries[i];
			const uint64_t stored = e.packed ? e.packed : e.size;
			if (stored > kMaxEntry || e.size > kMaxEntry || e.offset > fileSize || stored > fileSize - e.offset) return a_error = a_name + " is damaged", false;
			std::string raw(std::size_t(stored), '\0');
			f.clear();
			f.seekg(std::streamoff(e.offset));
			if (!f.read(raw.data(), std::streamsize(raw.size()))) return a_error = "cannot read " + a_name, false;
			if (!e.packed) {
				a_out = std::move(raw);
				return true;
			}
			if (compression == 3) return a_error = a_archive + " uses LZ4, which the reader cannot unpack", false;
			a_out.assign(e.size, '\0');
			uLongf outLen = e.size;
			if (uncompress(reinterpret_cast<Bytef*>(a_out.data()), &outLen, reinterpret_cast<const Bytef*>(raw.data()), uLong(raw.size())) != Z_OK ||
				outLen != e.size)
				return a_error = "cannot unpack " + a_name, false;
			return true;
		}
		return a_error = a_name + " is not in " + a_archive, false;
	}

	bool StringsTable::Load(std::string a_bytes, bool a_lengthPrefixed)
	{
		m_offsets.clear();
		m_lengthPrefixed = a_lengthPrefixed;
		if (a_bytes.size() < 8) return false;
		uint32_t count = 0;
		std::memcpy(&count, a_bytes.data(), 4);
		m_start = 8 + std::size_t(count) * 8;
		if (m_start > a_bytes.size()) return false;
		m_offsets.reserve(count);
		for (uint32_t i = 0; i < count; ++i) {
			uint32_t id = 0, off = 0;
			std::memcpy(&id, a_bytes.data() + 8 + std::size_t(i) * 8, 4);
			std::memcpy(&off, a_bytes.data() + 12 + std::size_t(i) * 8, 4);
			m_offsets.emplace(id, off);
		}
		m_data = std::move(a_bytes);
		return true;
	}

	bool StringsTable::Lookup(uint32_t a_id, std::string& a_out) const
	{
		const auto it = m_offsets.find(a_id);
		if (it == m_offsets.end()) return false;
		const std::size_t at = m_start + it->second;
		if (at >= m_data.size()) return false;
		if (m_lengthPrefixed) {
			if (at + 4 > m_data.size()) return false;
			uint32_t len = 0;
			std::memcpy(&len, m_data.data() + at, 4);
			if (len > m_data.size() - at - 4) return false;
			a_out.assign(m_data.data() + at + 4, len);
		} else {
			const auto end = m_data.find('\0', at);
			a_out.assign(m_data, at, end == std::string::npos ? std::string::npos : end - at);
		}
		while (!a_out.empty() && a_out.back() == '\0') a_out.pop_back();
		return true;
	}

	std::shared_ptr<const StringsTable> GameStrings(const std::string& a_dataDir, const std::string& a_plugin, const std::string& a_lang,
		std::string& a_error)
	{
		static std::mutex                                          lock;
		static std::map<std::string, std::shared_ptr<StringsTable>> cache;  // by "<data dir>|<file>"
		const auto        dot = a_plugin.rfind('.');
		const std::string stem = dot == std::string::npos || dot == 0 ? a_plugin : a_plugin.substr(0, dot);
		const std::string file = Lower(stem) + "_" + Lower(a_lang) + ".dlstrings";
		const std::string key = a_dataDir + "|" + file;
		std::lock_guard   lk(lock);
		if (const auto it = cache.find(key); it != cache.end()) return it->second;

		const auto  data = PathFromUtf8(a_dataDir);
		std::string bytes;
		if (auto loose = ReadFile(data / "Strings" / PathFromUtf8(file), 128u << 20)) {
			bytes = std::move(*loose);
		} else {
			std::string     err;
			bool            found = false;
			std::error_code ec;
			for (const auto& ba2 : { data / PathFromUtf8(stem + " - Localization.ba2"), data / "Starfield - Localization.ba2" }) {
				if (!std::filesystem::exists(ba2, ec)) continue;
				if (ReadBa2File(Utf8(ba2), "strings/" + file, bytes, err)) {
					found = true;
					break;
				}
			}
			if (!found) {
				a_error = err.empty() ? file + " not found" : err;
				return nullptr;
			}
		}
		auto table = std::make_shared<StringsTable>();
		if (!table->Load(std::move(bytes), true)) {
			a_error = file + " is damaged";
			return nullptr;
		}
		cache[key] = table;
		return table;
	}

	std::vector<std::string> CleanBookText(const std::string& a_text, const std::string& a_player)
	{
		std::vector<std::string> pages(1);
		for (std::size_t i = 0; i < a_text.size();) {
			const char ch = a_text[i];
			if (ch == '[' && Lower(a_text.substr(i, 11)) == "[pagebreak]") {
				pages.emplace_back();
				i += 11;
				continue;
			}
			if (ch == '<') {
				const auto end = a_text.find('>', i);
				if (end == std::string::npos) break;
				const auto tag = Lower(Trim(a_text.substr(i + 1, end - i - 1)));
				if (StartsWith(tag, "alias") || StartsWith(tag, "global") || StartsWith(tag, "token") || StartsWith(tag, "relationshipname")) {
					pages.back() += tag.find("player") != std::string::npos && !a_player.empty() ? a_player : "\xE2\x80\xA6";
				} else if (tag == "br" || tag == "br/" || tag == "br /" || tag == "/p" || tag == "p" || StartsWith(tag, "p ")) {
					if (!pages.back().empty() && pages.back().back() != '\n') pages.back() += '\n';
				}
				i = end + 1;
				continue;
			}
			if (ch != '\r') pages.back() += ch;
			++i;
		}
		std::vector<std::string> out;
		for (auto& p : pages) {
			auto t = CleanText(DecodeEntities(p));
			// at most one empty line in a row
			std::string o;
			int         nl = 0;
			for (const char c : t) {
				if (c == '\n') {
					if (++nl <= 2 && !o.empty()) o += c;
				} else {
					nl = 0;
					o += c;
				}
			}
			o = Trim(o);
			if (!o.empty()) out.push_back(std::move(o));
		}
		return out;
	}

	bool ReadGameBookPages(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_textId, const std::string& a_lang,
		const std::string& a_player, std::vector<std::string>& a_pages, std::string& a_error)
	{
		std::vector<std::string> langs = { a_lang.empty() ? std::string("en") : a_lang };
		if (langs[0] != "en") langs.push_back("en");
		std::string err;
		for (const auto& lang : langs) {
			const auto table = GameStrings(a_dataDir, a_plugin, lang, err);
			std::string raw;
			if (!table) continue;
			if (!table->Lookup(a_textId, raw)) {
				char hex[16];
				std::snprintf(hex, sizeof(hex), "%08X", a_textId);
				err = std::string("text ") + hex + " is not in the strings of " + a_plugin;
				continue;
			}
			a_pages = CleanBookText(raw, a_player);
			if (a_pages.empty()) a_pages.push_back("-");
			return true;
		}
		a_error = err;
		return false;
	}
}

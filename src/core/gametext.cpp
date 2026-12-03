#include "core/gametext.h"

#include "core/markup.h"
#include "core/util.h"

#include <zlib.h>

#include <cstdio>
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

	namespace
	{
		struct PluginBooks
		{
			bool                                         ok = false;
			std::string                                  error;
			uint32_t                                     masters = 0;
			bool                                         localized = false;
			std::unordered_map<uint32_t, BookDesc>       byId;  // the record's form id as in the file
		};

		// subrecords of one record's data -> its DESC
		bool FindDesc(const std::string& a_data, bool a_localized, BookDesc& a_out)
		{
			uint32_t big = 0;  // XXXX: the next subrecord's size
			for (std::size_t at = 0; at + 6 <= a_data.size();) {
				const char* type = a_data.data() + at;
				uint16_t    len16 = 0;
				std::memcpy(&len16, a_data.data() + at + 4, 2);
				std::size_t len = big ? big : len16;
				big = 0;
				at += 6;
				if (len > a_data.size() - at) return false;
				if (std::memcmp(type, "XXXX", 4) == 0 && len == 4) {
					std::memcpy(&big, a_data.data() + at, 4);
				} else if (std::memcmp(type, "DESC", 4) == 0) {
					if (a_localized && len == 4) {
						std::memcpy(&a_out.textId, a_data.data() + at, 4);
					} else {
						a_out.text.assign(a_data.data() + at, len);
						while (!a_out.text.empty() && a_out.text.back() == '\0') a_out.text.pop_back();
					}
					a_out.found = true;
					return true;
				}
				at += len;
			}
			return false;
		}

		void LoadPluginBooks(const std::filesystem::path& a_file, PluginBooks& a_out)
		{
			std::error_code ec;
			const uint64_t  fileSize = std::filesystem::file_size(a_file, ec);
			std::ifstream   f(a_file, std::ios::binary);
			if (ec || !f) return void(a_out.error = "cannot open " + Utf8(a_file));
			char hdr[24];
			// TES4: the file header (flags 0x80 = localized; MAST = one master each)
			if (!f.read(hdr, 24) || std::memcmp(hdr, "TES4", 4) != 0) return void(a_out.error = Utf8(a_file) + " is no plugin");
			uint32_t size = 0, flags = 0;
			std::memcpy(&size, hdr + 4, 4);
			std::memcpy(&flags, hdr + 8, 4);
			if (size > (64u << 20) || size > fileSize) return void(a_out.error = Utf8(a_file) + " is damaged");
			a_out.localized = (flags & 0x80) != 0;
			{
				std::string data(size, '\0');
				if (!f.read(data.data(), size)) return void(a_out.error = Utf8(a_file) + " is damaged");
				for (std::size_t at = 0; at + 6 <= data.size();) {
					uint16_t len = 0;
					std::memcpy(&len, data.data() + at + 4, 2);
					if (std::memcmp(data.data() + at, "MAST", 4) == 0) ++a_out.masters;
					at += 6 + std::size_t(len);
				}
			}
			// the top groups, one per record type: skip to BOOK
			uint64_t pos = 24 + uint64_t(size);
			while (pos + 24 <= fileSize) {
				f.clear();
				f.seekg(std::streamoff(pos));
				if (!f.read(hdr, 24) || std::memcmp(hdr, "GRUP", 4) != 0) break;
				uint32_t gsize = 0;
				std::memcpy(&gsize, hdr + 4, 4);
				if (gsize < 24 || gsize > fileSize - pos) break;
				if (std::memcmp(hdr + 8, "BOOK", 4) != 0) {
					pos += gsize;
					continue;
				}
				if (gsize > (512u << 20)) return void(a_out.error = "the BOOK group is too large");
				std::string group(gsize - 24, '\0');
				if (!f.read(group.data(), std::streamsize(group.size()))) break;
				for (std::size_t at = 0; at + 24 <= group.size();) {
					const char* rh = group.data() + at;
					uint32_t    rsize = 0, rflags = 0, id = 0;
					std::memcpy(&rsize, rh + 4, 4);
					std::memcpy(&rflags, rh + 8, 4);
					std::memcpy(&id, rh + 12, 4);
					if (std::memcmp(rh, "GRUP", 4) == 0) {  // no sub groups expected; step into one if there is
						at += 24;
						continue;
					}
					if (rsize > group.size() - at - 24) break;
					std::string data(rh + 24, rsize);
					at += 24 + std::size_t(rsize);
					if (std::memcmp(rh, "BOOK", 4) != 0) continue;
					if (rflags & 0x00040000) {  // zlib: the unpacked size, then the stream
						if (data.size() < 4) continue;
						uint32_t full = 0;
						std::memcpy(&full, data.data(), 4);
						if (full > (16u << 20)) continue;
						std::string out(full, '\0');
						uLongf      outLen = full;
						if (uncompress(reinterpret_cast<Bytef*>(out.data()), &outLen, reinterpret_cast<const Bytef*>(data.data() + 4), uLong(data.size() - 4)) !=
							Z_OK)
							continue;
						out.resize(outLen);
						data = std::move(out);
					}
					BookDesc d;
					if (FindDesc(data, a_out.localized, d)) a_out.byId[id] = std::move(d);
				}
				a_out.ok = true;
				return;
			}
			a_out.error = "no books in " + Utf8(a_file);
		}
	}

	BookDesc PluginBookDesc(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId, std::string& a_error)
	{
		static std::mutex                                           lock;
		static std::map<std::string, std::shared_ptr<PluginBooks>> cache;
		const auto                                                  key = a_dataDir + "|" + Lower(a_plugin);
		std::shared_ptr<PluginBooks>                                books;
		{
			std::lock_guard lk(lock);
			auto&           slot = cache[key];
			if (!slot) {
				slot = std::make_shared<PluginBooks>();
				LoadPluginBooks(PathFromUtf8(a_dataDir) / PathFromUtf8(a_plugin), *slot);
			}
			books = slot;
		}
		if (!books->ok) {
			a_error = books->error;
			return {};
		}
		// the form id at run time: load-order byte(s) + the id in the plugin. Own records carry the number of masters.
		const uint32_t top = a_formId >> 24;
		const uint32_t mask = top == 0xFE ? 0xFFF : top == 0xFD ? 0xFFFF : 0xFFFFFF;
		const uint32_t local = a_formId & mask;
		if (const auto it = books->byId.find((books->masters << 24) | local); it != books->byId.end()) return it->second;
		for (const auto& [id, d] : books->byId)
			if ((id & mask) == local) return d;
		char hex[16];
		std::snprintf(hex, sizeof(hex), "%08X", a_formId);
		a_error = std::string("book ") + hex + " is not in " + a_plugin;
		return {};
	}

	bool ReadGameBookPages(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId, uint32_t a_textId,
		const std::string& a_lang, const std::string& a_player, std::vector<std::string>& a_pages, std::string& a_error)
	{
		std::string    descErr;
		const BookDesc desc = PluginBookDesc(a_dataDir, a_plugin, a_formId, descErr);
		if (desc.found && desc.textId == 0) {  // a plugin that is not localized: the text itself
			a_pages = CleanBookText(desc.text, a_player);
			if (a_pages.empty()) a_pages.push_back("-");
			return true;
		}
		std::vector<uint32_t> ids;
		if (desc.found) ids.push_back(desc.textId);
		if (a_textId && (ids.empty() || ids[0] != a_textId)) ids.push_back(a_textId);
		if (ids.empty()) {
			a_error = descErr.empty() ? std::string("no text id") : descErr;
			return false;
		}
		std::vector<std::string> langs = { a_lang.empty() ? std::string("en") : a_lang };
		if (langs[0] != "en") langs.push_back("en");
		std::string err;
		for (const auto& lang : langs) {
			const auto table = GameStrings(a_dataDir, a_plugin, lang, err);
			if (!table) continue;
			for (const auto id : ids) {
				std::string raw;
				if (!table->Lookup(id, raw)) {
					char hex[16];
					std::snprintf(hex, sizeof(hex), "%08X", id);
					err = std::string("text ") + hex + " is not in the strings of " + a_plugin + " (" + lang + ")";
					continue;
				}
				a_pages = CleanBookText(raw, a_player);
				if (a_pages.empty()) a_pages.push_back("-");
				return true;
			}
		}
		a_error = err + (descErr.empty() ? "" : "; " + descErr);
		return false;
	}
}

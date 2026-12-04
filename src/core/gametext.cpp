#include "core/gametext.h"

#include "core/markup.h"
#include "core/util.h"

#include <zlib.h>

#include <algorithm>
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

	bool Lz4Block(const char* a_in, std::size_t a_inSize, std::string& a_out, std::size_t a_outSize)
	{
		// the LZ4 block format: tokens of literal length / match length, then literals, then a 2-byte offset back
		a_out.assign(a_outSize, '\0');
		std::size_t ip = 0, op = 0;
		auto        u8 = [&](std::size_t i) { return static_cast<unsigned char>(a_in[i]); };
		while (ip < a_inSize) {
			const unsigned token = u8(ip++);
			std::size_t    lit = token >> 4;
			if (lit == 15) {
				unsigned char b = 255;
				while (b == 255) {
					if (ip >= a_inSize) return false;
					b = u8(ip++);
					lit += b;
				}
			}
			if (lit > a_inSize - ip || lit > a_outSize - op) return false;
			std::memcpy(a_out.data() + op, a_in + ip, lit);
			ip += lit, op += lit;
			if (ip >= a_inSize) break;  // the last sequence has literals only
			if (ip + 2 > a_inSize) return false;
			const std::size_t offset = std::size_t(u8(ip)) | (std::size_t(u8(ip + 1)) << 8);
			ip += 2;
			if (offset == 0 || offset > op) return false;
			std::size_t len = (token & 15) + 4;
			if ((token & 15) == 15) {
				unsigned char b = 255;
				while (b == 255) {
					if (ip >= a_inSize) return false;
					b = u8(ip++);
					len += b;
				}
			}
			if (len > a_outSize - op) return false;
			for (std::size_t k = 0; k < len; ++k, ++op) a_out[op] = a_out[op - offset];  // may overlap
		}
		return op == a_outSize;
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
			if (compression == 3) {
				if (!Lz4Block(raw.data(), raw.size(), a_out, e.size)) return a_error = "cannot unpack " + a_name + " (LZ4)", false;
				return true;
			}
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
		std::string& a_error, const std::string& a_ext)
	{
		static std::mutex                                          lock;
		static std::map<std::string, std::shared_ptr<StringsTable>> cache;  // by "<data dir>|<file>"
		const auto        dot = a_plugin.rfind('.');
		const std::string stem = dot == std::string::npos || dot == 0 ? a_plugin : a_plugin.substr(0, dot);
		const std::string file = Lower(stem) + "_" + Lower(a_lang) + a_ext;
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
			// "<plugin> - Localization.ba2" first, then the plugin's other archives (DLC and Creations name them
			// differently), then the game's own
			std::vector<std::filesystem::path> archives{ data / PathFromUtf8(stem + " - Localization.ba2") };
			const std::string                  prefix = Lower(stem) + " - ";
			for (auto it = std::filesystem::directory_iterator(data, ec); !ec && it != std::filesystem::directory_iterator(); it.increment(ec)) {
				const auto name = Lower(Utf8(it->path().filename()));
				if (name.size() > 4 && name.compare(name.size() - 4, 4, ".ba2") == 0 && name.rfind(prefix, 0) == 0 && it->path() != archives[0]) archives.push_back(it->path());
			}
			ec.clear();
			archives.push_back(data / "Starfield - Localization.ba2");
			for (const auto& ba2 : archives) {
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
		if (!table->Load(std::move(bytes), a_ext != ".strings")) {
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

	// ---- plugin files (.esm / .esp) ----

	namespace
	{
		constexpr uint32_t    kCompressed = 0x00040000;
		constexpr std::size_t kMaxRecord = 64u << 20;

		uint32_t U32(const char* a_p)
		{
			uint32_t v = 0;
			std::memcpy(&v, a_p, 4);
			return v;
		}

		// the fields of a record: a_fn(type, data, size) until it returns false; XXXX gives the size of the next one
		template <class F>
		void ForFields(const std::string& a_data, F&& a_fn)
		{
			uint32_t big = 0;
			for (std::size_t at = 0; at + 6 <= a_data.size();) {
				const char* type = a_data.data() + at;
				uint16_t    len16 = 0;
				std::memcpy(&len16, a_data.data() + at + 4, 2);
				const std::size_t len = big ? big : len16;
				big = 0;
				at += 6;
				if (len > a_data.size() - at) return;
				if (std::memcmp(type, "XXXX", 4) == 0 && len == 4) {
					big = U32(a_data.data() + at);
				} else if (!a_fn(type, a_data.data() + at, len)) {
					return;
				}
				at += len;
			}
		}

		bool Is(const char* a_type, const char* a_name) { return std::memcmp(a_type, a_name, 4) == 0; }

		// a plugin file, read in pieces through a 1 MB window (Starfield.esm is far too large to read whole)
		class PluginFile
		{
		public:
			bool Open(const std::filesystem::path& a_path, std::string& a_error)
			{
				std::error_code ec;
				m_size = std::filesystem::file_size(a_path, ec);
				m_name = Utf8(a_path.filename());
				m_f.open(a_path, std::ios::binary);
				if (ec || !m_f) return a_error = "cannot open " + Utf8(a_path), false;
				char h[24];
				if (!Read(0, 24, h) || !Is(h, "TES4")) return a_error = m_name + " is no plugin", false;
				const uint32_t size = U32(h + 4), flags = U32(h + 8);
				if (size > kMaxRecord || 24ull + size > m_size) return a_error = m_name + " is damaged", false;
				localized = (flags & 0x80) != 0;
				std::string data(size, '\0');
				if (size && !Read(24, size, data.data())) return a_error = m_name + " is damaged", false;
				ForFields(data, [&](const char* a_type, const char* a_p, std::size_t a_n) {
					if (Is(a_type, "MAST")) masters.emplace_back(a_p, strnlen(a_p, a_n));
					return true;
				});
				m_first = 24 + uint64_t(size);
				return true;
			}

			uint64_t Size() const { return m_size; }
			uint64_t First() const { return m_first; }  // the first top group

			bool Read(uint64_t a_at, std::size_t a_n, char* a_out)
			{
				if (a_at > m_size || a_n > m_size - a_at) return false;
				if (a_n > kWindow) {
					m_f.clear();
					m_f.seekg(std::streamoff(a_at));
					return bool(m_f.read(a_out, std::streamsize(a_n)));
				}
				if (m_window.empty() || a_at < m_windowAt || a_at + a_n > m_windowAt + m_window.size()) {
					m_windowAt = a_at;
					m_window.resize(std::size_t(std::min<uint64_t>(kWindow, m_size - a_at)));
					m_f.clear();
					m_f.seekg(std::streamoff(a_at));
					if (!m_f.read(m_window.data(), std::streamsize(m_window.size()))) {
						m_window.clear();
						return false;
					}
				}
				std::memcpy(a_out, m_window.data() + (a_at - m_windowAt), a_n);
				return true;
			}

			// a record's fields, unpacked; a_at: its header
			bool RecordData(uint64_t a_at, std::string& a_out)
			{
				char h[24];
				if (!Read(a_at, 24, h)) return false;
				const uint32_t size = U32(h + 4), flags = U32(h + 8);
				if (size > kMaxRecord) return false;
				std::string raw(size, '\0');
				if (size && !Read(a_at + 24, size, raw.data())) return false;
				if (!(flags & kCompressed)) {
					a_out = std::move(raw);
					return true;
				}
				if (raw.size() < 4) return false;
				const uint32_t full = U32(raw.data());
				if (full > kMaxRecord) return false;
				a_out.assign(full, '\0');
				uLongf outLen = full;
				if (uncompress(reinterpret_cast<Bytef*>(a_out.data()), &outLen, reinterpret_cast<const Bytef*>(raw.data() + 4), uLong(raw.size() - 4)) != Z_OK)
					return false;
				a_out.resize(outLen);
				return true;
			}

			// the records and groups from a_at to a_end: a_onRecord(header, at) for each record, a_onGroup(header, at)
			// for each group, stepping into it when that returns true
			template <class R, class G>
			void Walk(uint64_t a_at, uint64_t a_end, R& a_onRecord, G& a_onGroup, int a_depth = 0)
			{
				char h[24];
				while (a_at + 24 <= a_end && Read(a_at, 24, h)) {
					const uint64_t size = U32(h + 4);
					if (Is(h, "GRUP")) {
						if (size < 24 || size > a_end - a_at) return;
						if (a_depth < 10 && a_onGroup(h, a_at)) Walk(a_at + 24, a_at + size, a_onRecord, a_onGroup, a_depth + 1);
						a_at += size;
					} else {
						if (size > a_end - a_at - 24) return;
						a_onRecord(h, a_at);
						a_at += 24 + size;
					}
				}
			}

			bool                     localized = false;
			std::vector<std::string> masters;

		private:
			static constexpr std::size_t kWindow = 1u << 20;
			std::ifstream                m_f;
			std::string                  m_name;
			uint64_t                     m_size = 0, m_first = 0;
			std::string                  m_window;
			uint64_t                     m_windowAt = 0;
		};

		// what the reader needs of one plugin: its books (from the BOOK group, read on first use) and, for audio logs,
		// where its scenes and the INFO groups of its topics are (read on first use of an audio log)
		struct PluginInfo
		{
			std::mutex                             lock;
			bool                                   tried = false, ok = false;
			std::string                            error;
			std::filesystem::path                  path;
			bool                                   localized = false;
			std::vector<std::string>               masters;
			std::unordered_map<uint32_t, BookDesc> books;  // by the form id in the file

			bool                                                         dialogueTried = false, dialogueOk = false;
			std::unordered_map<uint32_t, uint64_t>                       scenes;  // SCEN record -> its header
			std::unordered_map<uint32_t, std::pair<uint64_t, uint64_t>> topics;  // DIAL -> its INFO group (at, size)
		};

		BookDesc ParseBook(const std::string& a_data, bool a_localized)
		{
			BookDesc d;
			ForFields(a_data, [&](const char* a_type, const char* a_p, std::size_t a_n) {
				if (Is(a_type, "DESC")) {
					if (a_localized && a_n == 4) {
						d.textId = U32(a_p);
					} else {
						d.text.assign(a_p, a_n);
						while (!d.text.empty() && d.text.back() == '\0') d.text.pop_back();
					}
					d.found = true;
				} else if (Is(a_type, "DNAM") && a_n >= 1) {
					d.flags = static_cast<unsigned char>(a_p[0]);
					if (a_n >= 17) d.slateType = U32(a_p + 13);  // flags (1), teaches (4), text offset x / y (8), data slate type (4)
				} else if (Is(a_type, "GNAM") && a_n == 4) {
					d.scene = U32(a_p);
				} else if (Is(a_type, "ENAM") && a_n == 4 && a_localized) {
					d.headerLeft = U32(a_p);
				} else if (Is(a_type, "FNAM") && a_n == 4 && a_localized) {
					d.headerRight = U32(a_p);
				}
				return true;
			});
			d.found = true;  // a BOOK without DESC is still a book (an audio log may have none)
			return d;
		}

		std::shared_ptr<PluginInfo> Plugin(const std::string& a_dataDir, const std::string& a_plugin)
		{
			static std::mutex                                          lock;
			static std::map<std::string, std::shared_ptr<PluginInfo>> cache;
			std::shared_ptr<PluginInfo>                                info;
			{
				std::lock_guard lk(lock);
				auto&           slot = cache[a_dataDir + "|" + Lower(a_plugin)];
				if (!slot) {
					slot = std::make_shared<PluginInfo>();
					slot->path = PathFromUtf8(a_dataDir) / PathFromUtf8(a_plugin);
				}
				info = slot;
			}
			std::lock_guard lk(info->lock);
			if (info->tried) return info;
			info->tried = true;
			PluginFile f;
			if (!f.Open(info->path, info->error)) return info;
			info->localized = f.localized;
			info->masters = f.masters;
			bool sawBooks = false;
			auto onGroup = [&](const char* h, uint64_t) {
				const bool books = U32(h + 12) == 0 && Is(h + 8, "BOOK");
				sawBooks = sawBooks || books;
				return books;
			};
			std::string data;
			auto        onRecord = [&](const char* h, uint64_t at) {
                if (Is(h, "BOOK") && f.RecordData(at, data)) info->books[U32(h + 12)] = ParseBook(data, info->localized);
			};
			f.Walk(f.First(), f.Size(), onRecord, onGroup);
			if (!sawBooks) info->error = "no books in " + a_plugin;
			info->ok = true;
			return info;
		}

		uint32_t LoadMask(uint32_t a_runtimeId)
		{
			const uint32_t top = a_runtimeId >> 24;
			return top == 0xFE ? 0xFFF : top == 0xFD ? 0xFFFF : 0xFFFFFF;
		}

		const BookDesc* FindBook(const PluginInfo& a_info, uint32_t a_formId)
		{
			// the form id at run time: load-order byte(s) + the id in the plugin. Own records carry the number of masters.
			const uint32_t mask = LoadMask(a_formId), local = a_formId & mask;
			if (const auto it = a_info.books.find((uint32_t(a_info.masters.size()) << 24) | local); it != a_info.books.end()) return &it->second;
			for (const auto& [id, d] : a_info.books)
				if ((id & mask) == local) return &d;
			return nullptr;
		}

		// a form id in the file -> at run time, next to a form of the same plugin (a_near); 0 if unknown
		uint32_t RuntimeId(const PluginInfo& a_info, uint32_t a_fileId, uint32_t a_near)
		{
			const uint32_t master = a_fileId >> 24;
			if (master >= a_info.masters.size()) {
				const uint32_t mask = LoadMask(a_near);
				return (a_near & ~mask) | (a_fileId & mask);
			}
			return Lower(a_info.masters[master]) == "starfield.esm" ? a_fileId & 0xFFFFFF : 0;
		}

		bool LoadDialogue(PluginInfo& a_info)
		{
			if (a_info.dialogueTried) return a_info.dialogueOk;
			a_info.dialogueTried = true;
			PluginFile  f;
			std::string err;
			if (!f.Open(a_info.path, err)) return false;
			// scenes and topics sit in their own top groups or among a quest's children: step into the top groups
			// SCEN, DIAL and QUST and every group below them, except a topic's INFO group (type 7), which is noted
			auto onGroup = [&](const char* h, uint64_t at) {
				const int32_t type = int32_t(U32(h + 12));
				if (type == 0) return Is(h + 8, "SCEN") || Is(h + 8, "DIAL") || Is(h + 8, "QUST");
				if (type == 7) {
					a_info.topics[U32(h + 8)] = { at, U32(h + 4) };
					return false;
				}
				return true;
			};
			auto onRecord = [&](const char* h, uint64_t at) {
				if (Is(h, "SCEN")) a_info.scenes[U32(h + 12)] = at;
			};
			f.Walk(f.First(), f.Size(), onRecord, onGroup);
			a_info.dialogueOk = true;
			return true;
		}

		std::string FormHex(uint32_t a_id)
		{
			char hex[16];
			std::snprintf(hex, sizeof(hex), "%08X", a_id);
			return hex;
		}

		// a string of the plugin in a_lang, else in English
		bool LookupString(const std::string& a_dataDir, const std::string& a_plugin, const std::string& a_lang, const std::string& a_ext, uint32_t a_id,
			std::string& a_out)
		{
			std::string err;
			for (const auto& lang : { a_lang, std::string("en") }) {
				const auto table = GameStrings(a_dataDir, a_plugin, lang.empty() ? std::string("en") : lang, err, a_ext);
				if (table && table->Lookup(a_id, a_out)) return true;
			}
			return false;
		}

		std::string OneLine(const std::string& a_markup, const std::string& a_player)
		{
			std::string s;
			for (const auto& p : CleanBookText(a_markup, a_player)) s += (s.empty() ? "" : " ") + p;
			for (auto& c : s)
				if (c == '\n') c = ' ';
			return Trim(s);
		}
	}

	BookDesc PluginBookDesc(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId, std::string& a_error)
	{
		const auto info = Plugin(a_dataDir, a_plugin);
		std::lock_guard lk(info->lock);
		if (!info->ok) {
			a_error = info->error;
			return {};
		}
		if (const auto d = FindBook(*info, a_formId)) return *d;
		a_error = info->error.empty() ? "book " + FormHex(a_formId) + " is not in " + a_plugin : info->error;
		return {};
	}

	bool IsAudioLog(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId)
	{
		std::string err;
		const auto  d = PluginBookDesc(a_dataDir, a_plugin, a_formId, err);
		return d.found && d.slateType == kSlateAudio && d.scene != 0;
	}

	bool IsEmptyBook(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId)
	{
		std::string err;
		const auto  d = PluginBookDesc(a_dataDir, a_plugin, a_formId, err);
		if (!d.found || (d.slateType == kSlateAudio && d.scene != 0)) return false;
		// a skill magazine (teaches a perk) or a book without any text of its own
		return (d.flags & 0x10) != 0 || (d.textId == 0 && Trim(d.text).empty());
	}

	bool ReadAudioLog(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId, const std::string& a_lang,
		const std::string& a_player, AudioLog& a_out, std::string& a_error)
	{
		a_out = {};
		const auto info = Plugin(a_dataDir, a_plugin);
		std::lock_guard lk(info->lock);
		if (!info->ok) return a_error = info->error, false;
		const BookDesc* book = FindBook(*info, a_formId);
		if (!book) return a_error = "book " + FormHex(a_formId) + " is not in " + a_plugin, false;
		if (book->slateType != kSlateAudio || !book->scene) return a_error = "not an audio log", false;
		a_out.scene = RuntimeId(*info, book->scene, a_formId);
		std::string s;
		if (book->headerLeft && LookupString(a_dataDir, a_plugin, a_lang, ".strings", book->headerLeft, s)) a_out.headerLeft = OneLine(s, a_player);
		if (book->headerRight && LookupString(a_dataDir, a_plugin, a_lang, ".strings", book->headerRight, s)) a_out.headerRight = OneLine(s, a_player);

		// the scene's dialogue actions, in the order of their phases: ANAM (type) ... ANAM (end) each
		if (!LoadDialogue(*info)) {
			a_error = "the dialogue of " + a_plugin + " could not be read";
			return true;  // no transcript, but it can still play
		}
		const auto scene = info->scenes.find(book->scene);
		if (scene == info->scenes.end()) {
			a_error = "scene " + FormHex(book->scene) + " is not in " + a_plugin;
			return true;
		}
		PluginFile  f;
		std::string err, data;
		if (!f.Open(info->path, err) || !f.RecordData(scene->second, data)) {
			a_error = "the scene record could not be read: " + err;
			return true;
		}
		const std::size_t sceneBytes = data.size();
		struct Action
		{
			uint32_t phase = 0, order = 0, topic = 0;
		};
		std::vector<Action> actions;
		bool                inAction = false, phaseSet = false;
		std::map<int, int>  types;
		uint16_t            type = 0;
		Action              cur;
		ForFields(data, [&](const char* a_type, const char* a_p, std::size_t a_n) {
			if (Is(a_type, "ANAM")) {
				if (!inAction) {
					inAction = true;
					phaseSet = false;
					type = 0;
					if (a_n >= 2) std::memcpy(&type, a_p, 2);
					cur = { 0, uint32_t(actions.size()), 0 };
				} else {
					inAction = false;
					++types[type];
					if ((type == 0 || type == 5) && cur.topic) actions.push_back(cur);  // dialogue, radio
				}
			} else if (inAction && Is(a_type, "SNAM") && a_n == 4 && !phaseSet) {
				cur.phase = U32(a_p);
				phaseSet = true;
			} else if (inAction && (type == 0 || type == 5) && Is(a_type, "DATA") && a_n == 4 && !cur.topic) {
				cur.topic = U32(a_p);
			}
			return true;
		});
		std::stable_sort(actions.begin(), actions.end(), [](const Action& a, const Action& b) { return a.phase < b.phase; });

		// each topic's INFO records: their responses (NAM1, from the .ilstrings), in file order
		double at = 0.0;
		int    topicsFound = 0, infoCount = 0, responses = 0, missing = 0;
		for (const auto& a : actions) {
			const auto g = info->topics.find(a.topic);
			if (g == info->topics.end()) continue;
			++topicsFound;
			std::vector<uint64_t> infos;
			auto                  onGroup = [](const char*, uint64_t) { return false; };
			auto                  onRecord = [&](const char* h, uint64_t rat) {
                if (Is(h, "INFO")) infos.push_back(rat);
			};
			f.Walk(g->second.first + 24, g->second.first + g->second.second, onRecord, onGroup);
			infoCount += int(infos.size());
			for (const auto rat : infos) {
				if (!f.RecordData(rat, data)) continue;
				ForFields(data, [&](const char* a_type, const char* a_p, std::size_t a_n) {
					if (!Is(a_type, "NAM1")) return true;
					++responses;
					std::string text;
					if (info->localized && a_n == 4) {
						if (!LookupString(a_dataDir, a_plugin, a_lang, ".ilstrings", U32(a_p), text)) {
							++missing;
							return true;
						}
					} else {
						text.assign(a_p, strnlen(a_p, a_n));
					}
					text = OneLine(text, a_player);
					if (text.empty()) return true;
					AudioLine line;
					line.text = text;
					line.start = at;
					line.length = SpeechSeconds(text);
					at += line.length;
					a_out.lines.push_back(std::move(line));
					return true;
				});
			}
		}
		a_out.total = at;
		// what was found on the way, for the log
		std::string t;
		for (const auto& [k, n] : types) t += (t.empty() ? "" : ",") + std::to_string(k) + ":" + std::to_string(n);
		a_out.debug = "index " + std::to_string(info->scenes.size()) + " scenes / " + std::to_string(info->topics.size()) + " topics; scene " +
					  std::to_string(sceneBytes) + " bytes, action types {" + t + "}, " + std::to_string(actions.size()) + " spoken, " +
					  std::to_string(topicsFound) + " topics found, " + std::to_string(infoCount) + " INFO, " + std::to_string(responses) +
					  " responses, " + std::to_string(missing) + " without text";
		return true;
	}

	double SpeechSeconds(const std::string& a_text)
	{
		// about 2.6 words a second, and a short breath between lines
		int  words = 0;
		bool in = false;
		for (const char c : a_text) {
			const bool space = c == ' ' || c == '\n' || c == '\t';
			if (!space && !in) ++words;
			in = !space;
		}
		return std::max(1.5, double(words) / 2.6 + 0.6);
	}

	bool ReadGameBookPages(const std::string& a_dataDir, const std::string& a_plugin, uint32_t a_formId, uint32_t a_textId,
		const std::string& a_lang, const std::string& a_player, std::vector<std::string>& a_pages, std::string& a_error)
	{
		std::string    descErr;
		const BookDesc desc = PluginBookDesc(a_dataDir, a_plugin, a_formId, descErr);
		if (desc.found && desc.textId == 0 && !desc.text.empty()) {  // a plugin that is not localized: the text itself
			a_pages = CleanBookText(desc.text, a_player);
			if (a_pages.empty()) a_pages.push_back("-");
			return true;
		}
		std::vector<uint32_t> ids;
		if (desc.found && desc.textId) ids.push_back(desc.textId);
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
					err = "text " + FormHex(id) + " is not in the strings of " + a_plugin + " (" + lang + ")";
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

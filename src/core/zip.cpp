#include "core/zip.h"

#include "core/util.h"

#include <zlib.h>

namespace Reader
{
	namespace
	{
		uint16_t U16(const std::string& d, std::size_t at) { return uint16_t(uint8_t(d[at]) | uint8_t(d[at + 1]) << 8); }
		uint32_t U32(const std::string& d, std::size_t at) { return uint32_t(U16(d, at)) | uint32_t(U16(d, at + 2)) << 16; }
	}

	bool Zip::Open(std::string a_data)
	{
		m_data = std::move(a_data);
		m_entries.clear();
		const auto& d = m_data;
		if (d.size() < 22) return false;
		// end of central directory: the last "PK\5\6" within the final 64 KB + 22 bytes (the comment may follow it)
		std::size_t eocd = std::string::npos;
		const std::size_t stop = d.size() > 65557 ? d.size() - 65557 : 0;
		for (std::size_t i = d.size() - 22 + 1; i-- > stop;) {
			if (d[i] == 'P' && d[i + 1] == 'K' && d[i + 2] == 5 && d[i + 3] == 6) {
				eocd = i;
				break;
			}
		}
		if (eocd == std::string::npos) return false;
		const uint16_t count = U16(d, eocd + 10);
		std::size_t    at = U32(d, eocd + 16);
		for (uint16_t n = 0; n < count; ++n) {
			if (at + 46 > d.size() || U32(d, at) != 0x02014b50) return !m_entries.empty();
			Entry e;
			e.flags = U16(d, at + 8);
			e.method = U16(d, at + 10);
			e.compressed = U32(d, at + 20);
			e.size = U32(d, at + 24);
			const uint16_t nameLen = U16(d, at + 28), extraLen = U16(d, at + 30), commentLen = U16(d, at + 32);
			e.localOffset = U32(d, at + 42);
			if (at + 46 + nameLen > d.size()) return !m_entries.empty();
			e.name = d.substr(at + 46, nameLen);
			if (!e.name.empty() && e.name.back() != '/') m_entries.push_back(std::move(e));
			at += 46 + std::size_t(nameLen) + extraLen + commentLen;
		}
		return true;
	}

	std::vector<std::string> Zip::Names() const
	{
		std::vector<std::string> out;
		for (const auto& e : m_entries) out.push_back(e.name);
		return out;
	}

	const Zip::Entry* Zip::Find(std::string_view a_name) const
	{
		for (const auto& e : m_entries)
			if (e.name == a_name) return &e;
		for (const auto& e : m_entries)
			if (IEquals(e.name, a_name)) return &e;
		return nullptr;
	}

	bool Zip::Has(std::string_view a_name) const { return Find(a_name) != nullptr; }

	std::optional<std::string> Zip::Read(std::string_view a_name, std::size_t a_max) const
	{
		const Entry* e = Find(a_name);
		if (!e || (e->flags & 1) || e->size > a_max) return std::nullopt;  // bit 0: encrypted
		const auto& d = m_data;
		const std::size_t lh = e->localOffset;
		if (lh + 30 > d.size() || U32(d, lh) != 0x04034b50) return std::nullopt;
		const std::size_t start = lh + 30 + U16(d, lh + 26) + U16(d, lh + 28);
		if (start + e->compressed > d.size()) return std::nullopt;
		if (e->method == 0) return d.substr(start, e->size);
		if (e->method != 8) return std::nullopt;

		std::string out(e->size, '\0');
		z_stream    z{};
		if (inflateInit2(&z, -MAX_WBITS) != Z_OK) return std::nullopt;  // raw deflate
		z.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(d.data() + start));
		z.avail_in = e->compressed;
		z.next_out = reinterpret_cast<Bytef*>(out.data());
		z.avail_out = e->size;
		const int r = inflate(&z, Z_FINISH);
		const auto produced = z.total_out;
		inflateEnd(&z);
		if (r != Z_STREAM_END && !(r == Z_BUF_ERROR && produced == e->size)) return std::nullopt;
		out.resize(produced);
		return out;
	}
}

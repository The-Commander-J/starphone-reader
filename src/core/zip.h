// Read-only ZIP archive in memory (EPUB files are ZIP archives): stored and deflated entries, through zlib.
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Reader
{
	class Zip
	{
	public:
		// false if a_data is not a ZIP archive (no end of central directory record)
		bool Open(std::string a_data);

		// names as stored ("OEBPS/content.opf")
		std::vector<std::string> Names() const;

		bool Has(std::string_view a_name) const;

		// the entry's bytes, or nullopt (missing, encrypted, unknown method, damaged, or larger than a_maxBytes);
		// names compare case-sensitively first, then without case
		std::optional<std::string> Read(std::string_view a_name, std::size_t a_maxBytes = 64u << 20) const;

	private:
		struct Entry
		{
			std::string name;
			uint16_t    method = 0, flags = 0;
			uint32_t    compressed = 0, size = 0, localOffset = 0;
		};
		const Entry* Find(std::string_view a_name) const;

		std::string        m_data;
		std::vector<Entry> m_entries;
	};
}

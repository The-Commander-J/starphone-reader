// Small helpers shared by the reader core: UTF-8, JSON text, hashing, file paths.
// Everything in src/core is plain C++20 without Windows or game headers, so it builds and runs in the tests.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Reader
{
	// a JSON string literal with quotes; control characters become spaces, invalid UTF-8 becomes U+FFFD
	std::string Json(std::string_view a_utf8);

	// ASCII lower case (UTF-8 bytes above 0x7F stay as they are)
	std::string Lower(std::string_view a_text);

	std::string Trim(std::string_view a_text);

	// collapses runs of white space to one space and trims the ends
	std::string Collapse(std::string_view a_text);

	bool StartsWith(std::string_view a_text, std::string_view a_prefix);
	bool EndsWith(std::string_view a_text, std::string_view a_suffix);
	bool IEquals(std::string_view a, std::string_view b);

	// 64-bit FNV-1a as 16 hex digits: stable keys for saved values
	std::string HashHex(std::string_view a_text);

	// appends the UTF-8 form of a code point
	void AppendUtf8(std::string& a_out, uint32_t a_cp);

	// true if every byte sequence is valid UTF-8
	bool IsUtf8(std::string_view a_bytes);

	// bytes of a text file (BOM UTF-8 / UTF-16 LE / BE, else UTF-8 if valid, else Windows-1252) as UTF-8 without BOM
	std::string ToUtf8(std::string_view a_bytes);

	// drops soft hyphens, zero-width characters and BOMs; turns no-break and other special spaces into ' '
	std::string CleanText(std::string_view a_utf8);

	// the text cut to at most a_max code points, with "…" when cut
	std::string Shorten(std::string_view a_utf8, std::size_t a_max);

	// number of code points
	std::size_t CodePoints(std::string_view a_utf8);

	// paths: always UTF-8 in std::string, converted at the file system boundary
	std::filesystem::path PathFromUtf8(std::string_view a_utf8);
	std::string           Utf8(const std::filesystem::path& a_path);

	// whole file, or nullopt
	std::optional<std::string> ReadFile(const std::filesystem::path& a_path, std::size_t a_maxBytes = 256u << 20);
	bool                       WriteFile(const std::filesystem::path& a_path, std::string_view a_bytes);

	// "a/b/../c.html#x" relative to the folder of a_base ("OEBPS/text/ch1.html"), without the fragment; percent
	// escapes decoded. Used for links inside an EPUB.
	std::string ResolveHref(std::string_view a_base, std::string_view a_href, std::string* a_fragment = nullptr);

	// splits at a_sep, keeping empty parts
	std::vector<std::string> Split(std::string_view a_text, char a_sep);
}

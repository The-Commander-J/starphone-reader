// The text of the game's books: localized strings (.dlstrings) from loose files or the plugins' localization
// archives (.ba2), and the book markup turned into plain pages.
//
// StarPhone Pro Max 1.4.2 tests books against form type 0x17, but TESObjectBOOK is 0x23 (CommonLibSF FormTypes.h
// lists the values in hex), so the phone neither lists nor reads them. The reader finds books itself and reads
// their text here.
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Reader
{
	// one file out of a general (GNRL) BA2 archive, version 1..3, stored, zlib- or LZ4-packed;
	// a_name compares without case, with '/' or '\'
	bool ReadBa2File(const std::string& a_archiveUtf8, const std::string& a_name, std::string& a_out, std::string& a_error);

	// a .strings / .dlstrings / .ilstrings file
	class StringsTable
	{
	public:
		// a_lengthPrefixed: true for .dlstrings / .ilstrings (each string starts with its length), false for .strings
		bool Load(std::string a_bytes, bool a_lengthPrefixed);
		bool Lookup(uint32_t a_id, std::string& a_out) const;

	private:
		std::string                            m_data;
		std::unordered_map<uint32_t, uint32_t> m_offsets;
		std::size_t                            m_start = 0;
		bool                                   m_lengthPrefixed = true;
	};

	// the strings of a plugin ("Starfield.esm") in a language ("en"): Data\Strings\<plugin>_<lang>.dlstrings, else the
	// plugin's "<plugin> - Localization.ba2", else "Starfield - Localization.ba2". Cached (thread-safe).
	// a_ext: ".dlstrings" (descriptions, book texts), ".ilstrings" (dialogue) or ".strings" (names, short texts)
	std::shared_ptr<const StringsTable> GameStrings(const std::string& a_dataDirUtf8, const std::string& a_plugin, const std::string& a_lang,
		std::string& a_error, const std::string& a_ext = ".dlstrings");

	// book markup -> pages of plain text: tags dropped (<p> / <br> become line breaks), <Alias=Player> and friends
	// -> a_player or "…", entities decoded, "[pagebreak]" starts a page
	std::vector<std::string> CleanBookText(const std::string& a_markup, const std::string& a_player);

	// the DESC of a BOOK record, read from the plugin file itself (Data\<plugin>): the string id in a localized plugin,
	// else the text. a_formId is the id at run time; its load-order byte is ignored. The BOOK group is cached per plugin.
	inline constexpr uint32_t kSlateAudio = 3;  // DNAM "data slate type": 0 book, 1 text, 2 image, 3 audio

	struct BookDesc
	{
		bool        found = false;
		uint32_t    textId = 0;  // DESC: the string id in a localized plugin
		std::string text;        // DESC otherwise
		uint32_t    flags = 0;  // DNAM: 0x01 advances a skill, 0x04 teaches a spell, 0x10 gives a perk (skill magazines)
		uint32_t    slateType = 0;
		uint32_t    scene = 0;                         // GNAM: the scene an audio log plays (form id in the file)
		uint32_t    headerLeft = 0, headerRight = 0;  // ENAM / FNAM: the data slate's two header lines (.strings ids)
	};
	BookDesc PluginBookDesc(const std::string& a_dataDirUtf8, const std::string& a_plugin, uint32_t a_formId, std::string& a_error);

	// an audio log: a BOOK of data slate type "audio" whose scene (GNAM) speaks it
	struct AudioLine
	{
		std::string text;
		double      start = 0.0, length = 0.0;  // seconds, estimated from the words (the game does not tell)
	};
	struct AudioLog
	{
		std::string            headerLeft, headerRight;
		uint32_t               scene = 0;  // form id at run time (0: unknown)
		std::vector<AudioLine> lines;      // the scene's dialogue in order; may be empty
		double                 total = 0.0;
		std::string            debug;  // what the transcript search found (for the log)
	};
	bool IsAudioLog(const std::string& a_dataDirUtf8, const std::string& a_plugin, uint32_t a_formId);
	// nothing to read: a skill magazine, or a book without text of its own (false when the plugin cannot be read)
	bool IsEmptyBook(const std::string& a_dataDirUtf8, const std::string& a_plugin, uint32_t a_formId);
	// the LZ4 block format (BA2 version 3 archives with compression 3)
	bool Lz4Block(const char* a_in, std::size_t a_inSize, std::string& a_out, std::size_t a_outSize);
	// false if it is no audio log; true with an empty transcript if the dialogue could not be found (a_error says why)
	bool ReadAudioLog(const std::string& a_dataDirUtf8, const std::string& a_plugin, uint32_t a_formId, const std::string& a_lang,
		const std::string& a_player, AudioLog& a_out, std::string& a_error);
	double SpeechSeconds(const std::string& a_text);

	// all of it: the pages of a book's text, trying a_lang first and English second. The text id comes from the plugin
	// file (PluginBookDesc); a_textId (from the game's memory) is the second choice.
	bool ReadGameBookPages(const std::string& a_dataDirUtf8, const std::string& a_plugin, uint32_t a_formId, uint32_t a_textId,
		const std::string& a_lang, const std::string& a_player, std::vector<std::string>& a_pages, std::string& a_error);
}

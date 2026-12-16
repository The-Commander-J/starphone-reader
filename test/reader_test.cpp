// Tests for the reader core: book loading (EPUB 2 / 3, TXT), pages, and the app driven through a fake phone.
//
//   ReaderTest <folder with the sample books> <scratch folder>
//
// The samples come from tools/make_samples.py (test/data). Exit code 0 = all passed.

#include "core/app.h"
#include "core/gametext.h"
#include "core/markup.h"
#include "core/util.h"
#include "core/zip.h"

#include <nlohmann/json.hpp>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#if __has_include(<stb_image_write.h>)
#	include <stb_image_write.h>
#else
#	include <stb/stb_image_write.h>
#endif

#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <map>
#include <string>
#include <zlib.h>

using namespace Reader;

namespace
{
	int g_failed = 0, g_checks = 0;

#define CHECK(cond)                                                              \
	do {                                                                         \
		++g_checks;                                                              \
		if (!(cond)) {                                                           \
			++g_failed;                                                          \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond);        \
		}                                                                        \
	} while (0)

	std::filesystem::path g_data, g_scratch;

	std::string P(const char* a_name) { return Utf8(g_data / a_name); }

	bool HasPara(const Book& b, const std::string& a_text, int* a_at = nullptr)
	{
		for (int i = 0; i < int(b.paras.size()); ++i)
			if (b.paras[std::size_t(i)].text.find(a_text) != std::string::npos) {
				if (a_at) *a_at = i;
				return true;
			}
		return false;
	}

	// ---- a phone without the game ----

	struct FakeHost : Host
	{
		std::string                        page;  // the last SetPage
		nlohmann::json                     json;
		int                                pages = 0;
		std::map<std::string, Image>       images;
		std::map<std::string, std::string> store;
		std::string                        widget;
		std::vector<std::pair<std::string, std::string>> fetches;  // (key, tag)
		std::vector<std::string>           dialogs;
		std::deque<Job>                    jobs;
		bool                               german = true;
		int64_t                            now = 1000;
		bool                               badJson = false;

		void SetPage(const std::string& a_json) override
		{
			page = a_json;
			++pages;
			json = nlohmann::json::parse(a_json, nullptr, false);
			if (json.is_discarded() || !json.is_object() || !json.contains("blocks")) {
				badJson = true;
				std::printf("bad page JSON:\n%s\n", a_json.c_str());
			}
		}
		void SetImage(const std::string& a_name, const Image* a_image) override
		{
			if (a_image) images[a_name] = *a_image;
			else images.erase(a_name);
		}
		bool StoreGet(const std::string& k, std::string& v) override
		{
			const auto it = store.find(k);
			if (it == store.end()) return false;
			v = it->second;
			return true;
		}
		void StoreSet(const std::string& k, const std::string* v) override
		{
			if (v) store[k] = *v;
			else store.erase(k);
		}
		void    SetWidget(const std::string& t) override { widget = t; }
		void    Fetch(const std::string& k, const std::string& t) override { fetches.emplace_back(k, t); }
		void    Dialog(const std::string& tag, const std::string&, const std::string&, const std::string&, const std::string&) override { dialogs.push_back(tag); }
		void    Sound(const std::string&) override {}
		bool    PreferGerman() override { return german; }
		int64_t Now() override { return ++now; }
		void    Post(Job j) override { jobs.push_back(std::move(j)); }
		void    Log(const std::string& t) override { std::printf("  log: %s\n", t.c_str()); }
		int     canvasW = 756, canvasH = 1230;
		std::map<std::string, GameBookSource> books;  // form id -> text (the game's own check, simulated)
		std::string                           dataDir = "Data";
		bool        GameBook(const std::string& id, GameBookSource& src) override
		{
			const auto it = books.find(id);
			if (it == books.end()) return false;
			src = it->second;
			return true;
		}
		std::string GameDataDir() override { return dataDir; }
		std::string PlayerName() override { return "Kris"; }
		void    CanvasSize(int& w, int& h) override { w = canvasW, h = canvasH; }
		std::vector<std::pair<uint32_t, bool>> scenes;  // PlayScene calls
		bool                                   sceneOk = true;
		int64_t                                nowMs = 5000;
		std::map<std::string, int>             timers;
		bool    PlayScene(uint32_t id, bool start) override
		{
			scenes.emplace_back(id, start);
			return sceneOk;
		}
		void    SetTimer(const std::string& tag, int ms) override { timers[tag] = ms; }
		std::vector<std::string> topics;
		void    Subscribe(const std::string& t) override { topics.push_back(t); }
		int     phoneOut = 0;
		int     PhoneOut() override { return phoneOut; }
		std::vector<std::tuple<std::string, std::string, std::string>> actions;
		void    Action(const std::string& a, const std::string& args, const std::string& tag) override { actions.emplace_back(a, args, tag); }
		int     sceneState = -1;
		int     SceneState(uint32_t) override { return sceneState; }
		int64_t NowMs() override { return nowMs; }

		void Drain()
		{
			while (!jobs.empty()) {
				auto j = std::move(jobs.front());
				jobs.pop_front();
				if (auto then = j()) then();
			}
		}

		// the "to" of the first link whose text contains a_text
		std::string LinkTo(const std::string& a_text) const
		{
			for (const auto& b : json["blocks"])
				if (b.contains("link") && b["link"].is_string() && b["link"].get<std::string>().find(a_text) != std::string::npos) return b["to"];
			return {};
		}
		bool Has(const std::string& a_kind, const std::string& a_text) const
		{
			for (const auto& b : json["blocks"])
				if (b.contains(a_kind) && b[a_kind].is_string() && b[a_kind].get<std::string>().find(a_text) != std::string::npos) return true;
			return false;
		}
		std::string Id() const { return json.value("id", ""); }
	};

	// a picture for looking at (scratch folder)
	void SavePng(const Image& a_img, const char* a_name)
	{
		if (a_img.Empty()) return;
		const auto path = Utf8(g_scratch / a_name);
		stbi_write_png(path.c_str(), a_img.w, a_img.h, 4, a_img.rgba.data(), a_img.w * 4);
	}

	Event Link(const std::string& to) { return { kLink, to, 0, 0, "" }; }

	// the target of the first row of a list category whose title holds a_part ("" none)
	std::string RowTo(const App& a_app, int a_cat, const std::string& a_part)
	{
		for (const auto& r : a_app.ListRows(a_cat))
			if (r.title.find(a_part) != std::string::npos) return r.target;
		return "";
	}
	Event Key(int k) { return { kKey, "", k, 0, "" }; }

	// ---- the game's files, built for the tests ----

	void Put32(std::string& o, uint32_t v) { o.append(reinterpret_cast<const char*>(&v), 4); }

	// a .dlstrings file: count, data size, (id, offset) pairs, then length-prefixed strings
	std::string DlStrings(const std::vector<std::pair<uint32_t, std::string>>& a_strings)
	{
		std::string dir, data;
		for (const auto& [id, text] : a_strings) {
			Put32(dir, id);
			Put32(dir, uint32_t(data.size()));
			Put32(data, uint32_t(text.size() + 1));
			data += text;
			data += '\0';
		}
		std::string o;
		Put32(o, uint32_t(a_strings.size()));
		Put32(o, uint32_t(data.size()));
		return o + dir + data;
	}

	// a GNRL BA2 (version 1) with zlib-packed files
	// an LZ4 block of literals only (valid LZ4, no matches)
	std::string Lz4Literals(const std::string& a_data)
	{
		std::string o;
		std::size_t n = a_data.size();
		if (n < 15) {
			o += char(n << 4);
		} else {
			o += char(0xF0);
			n -= 15;
			while (n >= 255) o += char(255), n -= 255;
			o += char(n);
		}
		return o + a_data;
	}

	std::string Ba2(const std::vector<std::pair<std::string, std::string>>& a_files, bool a_lz4 = false)
	{
		std::vector<std::string> packed;
		for (const auto& [name, bytes] : a_files) {
			if (a_lz4) {
				packed.push_back(Lz4Literals(bytes));
				continue;
			}
			uLongf      n = compressBound(uLong(bytes.size()));
			std::string z(n, '\0');
			compress(reinterpret_cast<Bytef*>(z.data()), &n, reinterpret_cast<const Bytef*>(bytes.data()), uLong(bytes.size()));
			z.resize(n);
			packed.push_back(z);
		}
		const uint64_t headerSize = a_lz4 ? 36 : 24, recordsSize = 36 * a_files.size();
		uint64_t       at = headerSize + recordsSize;
		std::string    records, blobs;
		for (std::size_t i = 0; i < a_files.size(); ++i) {
			std::string r(36, '\0');
			std::memcpy(r.data() + 4, "dlst", 4);
			std::memcpy(r.data() + 16, &at, 8);
			const uint32_t p = uint32_t(packed[i].size()), u = uint32_t(a_files[i].second.size());
			std::memcpy(r.data() + 24, &p, 4);
			std::memcpy(r.data() + 28, &u, 4);
			records += r;
			blobs += packed[i];
			at += p;
		}
		std::string names;
		for (const auto& [name, bytes] : a_files) {
			const uint16_t len = uint16_t(name.size());
			names.append(reinterpret_cast<const char*>(&len), 2);
			names += name;
		}
		std::string o = "BTDX";
		Put32(o, a_lz4 ? 3 : 1);
		o += "GNRL";
		Put32(o, uint32_t(a_files.size()));
		const uint64_t nameOffset = at;
		o.append(reinterpret_cast<const char*>(&nameOffset), 8);
		if (a_lz4) {
			o += std::string(8, '\0');
			Put32(o, 3);  // compression: LZ4
		}
		return o + records + blobs + names;
	}

	// a plugin file: TES4 (+ masters), a WEAP group to skip, the BOOK group (records plain or zlib-packed)
	std::string Sub(const char* a_type, const std::string& a_data)
	{
		std::string o(a_type, 4);
		const uint16_t n = uint16_t(a_data.size());
		o.append(reinterpret_cast<const char*>(&n), 2);
		return o + a_data;
	}
	std::string Rec(const char* a_type, uint32_t a_id, std::string a_data, bool a_zip)
	{
		uint32_t flags = 0;
		if (a_zip) {
			uLongf      n = compressBound(uLong(a_data.size()));
			std::string z(n, '\0');
			compress(reinterpret_cast<Bytef*>(z.data()), &n, reinterpret_cast<const Bytef*>(a_data.data()), uLong(a_data.size()));
			z.resize(n);
			std::string d;
			Put32(d, uint32_t(a_data.size()));
			a_data = d + z;
			flags = 0x00040000;
		}
		std::string o(a_type, 4);
		Put32(o, uint32_t(a_data.size()));
		Put32(o, flags);
		Put32(o, a_id);
		Put32(o, 0);
		Put32(o, 0);
		return o + a_data;
	}
	std::string Grup(const char* a_label, const std::string& a_body)
	{
		std::string o = "GRUP";
		Put32(o, uint32_t(a_body.size() + 24));
		o.append(a_label, 4);
		Put32(o, 0);
		Put32(o, 0);
		Put32(o, 0);
		return o + a_body;
	}
	std::string Id4(uint32_t a_v)
	{
		std::string o;
		Put32(o, a_v);
		return o;
	}
	std::string GrupT(uint32_t a_label, int32_t a_type, const std::string& a_body)
	{
		std::string o = "GRUP";
		Put32(o, uint32_t(a_body.size() + 24));
		Put32(o, a_label);
		Put32(o, uint32_t(a_type));
		Put32(o, 0);
		Put32(o, 0);
		return o + a_body;
	}
	// a .strings file: zero-terminated strings
	std::string Strings(const std::vector<std::pair<uint32_t, std::string>>& a_strings)
	{
		std::string dir, data;
		for (const auto& [id, text] : a_strings) {
			Put32(dir, id);
			Put32(dir, uint32_t(data.size()));
			data += text + std::string(1, '\0');
		}
		std::string o;
		Put32(o, uint32_t(a_strings.size()));
		Put32(o, uint32_t(data.size()));
		return o + dir + data;
	}
	std::string Plugin(bool a_localized, int a_masters, const std::string& a_books, const std::string& a_more = "")
	{
		std::string tes4 = Sub("HEDR", std::string(12, '\0'));
		for (int i = 0; i < a_masters; ++i) tes4 += Sub("MAST", "Starfield.esm" + std::string(1, '\0')) + Sub("DATA", std::string(8, '\0'));
		std::string o = Rec("TES4", 0, tes4, false);
		o[8] = a_localized ? char(0x81) : char(0x01);
		return o + Grup("WEAP", Rec("WEAP", 0x10, Sub("EDID", "gun"), false)) + Grup("BOOK", a_books) + a_more;
	}

	void WritePlain(const std::filesystem::path& data)
	{
		WriteFile(data / "Plain.esp", Plugin(false, 1, Rec("BOOK", 0x01000805, Sub("DESC", std::string("Plain <b>text</b>") + '\0'), false)));
	}

	// the game files of the tests (written again after the app test clears the scratch folder)
	std::filesystem::path WriteGameFiles()
	{
		const auto data = g_scratch / "Data";
		std::filesystem::create_directories(data / "Strings");
		WriteFile(data / "Strings" / "starfield_en.dlstrings",
			DlStrings({ { 0x1234, "<p>Dear <Alias=Player>,</p><p>it &amp; works.</p>[pagebreak]Second page<br>line two" }, { 7, "x" } }));
		WriteFile(data / "MyMod - Localization.ba2", Ba2({ { "Strings\\mymod_en.dlstrings", DlStrings({ { 42, "From the archive." } }) },
															  { "strings/other_en.dlstrings", "zz" } }));
		// Starfield.esm: the text id comes from the BOOK record (DESC), not from the id the game's memory gave
		// an audio log: DNAM slate type 3, GNAM its scene; the scene sits among a quest's children, its two
		// dialogue actions in reverse phase order; each topic's INFO group holds the spoken lines (NAM1, .ilstrings)
		std::string dnam(17, '\0');
		dnam[13] = 3;
		const std::string audioBook = Rec("BOOK", 0x3A0001, Sub("EDID", "Log") + Sub("DESC", Id4(0)) + Sub("DNAM", dnam) + Sub("ENAM", Id4(0x500)) +
															  Sub("FNAM", Id4(0x501)) + Sub("GNAM", Id4(0x3A0100)), false);
		auto action = [](uint16_t type, uint32_t phase, uint32_t topic) {
			std::string t(2, '\0');
			std::memcpy(t.data(), &type, 2);
			return Sub("ANAM", t) + Sub("NAM0", std::string("a") + '\0') + Sub("ALID", Id4(1)) + Sub("INAM", Id4(1)) + Sub("SNAM", Id4(phase)) +
				   Sub("ENAM", Id4(phase)) + Sub("DATA", Id4(topic)) + Sub("SNAM", Id4(0x40000000)) + Sub("ANAM", "");
		};
		const std::string scene = Rec("SCEN", 0x3A0100,
			Sub("EDID", "LogScene") + Sub("HNAM", "") + Sub("NAM0", std::string("p") + '\0') + Sub("HNAM", "") + action(5, 1, 0x3A0302) +
				action(3, 0, 0x3A0399) + action(0, 0, 0x3A0301),
			true);
		const std::string quest = Grup("QUST", Rec("QUST", 0x3A0200, Sub("EDID", "Q"), false) +
												  GrupT(0x3A0200, 10,
													  scene + Rec("DIAL", 0x3A0301, Sub("EDID", "T1"), false) +
														  GrupT(0x3A0301, 7, Rec("INFO", 0x3A0401, Sub("NAM1", Id4(0x900)) + Sub("NAM1", Id4(0x901)), true)) +
														  Rec("DIAL", 0x3A0302, Sub("EDID", "T2"), false) +
														  GrupT(0x3A0302, 7, Rec("INFO", 0x3A0402, Sub("NAM1", Id4(0x902)), false))));
		WriteFile(data / "Strings" / "starfield_en.ilstrings",
			DlStrings({ { 0x900, "Day one. <Alias=Player> is listening." }, { 0x901, "The signal is getting stronger every night, and nobody believes me." }, { 0x902, "Final words." } }));
		WriteFile(data / "Strings" / "starfield_en.strings", Strings({ { 0x500, "Dr. Vale" }, { 0x501, "Day 12" } }));
		// a DLC whose strings sit in an archive not called "... - Localization.ba2", packed with LZ4 (BA2 version 3)
		WriteFile(data / "SFBGS050 - Main.ba2", Ba2({ { "Strings\\sfbgs050_en.dlstrings", DlStrings({ { 77, std::string(40, 'x') + " Armada orders." } }) } }, true));
		WriteFile(data / "Starfield.esm", Plugin(true, 0,
			Rec("BOOK", 0x2956C3, Sub("EDID", "Frank") + Sub("FULL", Id4(9)) + Sub("DESC", Id4(0x1234)), true) +
			Rec("BOOK", 0x77, Sub("DESC", Id4(7)), false) + audioBook +
			Rec("BOOK", 0x88, Sub("DESC", Id4(7)) + Sub("DNAM", std::string(1, char(0x10)) + std::string(16, '\0')), false) +  // a skill magazine
			Rec("BOOK", 0x89, Sub("EDID", "Blank"), false), quest));
		WritePlain(data);
		return data;
	}

	void TestGameText()
	{
		const auto data = WriteGameFiles();
		std::vector<std::string> pages;
		std::string              err;
		CHECK(!IsAudioLog(Utf8(data), "Starfield.esm", 0x2956C3) && IsAudioLog(Utf8(data), "Starfield.esm", 0x3A0001));
		AudioLog log;
		CHECK(ReadAudioLog(Utf8(data), "Starfield.esm", 0x3A0001, "de", "Kris", log, err));
		CHECK(log.scene == 0x3A0100 && log.headerLeft == "Dr. Vale" && log.headerRight == "Day 12");
		CHECK(log.lines.size() == 3);
		if (log.lines.size() == 3) {
			CHECK(log.lines[0].text == "Day one. Kris is listening." && log.lines[2].text == "Final words.");
			CHECK(log.lines[1].start == log.lines[0].length && log.total > 6.0);
		}
		CHECK(!ReadAudioLog(Utf8(data), "Starfield.esm", 0x2956C3, "en", "", log, err));
		CHECK(IsEmptyBook(Utf8(data), "Starfield.esm", 0x88) && IsEmptyBook(Utf8(data), "Starfield.esm", 0x89));
		CHECK(!IsEmptyBook(Utf8(data), "Starfield.esm", 0x77) && !IsEmptyBook(Utf8(data), "Starfield.esm", 0x3A0001) && !IsEmptyBook(Utf8(data), "Nothing.esm", 1));
		CHECK(ReadGameBookPages(Utf8(data), "SFBGS050.esm", 0x03000001, 77, "en", "", pages, err) && pages.size() == 1 && pages[0].find("Armada orders.") != std::string::npos);
		std::string lz;
		CHECK(Lz4Block("\x35" "abc" "\x03\x00" "\x00", 7, lz, 12) && lz == "abcabcabcabc");
		CHECK(!Lz4Block("\x35" "abc" "\x09\x00", 6, lz, 12));  // an offset before the start
		CHECK(ReadGameBookPages(Utf8(data), "Starfield.esm", 0x002956C3, 0xDEAD, "de", "Kris", pages, err));  // no German file: English
		CHECK(pages.size() == 2 && pages[0] == "Dear Kris,\nit & works." && pages[1] == "Second page\nline two");
		CHECK(PluginBookDesc(Utf8(data), "Starfield.esm", 0x77, err).textId == 7);
		CHECK(!PluginBookDesc(Utf8(data), "Starfield.esm", 0x78, err).found);
		// no plugin file: the id from memory
		CHECK(ReadGameBookPages(Utf8(data), "MyMod.esm", 0x05000001, 42, "en", "", pages, err) && pages.size() == 1 && pages[0] == "From the archive.");
		CHECK(!ReadGameBookPages(Utf8(data), "MyMod.esm", 0x05000001, 43, "en", "", pages, err) && err.find("0000002B") != std::string::npos);
		CHECK(!ReadGameBookPages(Utf8(data), "Nothing.esm", 0x06000001, 1, "en", "", pages, err));
		// a plugin with one master and no strings files; a light plugin's id at run time (FE xxx yyy)
		CHECK(ReadGameBookPages(Utf8(data), "Plain.esp", 0xFE012805, 0, "en", "", pages, err) && pages.size() == 1 && pages[0] == "Plain text");
		std::string out;
		CHECK(!ReadBa2File(Utf8(data / "Strings" / "starfield_en.dlstrings"), "x", out, err));  // not an archive
	}

	// ---- tests ----

	void TestUtil()
	{
		CHECK(Json("a\"b\\c\n") == "\"a\\\"b\\\\c \"");
		CHECK(ToUtf8(std::string("\xC4pfel")) == "\xC3\x84pfel");                // Windows-1252
		CHECK(ToUtf8(std::string("\xEF\xBB\xBFok")) == "ok");                       // BOM
		CHECK(ToUtf8(std::string("\xFF\xFEo\0k\0", 6)) == "ok");                   // UTF-16 LE
		CHECK(CleanText("gr\xC3\xBCn\xC2\xADlich\xC2\xA0x") == "gr\xC3\xBCnlich x");  // soft hyphen, no-break space
		CHECK(ResolveHref("OEBPS/text/a.xhtml", "../images/b%20c.jpg") == "OEBPS/images/b c.jpg");
		std::string frag;
		CHECK(ResolveHref("OEBPS/nav.xhtml", "text/k.xhtml#mitte", &frag) == "OEBPS/text/k.xhtml" && frag == "mitte");
		CHECK(Shorten("abcdef", 4) == "abc\xE2\x80\xA6");
		CHECK(DecodeEntities("&bdquo;x&ldquo; &amp; &#228;&#xE4; &unknown;") == "\xE2\x80\x9Ex\xE2\x80\x9C & \xC3\xA4\xC3\xA4 &unknown;");
	}

	void TestHtml()
	{
		const auto h = HtmlToText(
			"<html><head><title>T</title><style>p{}</style></head><body><h1 id='a'>Head</h1><p>One <b>bold</b>\n word.</p>"
			"<p>* * *</p><p>Line<br/>Two</p><ul><li>x</li></ul><script>no</script><p id='z'>End</p></body></html>");
		CHECK(h.title == "T");
		CHECK(h.paras.size() == 7);
		if (h.paras.size() == 7) {
			CHECK(h.paras[0].text == "Head" && h.paras[0].kind == Para::kHeading);
			CHECK(h.paras[1].text == "One bold word.");
			CHECK(h.paras[2].kind == Para::kBreak);
			CHECK(h.paras[3].text == "Line" && h.paras[4].text == "Two");
			CHECK(h.paras[5].text == "\xE2\x80\xA2 x");
			CHECK(h.paras[6].text == "End");
		}
		CHECK(h.anchors.at("a") == 0 && h.anchors.at("z") == 6);
	}

	void TestEpub3()
	{
		std::string err;
		auto        b = LoadBookFile(P("Kurzgeschichte.epub"), err);
		CHECK(b != nullptr);
		if (!b) {
			std::printf("  %s\n", err.c_str());
			return;
		}
		CHECK(b->meta.title == "Ankunft & Abschied");
		CHECK(b->meta.author == "J\xC3\xB6rg M\xC3\xBCller");
		CHECK(b->meta.language == "de");
		CHECK(!b->meta.coverBytes.empty());
		CHECK(HasPara(*b, "\xE2\x80\x9EWillkommen in New Atlantis\xE2\x80\x9C, sagte Vasco & lachte."));
		CHECK(HasPara(*b, "gr\xC3\xBCnlich"));
		CHECK(!HasPara(*b, "alert"));
		CHECK(b->toc.size() == 3);
		int mitte = -1, lodge = -1;
		CHECK(HasPara(*b, "Hier beginnt die Mitte", &mitte));
		CHECK(HasPara(*b, "Zweites Kapitel", &lodge));
		if (b->toc.size() == 3) {
			CHECK(b->toc[0].title == "Ankunft auf Jemison" && b->toc[0].depth == 0);
			CHECK(b->toc[1].para == lodge);
			CHECK(b->toc[2].para == mitte && b->toc[2].depth == 1);
		}
		BookMeta m;
		CHECK(ReadBookMeta(P("Kurzgeschichte.epub"), m) && m.title == b->meta.title && !m.coverBytes.empty());
		Image img;
		CHECK(DecodeFit(m.coverBytes, 96, 144, img) && img.w == 96 && img.h == 144);
	}

	void TestEpub2()
	{
		std::string err;
		auto        b = LoadBookFile(P("Logbuch.epub"), err);
		CHECK(b != nullptr);
		if (!b) return;
		CHECK(b->meta.title == "Logbuch der Frontier" && b->meta.author == "Sarah Morgan");
		CHECK(!b->meta.coverBytes.empty());  // <meta name="cover">
		CHECK(b->toc.size() == 4);           // the missing anchor falls back to its file
		CHECK(b->chapterStarts.size() == 3);
		for (const auto& p : b->paras) CHECK(p.text.size() <= kMaxParaBytes);
		// the long paragraph was split
		int n = 0;
		for (const auto& p : b->paras) n += p.text.find("Eintrag") != std::string::npos;
		CHECK(n >= 3);
		const auto pages = Paginate(*b, 1);
		CHECK(pages.size() > 3);
		for (std::size_t i = 1; i < pages.size(); ++i) CHECK(pages[i] > pages[i - 1]);
		for (const int c : b->chapterStarts) CHECK(std::binary_search(pages.begin(), pages.end(), c));
		CHECK(Paginate(*b, 3).size() > Paginate(*b, 0).size());
	}

	void TestTxt()
	{
		std::string err;
		auto        b = LoadBookFile(P("Kapitel-Test.txt"), err);
		CHECK(b != nullptr);
		if (!b) return;
		CHECK(b->meta.title == "Kapitel-Test");
		CHECK(b->meta.coverBytes.empty());
		CHECK(b->toc.size() == 3 && b->toc[0].title == "Kapitel 1");
		CHECK(HasPara(*b, "\xC3\x84pfel, \xC3\x96" "fen, \xC3\x9C" "bel, Stra\xC3\x9F" "e."));
		CHECK(HasPara(*b, "hart umbrochen, so wie"));  // hard wraps joined

		auto g = LoadBookFile(P("Gutenberg-Probe.txt"), err);
		CHECK(g != nullptr);
		if (!g) return;
		CHECK(g->meta.title == "A Probe Into Space" && g->meta.author == "Ada Example");
		CHECK(!g->meta.coverBytes.empty());  // the .png next to it
		CHECK(!HasPara(*g, "License text"));
		CHECK(!HasPara(*g, "Title:"));
		CHECK(g->toc.size() == 2 && g->toc[1].title == "CHAPTER II");
		CHECK(HasPara(*g, "They wrap across lines"));
	}

	void TestBadFiles()
	{
		std::string err;
		CHECK(LoadEpub("not a zip", err) == nullptr && !err.empty());
		CHECK(LoadTxt("", "x", err) == nullptr);
		Zip z;
		CHECK(!z.Open("PK"));
		auto bytes = ReadFile(g_data / "Kurzgeschichte.epub");
		CHECK(bytes.has_value());
		if (bytes) {
			auto half = bytes->substr(0, bytes->size() / 2);  // a cut-off download
			CHECK(LoadEpub(half, err) == nullptr);
		}
	}

	void TestApp()
	{
		const auto books = g_scratch / "books";
		std::error_code ec;
		std::filesystem::remove_all(g_scratch, ec);
		std::filesystem::create_directories(books / "Reihe");
		for (const char* f : { "Kurzgeschichte.epub", "Kapitel-Test.txt", "Gutenberg-Probe.txt", "Gutenberg-Probe.png" })
			std::filesystem::copy_file(g_data / f, books / f);
		std::filesystem::copy_file(g_data / "Logbuch.epub", books / "Reihe" / "Logbuch.epub");
		WriteFile(books / "kaputt.epub", "PK not really");

		FakeHost   host;
		const auto solnet = Utf8(g_scratch / "web" / "ebook_library.json");
		App        app(host, Utf8(books), solnet);
		app.Start();
		CHECK(host.Id() == "tiles");
		host.Drain();
		CHECK(app.Library().size() == 4);  // kaputt.epub skipped
		CHECK(host.images.count("t" + HashHex(Lower("Reihe/Logbuch.epub"))) == 1);
		CHECK(host.widget.empty());

		// the tile view (default): a canvas page, the picture drawn on the worker
		CHECK(host.json.value("canvas", "") == "mem:grid");
		CHECK(host.images.count("grid") == 1 && host.images["grid"].w == app.CanvasW() && host.images["grid"].h == app.CanvasH());
		CHECK(app.Library()[0].tile != nullptr);  // books with a picture have a tile cover
		SavePng(host.images["grid"], "tiles_1.png");
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.TileSelection() == 1);
		CHECK(app.OnEvent(Key(kDown)) == 1 && app.TileSelection() == 4);
		CHECK(app.OnEvent(Key(kDown)) == 1 && app.TileSelection() == 6);  // the last tile (4 books + 3 specials)
		CHECK(app.OnEvent(Key(kDown)) == 1 && app.TileSelection() == 6);
		CHECK(app.OnEvent(Key(kBack)) == 0);  // Back: the phone leaves the app
		host.Drain();
		SavePng(host.images["grid"], "tiles_2.png");
		app.OnEvent(Key(kUp));
		app.OnEvent(Key(kUp));
		app.OnEvent(Key(kLeft));
		CHECK(app.TileSelection() == 0 && !app.TabFocus());
		// up from the first row: the category tabs; Right there goes to the data logs (a list), Left back
		CHECK(app.OnEvent(Key(kUp)) == 1 && app.TabFocus());
		host.Drain();
		SavePng(host.images["grid"], "tiles_tabs.png");
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.CurrentView() == App::View::kGame && app.Category() == 1 && host.json.value("canvas", "") == "mem:list");
		CHECK(!host.fetches.empty() && host.fetches.back().first == "inventory:BOOK");
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.Category() == 2);
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.Category() == 2);  // the last one: stays
		app.OnEvent(Key(kLeft));
		CHECK(app.OnEvent(Key(kLeft)) == 1 && app.CurrentView() == App::View::kLibrary && app.Category() == 0 && !app.TabFocus());
		CHECK(host.store["settings"].find("cat=0") != std::string::npos && app.TileSelection() == 0);
		// Right at the right edge, in any row: the next category
		app.OnEvent(Key(kDown));
		app.OnEvent(Key(kRight));
		CHECK(app.TileSelection() == 4 && app.Category() == 0);
		app.OnEvent(Key(kRight));
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.Category() == 1 && app.CurrentView() == App::View::kGame);
		app.OnEvent(Key(kLeft));
		CHECK(app.Category() == 0 && app.TileSelection() == 5);
		app.OnEvent(Key(kUp));
		app.OnEvent(Key(kLeft));
		app.OnEvent(Key(kLeft));
		CHECK(app.TileSelection() == 0);
		// the cursor comes back to the same book, even when reading it moves it in the order
		app.OnEvent(Key(kRight));
		app.OnEvent(Key(kRight));
		const auto picked = app.Library()[2].key;
		CHECK(app.OnEvent(Key(kEnter)) == 1 && app.CurrentView() == App::View::kInfo);
		app.OnEvent(Link("read"));
		host.Drain();
		app.OnEvent(Link("lib"));
		host.Drain();
		CHECK(app.Library()[std::size_t(app.TileSelection())].key == picked);
		while (app.TileSelection() > 0) app.OnEvent(Key(kLeft));
		CHECK(app.OnEvent(Key(kEnter)) == 1 && app.CurrentView() == App::View::kInfo);
		app.OnEvent(Link("lib"));
		CHECK(host.json.value("canvas", "") == "mem:grid");
		// a phone with another screen shape (screen_aspect in PhoneTest.ini): the picture follows it
		host.canvasW = 756, host.canvasH = 690;
		app.OnEvent({ kOpen, "", 0, 0, "" });
		host.Drain();
		CHECK(host.images["grid"].w == 756 && host.images["grid"].h == 690);
		CHECK(LayoutTiles(756, 690).cols == 4 && LayoutTiles(1332, 600).cols == 5);
		SavePng(host.images["grid"], "tiles_wide.png");
		host.canvasW = 756, host.canvasH = 1230;
		app.OnEvent({ kOpen, "", 0, 0, "" });
		host.Drain();
		// the settings tile, then the list view for the rest
		app.OnEvent(Key(kDown));
		app.OnEvent(Key(kDown));
		app.OnEvent(Key(kEnter));
		CHECK(app.CurrentView() == App::View::kSettings && host.LinkTo("x").empty());
		app.OnEvent(Link("view:1"));
		CHECK(host.store["settings"].find("view=1") != std::string::npos);
		app.OnEvent(Link("lib"));
		host.Drain();
		CHECK(host.json.value("canvas", "") == "mem:list" && StartsWith(RowTo(app, 0, "Ankunft & Abschied"), "book:"));
		SavePng(host.images["list"], "list_books.png");

		// the SolNet site
		const auto site = nlohmann::json::parse(ReadFile(PathFromUtf8(solnet)).value_or(""), nullptr, false);
		CHECK(site.is_object() && site["id"] == "ebooks" && site["pages"]["home"]["blocks"].size() == 5);
		CHECK(site.dump().find("app:commanderj.reader/book/Reihe/Logbuch.epub") != std::string::npos);

		// book page, then read
		const auto key = HashHex(Lower("Kurzgeschichte.epub"));
		app.OnEvent(Link("book:" + key));
		CHECK(app.CurrentView() == App::View::kInfo);
		CHECK(host.Has("img", "mem:c" + key));
		host.Drain();
		CHECK(host.images.count("c" + key) == 1 && host.images["c" + key].w <= 420);
		app.OnEvent(Link("read"));
		CHECK(app.CurrentView() == App::View::kLoading);
		host.Drain();
		CHECK(app.CurrentView() == App::View::kRead);
		CHECK(app.CurrentBook() && app.CurrentBook()->meta.title == "Ankunft & Abschied");
		CHECK(host.json["back"] == "info");
		const int pages = app.PageCount();
		CHECK(pages == 2);  // the cover page has no text

		// keys: Right / Left turn pages, Up / Down stay with the phone, Enter opens the menu
		CHECK(app.OnEvent(Key(kRight)) == 1 && app.CurrentPage() == 1);
		CHECK(host.json["anim"] == "push");
		CHECK(app.OnEvent(Key(kLeft)) == 1 && app.CurrentPage() == 0);
		CHECK(app.OnEvent(Key(kLeft)) == 1 && app.CurrentPage() == 0);  // first page: stays
		CHECK(app.OnEvent(Key(kDown)) == 0);
		app.OnEvent(Key(kRight));
		CHECK(host.store.count("p:" + key) == 1);
		CHECK(host.widget.empty());  // the last page: finished books are not shown

		// menu: bookmark, text size keeps the place, contents
		CHECK(app.OnEvent(Key(kEnter)) == 1 && app.CurrentView() == App::View::kMenu);
		app.OnEvent(Link("mark"));
		CHECK(host.store.count("m:" + key) == 1);
		CHECK(host.LinkTo("Lesezeichen entfernen") == "mark");
		app.OnEvent(Link("size:3"));
		CHECK(app.CurrentSettings().size == 3);
		CHECK(host.store["settings"].find("size=3") != std::string::npos);
		app.OnEvent(Link("toc"));
		CHECK(app.CurrentView() == App::View::kToc && host.json["back"] == "menu");
		const auto mitte = host.LinkTo("Die Mitte");
		CHECK(StartsWith(mitte, "go:"));
		app.OnEvent(Link(mitte));
		CHECK(app.CurrentView() == App::View::kRead && host.Has("p", "Hier beginnt die Mitte"));

		// bookmarks: jump back with the dialog
		app.OnEvent(Key(kEnter));
		app.OnEvent(Link("marks"));
		CHECK(app.CurrentView() == App::View::kMarks);
		app.OnEvent(Link("bm:0"));
		CHECK(host.dialogs.size() == 1 && host.dialogs[0] == "bm:0");
		app.OnEvent({ kDialog, "bm:0", 0, 0, "" });
		CHECK(app.CurrentView() == App::View::kRead && app.CurrentPage() >= 1);

		// go to percent with the keyboard
		app.OnEvent(Key(kEnter));
		app.OnEvent({ kText, "goto", 0, 1, "100" });
		CHECK(app.CurrentPage() == app.PageCount() - 1);
		CHECK(host.Has("note", "Ende"));

		// back to the library: recently read first, finished
		app.OnEvent(Link("lib"));
		CHECK(app.CurrentView() == App::View::kLibrary);
		CHECK(app.Library().front().key == key);
		CHECK(RowTo(app, 0, "Ankunft") == "book:" + key);

		// English
		host.german = false;
		app.OnEvent({ kLanguage, "", 0, 2, "" });
		CHECK(RowTo(app, 0, "Settings") == "settings");
		host.german = true;

		// sort by author
		app.OnEvent(Link("sort:2"));
		CHECK(app.Library().front().meta.author == "Ada Example");
		// newest first: each book got the time the library first saw it
		app.OnEvent(Link("sort:3"));
		CHECK(app.CurrentSettings().sort == 3 && app.Library().front().added > 0 && host.store.count("a:" + app.Library().front().key));
		for (std::size_t i = 1; i < app.Library().size(); ++i) CHECK(app.Library()[i - 1].added >= app.Library()[i].added);
		CHECK(RowTo(app, 0, "Sortieren: Neueste") == "sortnext");
		app.OnEvent(Link("sort:2"));

		// a deep link from SolNet, and a second app start keeps the progress
		app.OnEvent({ kOpen, "book/Reihe/Logbuch.epub", 0, 0, "" });
		host.Drain();
		CHECK(app.CurrentView() == App::View::kRead && app.CurrentBook()->meta.title == "Logbuch der Frontier");
		app.OnEvent(Key(kRight));
		CHECK(host.widget.find("Logbuch der Frontier \xC2\xB7 ") == 0);
		app.OnEvent({ kOpen, "book/gibtesnicht", 0, 0, "" });
		CHECK(app.CurrentView() == App::View::kMessage);

		FakeHost host2;
		host2.store = host.store;
		App app2(host2, Utf8(books), "");
		app2.Start();
		app2.OnEvent({ kOpen, "book/kurzgeschichte", 0, 0, "" });  // before the scan finished: waits
		CHECK(app2.CurrentView() == App::View::kLoading);
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kRead && app2.CurrentPage() == app2.PageCount() - 1);
		CHECK(app2.CurrentSettings().size == 3);

		// Back while a book loads: it stays closed
		app2.OnEvent(Link("book:" + HashHex(Lower("Reihe/Logbuch.epub"))));
		app2.OnEvent(Link("read"));
		CHECK(app2.CurrentView() == App::View::kLoading);
		app2.OnEvent(Link("lib"));
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kLibrary && app2.CurrentBook()->meta.title != "Logbuch der Frontier");

		// settings from the phone's Settings: no back target (leaves the app)
		app2.OnEvent({ kOpen, "settings", 0, 0, "" });
		CHECK(app2.CurrentView() == App::View::kSettings && !host2.json.contains("back"));
		app2.OnEvent(Link("widget:0"));
		CHECK(host2.widget.empty());

		// books from the game
		app2.OnEvent(Link("lib"));
		app2.OnEvent(Link("game"));
		CHECK(!host2.fetches.empty() && host2.fetches.back().first == "inventory:BOOK");
		// an empty BOOK list: the whole inventory is asked, and its BOOK rows are used
		app2.OnEvent({ kFetch, "inv", 0, 1, "[]" });
		CHECK(host2.fetches.back().first == "inventory" && host2.fetches.back().second == "invall");
		app2.OnEvent({ kFetch, "invall", 0, 1, R"([{"id":"00000ABC","name":"Med Pack","type":"ALCH"},{"id":"0002B2B2","name":"Slate","type":"BOOK"}])" });
		CHECK(RowTo(app2, 1, "Slate") == "gb:0002B2B2" && RowTo(app2, 1, "Med Pack").empty());
		// a book the phone calls OTHR: the reader's own check finds it and reads its text from the game's files
		host2.dataDir = Utf8(WriteGameFiles());
		host2.books["0002956C"] = { "Starfield.esm", 0x1234 };
		app2.OnEvent({ kFetch, "inv", 0, 1, "[]" });
		app2.OnEvent({ kFetch, "invall", 0, 1,
			R"([{"id":"0002956C","name":"Frankenstein","type":"OTHR"},{"id":"0002956C","name":"Frankenstein","type":"OTHR"},{"id":"00303C25","name":"Survey Data","type":"OTHR"}])" });
		CHECK(RowTo(app2, 1, "Frankenstein") == "gb:0002956C" && RowTo(app2, 1, "Survey").empty());
		const auto fetches = host2.fetches.size();
		app2.OnEvent(Link("gb:0002956C"));
		CHECK(host2.fetches.size() == fetches);  // not asked of the phone
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kRead && host2.Has("p", "Dear Kris,") && host2.json["back"] == "game");
		app2.OnEvent(Link("game"));
		app2.OnEvent(Link("gamerefresh"));
		CHECK(host2.fetches.back().first == "inventory:BOOK");
		app2.OnEvent({ kFetch, "inv", 0, 1, R"([{"id":"0001A2B3","name":"Constellation Handbook","count":1}])" });
		CHECK(RowTo(app2, 1, "Constellation") == "gb:0001A2B3");
		app2.OnEvent(Link("gb:0001A2B3"));
		CHECK(host2.fetches.back().first == "book:0001A2B3");
		app2.OnEvent({ kFetch, "gb:0001A2B3", 0, 1, R"({"id":"0001A2B3","name":"Constellation Handbook","pages":["First page.\nSecond line.","Page two."]})" });
		CHECK(app2.CurrentView() == App::View::kRead && host2.Has("p", "Second line.") && host2.json["back"] == "game");
		app2.OnEvent(Link("game"));
		CHECK(app2.CurrentView() == App::View::kGame && app2.Category() == 1);
		// back on the row it was opened from; Up / Down move, Enter opens, Back leaves the app
		CHECK(app2.ListRows(1)[std::size_t(app2.ListSelection())].target == "gb:0001A2B3");
		{
			// opened: marked as read (an eye), no origin in the text
			const auto r = app2.ListRows(1)[std::size_t(app2.ListSelection())];
			CHECK(!r.unseen && r.sub.find("gelesen") != std::string::npos && r.sub.find("Starfield") == std::string::npos);
		}
		CHECK(app2.OnEvent(Key(kDown)) == 1 && app2.ListRows(1)[std::size_t(app2.ListSelection())].target == "gsortnext");
		CHECK(app2.OnEvent(Key(kUp)) == 1 && app2.ListRows(1)[std::size_t(app2.ListSelection())].target == "gb:0001A2B3");
		CHECK(app2.OnEvent(Key(kBack)) == 0);

		// newest first: on the first look in inventory order (later = newer), then what came in since on top, marked
		CHECK(std::find(host2.topics.begin(), host2.topics.end(), "item_added") != host2.topics.end());
		host2.books["00000B01"] = { "Starfield.esm", 0 };
		host2.books["00000B02"] = { "Starfield.esm", 0 };
		host2.books["00000B03"] = { "Starfield.esm", 0 };
		app2.OnEvent(Link("gamerefresh"));
		app2.OnEvent({ kFetch, "inv", 0, 1, R"([{"id":"00000B01","name":"Alpha","type":"OTHR"},{"id":"00000B02","name":"Beta","type":"OTHR"}])" });
		app2.OnEvent({ kFetch, "invall", 0, 1, R"([{"id":"00000B01","name":"Alpha","type":"OTHR"},{"id":"00000B02","name":"Beta","type":"OTHR"}])" });
		auto order = [&]() {
			std::vector<std::string> names;
			for (const auto& r : app2.ListRows(1))
				if (StartsWith(r.target, "gb:")) names.push_back(r.title);
			return names;
		};
		CHECK(order() == std::vector<std::string>({ "Beta", "Alpha" }));
		host2.now += 10;
		app2.OnEvent({ kTopic, "item_added", 0, 0, R"([{"id":"00000B03","name":"Gamma","type":"OTHR","count":1},{"id":"0000000A","name":"Digipick","type":"MISC","count":1}])" });
		CHECK(host2.store.count("i:00000B03") && !host2.store.count("i:0000000A"));
		app2.OnEvent({ kFetch, "inv", 0, 1, "[]" });
		app2.OnEvent({ kFetch, "invall", 0, 1,
			R"([{"id":"00000B01","name":"Alpha","type":"OTHR"},{"id":"00000B03","name":"Gamma","type":"OTHR"},{"id":"00000B02","name":"Beta","type":"OTHR"}])" });
		CHECK(order() == std::vector<std::string>({ "Gamma", "Beta", "Alpha" }));
		{
			bool fresh = false;
			for (const auto& r : app2.ListRows(1)) fresh = fresh || (r.title == "Gamma" && r.badge == "NEU");
			CHECK(fresh);
		}
		host2.Drain();
		SavePng(host2.images["list"], "list_data.png");
		app2.OnEvent(Link("gsort:1"));
		CHECK(order() == std::vector<std::string>({ "Alpha", "Beta", "Gamma" }) && app2.CurrentSettings().gameSort == 1);
		app2.OnEvent(Link("gsort:0"));
		// a skill magazine has nothing to read: left out of the list
		host2.books["00000088"] = { "Starfield.esm", 0 };
		app2.OnEvent({ kFetch, "inv", 0, 1, R"([{"id":"00000088","name":"Mining Monthly","type":"OTHR"},{"id":"00000B01","name":"Alpha","type":"OTHR"}])" });
		host2.Drain();
		CHECK(RowTo(app2, 1, "Mining Monthly").empty() && !RowTo(app2, 1, "Alpha").empty());
		// picked up: opened by default, at once (phone in hand) or when the reader opens next; or just a message
		CHECK(app2.CurrentSettings().pickup == 2);
		CHECK(!host2.actions.empty() && std::get<0>(host2.actions.back()) == "open_app" && std::get<1>(host2.actions.back()).find("00000B03") != std::string::npos);
		app2.OnEvent(Link("pickup:2"));
		CHECK(app2.CurrentSettings().pickup == 2);
		app2.OnEvent({ kTopic, "item_added", 0, 0, R"([{"id":"0002956C","name":"Frankenstein","type":"OTHR","count":1}])" });
		CHECK(std::get<0>(host2.actions.back()) == "open_app" && std::get<1>(host2.actions.back()).find("gb/0002956C") != std::string::npos);
		app2.OnEvent({ kAction, "pickup", 0, 0, "the phone is away" });
		CHECK(host2.timers["pickup"] == 300);
		const auto acts = host2.actions.size();
		app2.OnEvent({ kTimer, "pickup", 0, 0, "" });
		CHECK(host2.actions.size() == acts);  // still away
		host2.phoneOut = 1;
		app2.OnEvent({ kTimer, "pickup", 0, 0, "" });
		CHECK(host2.actions.size() == acts + 1 && std::get<0>(host2.actions.back()) == "open_app" && host2.timers["pickup"] == 0);
		host2.phoneOut = 0;
		app2.OnEvent({ kAction, "pickup", 0, 0, "the phone is away" });  // missed it: the reader still opens it next time
		app2.OnEvent({ kClose, "", 0, 0, "" });
		app2.OnEvent({ kOpen, "", 0, 0, "" });
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kRead && host2.Has("p", "Dear Kris,"));
		app2.OnEvent({ kOpen, "", 0, 0, "" });  // only once
		CHECK(app2.CurrentView() == App::View::kRead);
		app2.OnEvent({ kOpen, "gb/0002956C", 0, 0, "" });  // the phone opened the reader for it
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kRead);
		app2.OnEvent(Link("game"));
		app2.OnEvent(Link("pickup:1"));
		app2.OnEvent(Link("game"));

		// an audio log: found as one, played through its scene, drawn as a player
		host2.books["003A0001"] = { "Starfield.esm", 0 };
		app2.OnEvent({ kFetch, "inv", 0, 1, R"([{"id":"003A0001","name":"Vale's Log","type":"OTHR"},{"id":"0002956C","name":"Frankenstein","type":"OTHR"}])" });
		host2.Drain();
		CHECK(app2.IsAudioId("003A0001") && !app2.IsAudioId("0002956C"));
		CHECK(RowTo(app2, 2, "Vale") == "gb:003A0001" && RowTo(app2, 1, "Vale").empty());
		app2.OnEvent(Link("gb:003A0001"));
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kAudio && host2.Id() == "audio" && host2.images.count("audio"));
		CHECK(app2.CurrentAudio().lines.size() == 3);
		for (const auto& [w, h] : std::vector<std::pair<int, int>>{ { 756, 1230 }, { 636, 488 } }) {
			host2.canvasW = w, host2.canvasH = h;
			app2.OnEvent(Key(kEnter));  // play
			CHECK(app2.AudioPlaying() && host2.scenes.back() == std::make_pair(uint32_t(0x3A0100), true) && host2.timers["audio"] == 100);
			host2.nowMs += 2500;
			app2.OnEvent({ kTimer, "audio", 0, 0, "" });
			host2.Drain();
			CHECK(host2.images["audio"].w == w && host2.images["audio"].h == h);
			SavePng(host2.images["audio"], w > h ? "audio-wide.png" : "audio.png");
			app2.OnEvent(Key(kEnter));  // stop
			CHECK(!app2.AudioPlaying() && host2.scenes.back() == std::make_pair(uint32_t(0x3A0100), false) && host2.timers["audio"] == 0);
			host2.Drain();
		}
		SavePng(host2.images["audio"], "audio-stopped.png");
		// left / right: the next display (bars, ring), kept in the settings; the scope comes first
		SavePng(host2.images["audio"], "audio-scope-stopped.png");
		app2.OnEvent(Key(kRight));
		{
			bool saved = false;
			for (const auto& [k, val] : host2.store) saved = saved || val.find("aview=1") != std::string::npos;
			CHECK(saved);
		}
		app2.OnEvent(Key(kEnter));
		host2.nowMs += 2500;
		app2.OnEvent({ kTimer, "audio", 0, 0, "" });
		host2.Drain();
		SavePng(host2.images["audio"], "audio-bars.png");
		app2.OnEvent(Key(kRight));
		host2.Drain();
		SavePng(host2.images["audio"], "audio-ring.png");
		app2.OnEvent(Key(kEnter));
		app2.OnEvent(Key(kRight));
		{
			bool saved = false;
			for (const auto& [k, val] : host2.store) saved = saved || val.find("aview=0") != std::string::npos;
			CHECK(saved);
		}
		host2.Drain();
		host2.canvasW = 756, host2.canvasH = 1230;
		// it plays on when the player leaves, and ends by itself after the estimated length
		app2.OnEvent(Key(kEnter));
		app2.OnEvent(Key(kBack));
		CHECK(app2.CurrentView() == App::View::kGame && app2.AudioPlaying() && app2.Category() == 2);
		{
			bool playing = false;
			for (const auto& r : app2.ListRows(2)) playing = playing || (r.title.find("Vale") != std::string::npos && r.badge == "läuft");
			CHECK(playing);
		}
		host2.Drain();
		SavePng(host2.images["list"], "list_audio.png");
		app2.OnEvent(Link("gb:003A0001"));
		host2.Drain();
		CHECK(app2.CurrentView() == App::View::kAudio && app2.AudioPlaying());
		host2.nowMs += 60000;
		app2.OnEvent({ kTimer, "audio", 0, 0, "" });
		host2.Drain();
		CHECK(!app2.AudioPlaying());
		// the game says it has ended (before the estimate): stopped; not in the first two seconds
		app2.OnEvent(Key(kEnter));
		host2.sceneState = 0;
		host2.nowMs += 1000;
		app2.OnEvent({ kTimer, "audio", 0, 0, "" });
		CHECK(app2.AudioPlaying());
		host2.nowMs += 2000;
		app2.OnEvent({ kTimer, "audio", 0, 0, "" });
		host2.Drain();
		CHECK(!app2.AudioPlaying());
		host2.sceneState = -1;
		// the game refuses: a message, no playing
		host2.sceneOk = false;
		app2.OnEvent(Key(kEnter));
		host2.Drain();
		CHECK(!app2.AudioPlaying());
		SavePng(host2.images["audio"], "audio-refused.png");
		app2.OnEvent(Key(kBack));
		CHECK(app2.CurrentView() == App::View::kGame);

		CHECK(!host.badJson && !host2.badJson);
		std::printf("  %d pages sent, %zu saved values\n", host.pages + host2.pages, host.store.size());
	}
}

int main(int argc, char** argv)
{
	if (argc < 3) {
		std::printf("usage: ReaderTest <test data folder> <scratch folder>\n");
		return 2;
	}
	g_data = PathFromUtf8(argv[1]);
	g_scratch = PathFromUtf8(argv[2]);
	// fonts for the tile pictures where there are no Windows fonts (Linux)
	SetFontSearch({ "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf" });
	TestUtil();
	TestHtml();
	TestEpub3();
	TestEpub2();
	TestTxt();
	TestBadFiles();
	TestGameText();
	TestApp();
	std::printf("%d of %d checks failed\n", g_failed, g_checks);
	return g_failed ? 1 : 0;
}

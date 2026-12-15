// The eBook reader app: library, book page, table of contents, reading view, bookmarks, settings and the books the
// player carries in the game. It talks to the phone only through Host, so the tests can drive it without the game.
//
// Threads: every App function runs under the caller's lock (the plugin holds one mutex for events and job results).
// Slow work (scanning the folder, opening a book, decoding a cover) is handed to Host::Post as a Job: its outer
// function runs on a worker without the lock and must not touch the App; the function it returns runs under the lock.
#pragma once

#include "core/book.h"
#include "core/gametext.h"
#include "core/canvas.h"
#include "core/image.h"

#include <cstdint>
#include <functional>
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace Reader
{
	inline constexpr const char* kAppId = "commanderj.reader";
	inline constexpr const char* kVersion = "0.4.0";

	// the phone's event numbers (StarPhoneAPI.h)
	enum EventType { kOpen = 1, kClose = 2, kLink = 3, kKey = 4, kLanguage = 5, kPhone = 6, kText = 7, kDialog = 8, kTimer = 9, kFetch = 10, kAction = 11, kTopic = 12 };
	enum KeyCode { kUp = 1, kDown = 2, kLeft = 3, kRight = 4, kEnter = 5, kBack = 6 };

	struct Event
	{
		int         type = 0;
		std::string target;
		int         key = 0;
		int         value = 0;
		std::string text;
	};

	using Job = std::function<std::function<void()>()>;

	// where a book of the game keeps its text (Host::GameBook)
	struct GameBookSource
	{
		std::string plugin;  // the file holding its description, e.g. "Starfield.esm"
		uint32_t    textId = 0;
	};

	class Host
	{
	public:
		virtual ~Host() = default;
		virtual void    SetPage(const std::string& a_json) = 0;
		virtual void    SetImage(const std::string& a_name, const Image* a_image) = 0;  // nullptr removes it
		virtual bool    StoreGet(const std::string& a_key, std::string& a_value) = 0;
		virtual void    StoreSet(const std::string& a_key, const std::string* a_value) = 0;  // nullptr removes it
		virtual void    SetWidget(const std::string& a_text) = 0;
		virtual void    Fetch(const std::string& a_key, const std::string& a_tag) = 0;
		virtual void    Dialog(const std::string& a_tag, const std::string& a_title, const std::string& a_text, const std::string& a_button0,
			   const std::string& a_button1) = 0;
		virtual void    Sound(const std::string& a_name) = 0;
		virtual bool    PreferGerman() = 0;  // for the "automatic" language setting
		virtual int64_t Now() = 0;           // seconds since 1970
		virtual void    Post(Job a_job) = 0;
		virtual void    Log(const std::string& a_text) = 0;
		// books of the game, read by the reader itself (the phone's own reading may not know them):
		// a_formId ("0002956C") is a book -> where its text is; called on the event thread
		virtual bool        GameBook(const std::string& /*a_formId*/, GameBookSource& /*a_source*/) { return false; }
		virtual std::string GameDataDir() { return "Data"; }
		virtual std::string GameLanguage() { return "en"; }  // strings language: "en", "de", "fr", ...
		virtual std::string PlayerName() { return {}; }
		// audio logs: start or stop a scene of the game (form id at run time); false if the game would not
		virtual bool PlayScene(uint32_t /*a_sceneId*/, bool /*a_start*/) { return false; }
		// whether the scene plays: 1 yes, 0 no, -1 not known (yet); asks the game again in the background
		virtual int SceneState(uint32_t /*a_sceneId*/) { return -1; }
		// kTimer events with target a_tag every a_ms milliseconds; 0 stops them
		virtual void    SetTimer(const std::string& /*a_tag*/, int /*a_ms*/) {}
		virtual int64_t NowMs() { return Now() * 1000; }
		// kTopic events for a phone topic ("item_added")
		virtual void Subscribe(const std::string& /*a_topic*/) {}
		// ask the phone to act ("open_app", "message"); answered by a kAction event with target a_tag
		virtual void Action(const std::string& /*a_action*/, const std::string& /*a_argsJson*/, const std::string& /*a_tag*/) {}
		// 1 while the phone is in the player's hand, 0 put away, -1 not known
		virtual int PhoneOut() { return -1; }

		// the pixels a canvas page fills (the phone's screen under its status bar); the default is the upright
		// 756 x 1332 screen
		virtual void CanvasSize(int& a_w, int& a_h)
		{
			a_w = 756;
			a_h = 1230;
		}
	};

	struct LibraryEntry
	{
		std::string path;  // absolute, UTF-8
		std::string rel;   // relative to the books folder with '/', e.g. "Sci-Fi/Dune.epub"
		std::string key;   // stable id for saved values: hash of rel
		BookMeta    meta;  // coverBytes left empty
		std::shared_ptr<const Image> tile;  // the cover at tile size; nullptr: none (a drawn cover)
		int         para = 0;
		double      fraction = 0.0;
		int64_t     lastRead = 0;
		int64_t     added = 0;     // when the library first saw it (seconds; saved as "a:<key>")
		int64_t     modified = 0;  // the file's time (only for ordering)
	};

	struct Settings
	{
		int  size = 1;      // 0 small, 1 normal, 2 large, 3 extra large
		int  language = 0;  // 0 automatic, 1 German, 2 English
		int  sort = 0;      // 0 recently read, 1 title, 2 author, 3 newest (recently added)
		int  view = 0;      // library: 0 tiles, 1 list
		bool widget = true;
		bool solnet = true;
		int  gameSort = 0;  // books you carry: 0 newest first, 1 by name
		int  audioStyle = 0;  // audio logs: 0 scope, 1 bars, 2 ring
		int  pickup = 2;    // a book / note / audio log picked up: 0 nothing, 1 a message, 2 open it in the reader
		int  cat = 0;       // the category shown first: 0 eBooks, 1 data logs, 2 audio logs

		std::string Save() const;
		void        Load(const std::string& a_text);
	};

	// first paragraph of each page for a text size (pages hold about a fixed number of characters and never run over
	// a chapter start)
	std::vector<int> Paginate(const Book& a_book, int a_size);

	class App
	{
	public:
		// a_booksDir: the folder with the books; a_solnetFile: the SolNet site file to write ("" = never)
		App(Host& a_host, std::string a_booksDir, std::string a_solnetFile);

		// after registering: loads the settings and starts the first scan
		void Start();

		// a phone event; the return value is the answer for kKey (1 = used)
		int OnEvent(const Event& a_event);

		// for tests and the log
		enum class View { kLibrary, kInfo, kToc, kRead, kMenu, kMarks, kSettings, kGame, kLoading, kMessage, kAudio };
		View                              CurrentView() const { return m_view; }
		const std::vector<LibraryEntry>&  Library() const { return m_lib; }
		const std::shared_ptr<Book>&      CurrentBook() const { return m_book; }
		int                               CurrentPage() const { return m_page; }
		int                               PageCount() const { return int(m_pages.size()); }
		const Settings&                   CurrentSettings() const { return m_settings; }
		int                               TileSelection() const { return m_tileSel; }
		bool                              TabFocus() const { return m_tabFocus; }
		int                               Category() const { return m_settings.cat; }
		// the rows of a list category (0 the library as a list, 1 data logs, 2 audio logs) and the selected one
		std::vector<ListRow>              ListRows(int a_cat) const;
		int                               ListSelection() const { return m_listSel[std::size_t(std::clamp(m_settings.cat, 0, 2))]; }

		// the size of the last tile picture (Host::CanvasSize when it was drawn)
		int CanvasW() const { return m_canvasW; }
		int CanvasH() const { return m_canvasH; }

		// the SolNet site JSON for a library (public for the tests)
		static std::string SolNetSite(const std::vector<LibraryEntry>& a_lib);

	private:
		std::string T(const char* a_de, const char* a_en) const;
		bool        German() const;

		void Show(const char* a_anim = "");
		void Go(View a_view, const char* a_anim);

		bool        Tiles() const { return m_settings.view == 0; }
		int         TileCount() const;
		void        RedrawTiles();
		int         TileKey(int a_key);
		void        TileEnter();
		std::string InfoPage() const;
		std::string TocPage() const;
		std::string ReadPage() const;
		std::string MenuPage() const;
		std::string MarksPage() const;
		std::string SettingsPage() const;
		std::vector<std::string> TabNames() const;
		void                     RedrawList();
		int                      ListKey(int a_key);
		void                     SwitchCategory(int a_delta);
		std::string              TileKeyOf(int a_index) const;
		std::string LoadingPage() const;
		std::string MessagePage() const;

		void Scan();
		void SortLibrary();
		void LoadProgress(LibraryEntry& a_entry);
		void UpdateWidget();
		void SaveSettings();

		LibraryEntry* Entry(const std::string& a_key);
		void          ShowInfo(const std::string& a_key, const char* a_anim);
		void          OpenBook(const std::string& a_key, View a_then, int a_para);
		void          OpenDeepLink(const std::string& a_path);
		void          InstallBook(std::shared_ptr<Book> a_book, const std::string& a_storeKey, int a_para);
		void          GoToPara(int a_para, const char* a_anim);
		void          TurnPage(int a_delta);
		void          SaveProgress();
		void          LoadMarks();
		void          SaveMarks();
		std::string   ChapterTitle(int a_para) const;
		std::string   Percent(double a_fraction) const;
		void          Fail(const std::string& a_text);
		void          InstallGameBook(const std::string& a_id, const std::string& a_name, const std::vector<std::string>& a_pages);

		// audio logs
		void   InstallAudio(const std::string& a_id, const std::string& a_name, const AudioLog& a_log, const std::string& a_error);
		void   RedrawAudio();
		int    AudioKey(int a_key);
		void   AudioToggle();
		double AudioTime() const;
		void   CheckAudioIds();
		void   SortGameBooks();
		void   NoteGameTimes(const std::vector<std::string>& a_inventoryOrder);
		void   OpenGameItem(const std::string& a_id, const std::string& a_name);
		void   PickedUp(const std::string& a_id, const std::string& a_name);

	public:
		bool AudioPlaying() const { return m_audioPlaying; }
		const AudioLog& CurrentAudio() const { return m_audio; }
		bool IsAudioId(const std::string& a_id) const { return m_audioIds.count(a_id) != 0; }

	private:

		Host&       m_host;
		std::string m_booksDir, m_solnetFile;
		Settings    m_settings;

		View m_view = View::kLibrary;
		View m_tocBack = View::kInfo;     // where Back leaves the table of contents / bookmarks
		View m_readBack = View::kInfo;    // where Back leaves the reading view
		bool m_settingsFromSystem = false;

		std::vector<LibraryEntry> m_lib;
		int                       m_tileSel = 0, m_tileTop = 0;
		std::string               m_tileKey;  // the selected tile ("book:<key>", "#<special>"): kept when the order changes
		bool                      m_tabFocus = false;  // the selection is on the category tabs
		std::array<int, 3>         m_listSel{}, m_listTop{};
		std::array<std::string, 3> m_listKey;  // the selected row's target per category: kept when the list changes
		uint32_t                  m_drawGen = 0;
		int                       m_canvasW = 756, m_canvasH = 1230;
		bool                      m_scanning = false, m_scanned = false;
		std::string               m_pendingDeepLink;
		std::string               m_selKey;    // the library entry of the book page
		std::string               m_coverKey;  // the cover picture given for the book page

		std::shared_ptr<Book> m_book;
		std::string           m_bookStoreKey;  // "p:<key>" / "m:<key>" suffix; "g<form id>" for game books
		std::string           m_bookEntryKey;  // library key, "" for game books
		std::vector<int>      m_pages;
		int                   m_page = 0;
		std::vector<int>      m_marks;
		uint32_t              m_loadGen = 0;
		std::string           m_loadingTitle;
		std::string           m_message;

		std::vector<std::pair<std::string, std::string>> m_gameBooks;  // (form id, name)
		std::map<std::string, int64_t>                   m_gameTimes;  // form id -> when it came into the inventory (as far as known)
		std::set<std::string>                            m_gameNew;    // came in since the list was looked at before
		std::string                                      m_pickupId, m_pickupName;  // to open when the reader opens next ("open it")
		int                                              m_gameState = 0;  // 0 not asked, 1 asking, 2 got, 3 failed
		std::string                                      m_gameError;

		AudioLog              m_audio;
		std::string           m_audioId, m_audioTitle, m_audioStatus;
		bool                  m_audioPlaying = false, m_audioDrawing = false, m_audioDirty = false;
		int64_t               m_audioStartMs = 0;
		std::set<std::string> m_audioIds;  // inventory books that are audio logs
	};
}

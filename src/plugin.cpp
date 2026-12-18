// StarPhone Reader: the SFSE plugin. Gets the StarPhone Pro Max API (include/StarPhoneAPI.h), registers the app and
// connects the phone to the reader core (src/core/app.h).
//
// Threads: the phone calls OnEvent on the game thread (outside its own lock). Slow work runs on one worker thread
// (Worker); its results go into the app under g_lock, like the events, so the app sees one thread at a time.

#include "SFSE/SFSE.h"
#include "RE/Starfield.h"
#include "RE/G/GameVM.h"
#include "RE/I/IObjectHandlePolicy.h"
#include "RE/I/IStackCallbackSaveInterface.h"
#include "RE/A/Array.h"
#include "RE/I/IVirtualMachine.h"
#include "RE/O/Object.h"
#include "RE/O/ObjectTypeInfo.h"
#include "RE/V/VirtualMachine.h"
#include "RE/S/Struct.h"
#include "RE/T/TESFile.h"
#include "RE/V/Variable.h"
#include "RE/T/TESForm.h"
#include "RE/B/BSTEvent.h"
#include "RE/IDs.h"

#include "StarPhoneAPI.h"
#include "core/app.h"
#include "core/util.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string_view>
#include <thread>

// kernel32 (no <windows.h>: CommonLibSF declares its own Windows types)
extern "C" __declspec(dllimport) unsigned short __stdcall GetUserDefaultUILanguage();

namespace
{
	constexpr const char* kBooksDir = "Data\\SFSE\\Plugins\\StarPhoneReader\\books";
	constexpr const char* kPhoneIni = "Data\\SFSE\\Plugins\\PhoneTest.ini";
	constexpr const char* kSolNetFile = "Data\\SFSE\\Plugins\\PhoneTest\\web\\ebook_library.json";

	const StarPhoneAPI* g_api = nullptr;
	int32_t             g_app = -1;
	std::mutex          g_lock;  // the app's state: events and job results

	bool Has(std::size_t a_offset) { return g_api && g_api->size >= a_offset + sizeof(void*); }
#define HAS(fn) Has(offsetof(StarPhoneAPI, fn))

	// one worker thread for slow jobs, in order
	class Worker
	{
	public:
		void Post(Reader::Job a_job)
		{
			{
				std::lock_guard lk(m_lock);
				m_jobs.push_back(std::move(a_job));
				if (!m_started) {
					m_started = true;
					std::thread([this]() { Run(); }).detach();
				}
			}
			m_cv.notify_one();
		}

	private:
		void Run()
		{
			while (true) {
				Reader::Job job;
				{
					std::unique_lock lk(m_lock);
					m_cv.wait(lk, [this]() { return !m_jobs.empty(); });
					job = std::move(m_jobs.front());
					m_jobs.pop_front();
				}
				try {
					auto then = job();  // without g_lock: reads files, decodes pictures
					if (then) {
						std::lock_guard lk(g_lock);
						then();
					}
				} catch (const std::exception& e) {
					REX::ERROR("job failed: {}", e.what());
				} catch (...) {
					REX::ERROR("job failed");
				}
			}
		}

		std::mutex              m_lock;
		std::condition_variable m_cv;
		std::deque<Reader::Job> m_jobs;
		bool                    m_started = false;
	};

	std::string Absolute(const char* a_relative);

	// --- books of the game ---------------------------------------------------------------------------------------
	// StarPhone 1.4.2 looks for books with form type 0x17, but a book (TESObjectBOOK) is 0x23 in Starfield, so the
	// phone lists them as OTHR and will not read them. We find them ourselves: a BOOK form keeps the string id of
	// its text at +0x148 (TESDescription at +0x138); the text is in <plugin>_<language>.dlstrings.
	constexpr std::uint8_t  kFormTypeBook = 0x23;
	constexpr std::size_t   kFormTypeOffset = 0x2E;
	constexpr std::size_t   kBookTextIdOffset = 0x148;

	struct RawBook
	{
		std::uint8_t  type = 0;
		std::uint32_t textId = 0;
		char          owner[260] = {};
	};

	// no C++ objects here: SEH (__try) and unwinding do not mix
	bool ReadRawBook(const RE::TESForm* a_form, RawBook* a_out)
	{
		__try {
			const auto form = a_form;
			if (!form) return false;
			const auto bytes = reinterpret_cast<const std::uint8_t*>(form);
			a_out->type = bytes[kFormTypeOffset];
			if (a_out->type != kFormTypeBook) return true;
			a_out->textId = *reinterpret_cast<const std::uint32_t*>(bytes + kBookTextIdOffset);
			__try {
				if (const auto file = form->GetDescriptionOwnerFile()) {
					for (std::size_t i = 0; i + 1 < sizeof(a_out->owner) && file->fileName[i]; ++i) a_out->owner[i] = file->fileName[i];
				}
			} __except (1) {
				a_out->owner[0] = 0;
			}
			return true;
		} __except (1) {
			return false;
		}
	}

	// --- audio logs: the scene of the game, started and stopped through Papyrus (Scene.Start / Stop / IsPlaying) ---
	constexpr std::uint8_t kFormTypeScene = 0x88;

	std::uint8_t FormTypeOf(const RE::TESForm* a_form)
	{
		__try {
			return a_form ? reinterpret_cast<const std::uint8_t*>(a_form)[kFormTypeOffset] : 0;
		} __except (1) {
			return 0;
		}
	}

	// the answer of Scene.IsPlaying, kept for the app (the VM answers on its own thread)
	std::atomic<std::uint32_t> g_askedScene{ 0 };
	std::atomic<int>           g_sceneState{ -1 };
	std::atomic<std::int64_t>  g_sceneAskedAt{ 0 };

	class IsPlayingCallback : public RE::BSScript::IStackCallbackFunctor
	{
	public:
		explicit IsPlayingCallback(std::uint32_t a_scene) : m_scene(a_scene) {}
		void CallQueued() override {}
		void CallCanceled() override {}
		void StartMultiDispatch() override {}
		void EndMultiDispatch() override {}
		void operator()(RE::BSScript::Variable a_result) override
		{
			if (g_askedScene.load() != m_scene) return;
			g_sceneState.store(a_result.is<bool>() ? (RE::BSScript::get<bool>(a_result) ? 1 : 0) : -1);
		}

	private:
		std::uint32_t m_scene;
	};

	// ---- stopping an audio log ----
	// Scene.Stop() in the middle of a line leaves that line's subtitle behind in the game: it came back whenever
	// someone spoke next, and hiding or re-showing it from outside only moved the problem. So Stop first pauses the
	// scene (the line being spoken ends as it would anyway, no new one starts) and stops it once that line is over:
	// when the game takes the subtitle away, at the latest after 20 seconds. Paused between two lines (no subtitle on the
	// screen), it stops at once.

	int64_t SteadyMs();
	bool    CallScene(std::uint32_t a_id, const char* a_function, const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>& a_callback, bool a_log,
		   int a_boolArg = -1);

	std::atomic<std::uint32_t> g_stopPending{ 0 };  // a paused scene to stop when its line is over
	std::atomic<int64_t>       g_pausedAt{ 0 };
	std::atomic<bool>          g_subShowing{ false };  // a subtitle is on the screen (any speaker)
	std::atomic<int64_t>       g_subShownAt{ 0 };

	void StopPaused(const char* a_why)
	{
		const auto id = g_stopPending.exchange(0);
		if (!id) return;
		REX::INFO("scene {:08X}: the line is over ({}, {} ms after the pause), stopping it", id, a_why, SteadyMs() - g_pausedAt.load());
		CallScene(id, "Stop", {}, true);
	}

	// which subtitle is on the screen: so a pause between two lines stops at once, not after 20 s
	class LineStartWatch : public RE::BSTEventSink<RE::ShowSubtitleEvent::Event>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::ShowSubtitleEvent::Event& a_event, RE::BSTEventSource<RE::ShowSubtitleEvent::Event>*) override
		{
			g_subShowing.store(true);
			g_subShownAt.store(SteadyMs());
			if (g_stopPending.load()) {
				const std::string_view text = a_event.subtitleText ? a_event.subtitleText : "";
				REX::INFO("audio log: while paused, a subtitle shows ({} ms after the pause): \"{}\"", SteadyMs() - g_pausedAt.load(), text.substr(0, 60));
			}
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	class LineEndWatch : public RE::BSTEventSink<RE::HideSubtitleEvent::Event>
	{
	public:
		RE::BSEventNotifyControl ProcessEvent(const RE::HideSubtitleEvent::Event&, RE::BSTEventSource<RE::HideSubtitleEvent::Event>*) override
		{
			g_subShowing.store(false);
			// a moment after the pause: the subtitle that goes now is the one of the paused line
			if (g_stopPending.load() && SteadyMs() - g_pausedAt.load() > 150) StopPaused("subtitle gone");
			return RE::BSEventNotifyControl::kContinue;
		}
	};

	void WatchLineEnds()
	{
		static bool done = false;
		if (done) return;
		done = true;
		static LineEndWatch  ends;
		static LineStartWatch starts;
		try {
			if (auto* source = RE::HideSubtitleEvent::Event::GetEventSource()) source->RegisterSink(&ends);
			if (auto* source = RE::ShowSubtitleEvent::Event::GetEventSource()) source->RegisterSink(&starts);
			REX::INFO("audio log: watching for line starts and ends");
		} catch (...) {
			REX::WARN("audio log: could not watch for line ends");
		}
	}

	int64_t SteadyMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	// Scene.<a_function>() on the scene a_id; false if the game would not take the call
	bool CallScene(std::uint32_t a_id, const char* a_function, const RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor>& a_callback, bool a_log,
		int a_boolArg)
	{
		const auto form = RE::TESForm::LookupByID(a_id);
		if (!form) {
			REX::WARN("scene {:08X}: not in the game", a_id);
			return false;
		}
		const auto type = FormTypeOf(form);
		if (type != kFormTypeScene) {
			REX::WARN("scene {:08X}: form type {:02X}, not a scene", a_id, type);
			return false;
		}
		const auto gameVM = RE::GameVM::GetSingleton();
		const auto vm = gameVM ? gameVM->GetVM() : nullptr;
		if (!vm) {
			REX::WARN("scene {:08X}: no Papyrus VM", a_id);
			return false;
		}
		auto&      policy = vm->GetObjectHandlePolicy();
		const auto handle = policy.GetHandleForObject(type, form);
		if (handle == policy.EmptyHandle()) {
			REX::WARN("scene {:08X}: no script handle", a_id);
			return false;
		}
		// the scene's script object: the one bound to it, else a new "Scene" object bound to its handle (what
		// CommonLibSF's PackVariable does for a form passed to Papyrus)
		RE::BSTSmartPointer<RE::BSScript::Object>         object;
		RE::BSTSmartPointer<RE::BSScript::ObjectTypeInfo> typeInfo;
		bool                                              bound = vm->FindBoundObject(handle, "Scene", true, object, false) && object;
		bool                                              created = false;
		if (!bound) {
			const auto vmInt = RE::BSScript::Internal::VirtualMachine::GetSingleton();
			if (vmInt && vm->GetScriptObjectType(type, typeInfo) && typeInfo && vm->CreateObject(typeInfo->name, object) && object) {
				vmInt->BindObject(object, handle, false);
				created = true;
			} else {
				object.reset();
			}
		}
		const RE::BSFixedString                                          className("Scene"), function(a_function);
		const RE::BSTThreadScrapFunction<bool(RE::BSScrapArray<RE::BSScript::Variable>&)> args = [a_boolArg](RE::BSScrapArray<RE::BSScript::Variable>& a_args) {
			if (a_boolArg >= 0) {
				a_args.resize(1);
				a_args[0] = a_boolArg != 0;
			}
			return true;
		};
		const bool ok = object ? vm->DispatchMethodCall(object, function, args, a_callback, 0) : vm->DispatchMethodCall(handle, className, function, args, a_callback, 0);
		if (a_log || !ok)
			REX::INFO("scene {:08X}: Scene.{}() {} (script object {})", a_id, a_function, ok ? "sent" : "refused", bound ? "found" : created ? "created" : "none");
		return ok;
	}

	bool IsPluginName(const std::string& a_name)
	{
		if (a_name.size() < 5) return false;
		std::string ext = a_name.substr(a_name.size() - 4);
		for (auto& c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
		return ext == ".esm" || ext == ".esp" || ext == ".esl";
	}

	// sLanguage=de in an ini file, or empty
	std::string IniLanguage(const std::filesystem::path& a_file)
	{
		const auto text = Reader::ReadFile(a_file, 1u << 20);
		if (!text) return {};
		for (auto line : Reader::Split(*text, '\n')) {
			line = Reader::Trim(line);
			std::string low = line;
			for (auto& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
			if (low.rfind("slanguage", 0) != 0) continue;
			const auto eq = line.find('=');
			if (eq == std::string::npos) continue;
			std::string v = Reader::Trim(line.substr(eq + 1));
			for (auto& c : v) c = char(std::tolower(static_cast<unsigned char>(c)));
			if (!v.empty() && v.size() <= 8) return v;
		}
		return {};
	}

	class PhoneHost : public Reader::Host
	{
	public:
		void SetPage(const std::string& a_json) override
		{
			if (g_api->SetPage(g_app, a_json.c_str()) != 0) REX::WARN("the phone refused a page (see PhoneTest.log)");
		}

		void SetImage(const std::string& a_name, const Reader::Image* a_image) override
		{
			if (a_image && !a_image->Empty()) g_api->SetImage(g_app, a_name.c_str(), a_image->rgba.data(), a_image->w, a_image->h);
			else g_api->SetImage(g_app, a_name.c_str(), nullptr, 0, 0);
		}

		bool StoreGet(const std::string& a_key, std::string& a_value) override
		{
			std::string buf(4096, '\0');
			int32_t     n = g_api->StoreGet(g_app, STARPHONE_STORE_GLOBAL, a_key.c_str(), buf.data(), uint32_t(buf.size()));
			if (n < 0) return false;
			if (std::size_t(n) >= buf.size()) {
				buf.assign(std::size_t(n) + 1, '\0');
				n = g_api->StoreGet(g_app, STARPHONE_STORE_GLOBAL, a_key.c_str(), buf.data(), uint32_t(buf.size()));
				if (n < 0) return false;
			}
			a_value.assign(buf.c_str());
			return true;
		}

		void StoreSet(const std::string& a_key, const std::string* a_value) override
		{
			g_api->StoreSet(g_app, STARPHONE_STORE_GLOBAL, a_key.c_str(), a_value ? a_value->c_str() : nullptr);
		}

		void SetWidget(const std::string& a_text) override
		{
			if (HAS(SetWidget)) g_api->SetWidget(g_app, a_text.c_str());
		}

		void Fetch(const std::string& a_key, const std::string& a_tag) override
		{
			if (!HAS(Fetch)) {
				REX::WARN("fetch {}: this StarPhone version has no Fetch", a_key);
				return;
			}
			if (const int32_t r = g_api->Fetch(g_app, a_key.c_str(), a_tag.c_str()); r != 0) REX::WARN("fetch {}: the phone refused it ({})", a_key, r);
		}

		void Dialog(const std::string& a_tag, const std::string& a_title, const std::string& a_text, const std::string& a_b0, const std::string& a_b1) override
		{
			g_api->OpenDialog(g_app, a_tag.c_str(), a_title.c_str(), a_text.c_str(), a_b0.c_str(), a_b1.empty() ? nullptr : a_b1.c_str());
		}

		void Sound(const std::string& a_name) override { g_api->Sound(g_app, a_name.c_str()); }

		bool PreferGerman() override
		{
			if (HAS(LanguageCode)) {
				const char* code = g_api->LanguageCode();
				if (code && std::string_view(code) == "de") return true;
			}
			return (GetUserDefaultUILanguage() & 0x3FF) == 0x07;  // LANG_GERMAN
		}

		int64_t Now() override
		{
			return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
		}

		void Post(Reader::Job a_job) override { m_worker.Post(std::move(a_job)); }

		void Log(const std::string& a_text) override { REX::INFO("{}", a_text); }

		bool GameBook(const std::string& a_formId, Reader::GameBookSource& a_source) override
		{
			char*               end = nullptr;
			const unsigned long id = std::strtoul(a_formId.c_str(), &end, 16);
			if (a_formId.empty() || !end || *end || id == 0) return false;
			RawBook raw;
			if (!ReadRawBook(RE::TESForm::LookupByID(std::uint32_t(id)), &raw) || raw.type != kFormTypeBook) return false;
			std::string owner = raw.owner;
			if (!IsPluginName(owner)) owner = (id >> 24) == 0 ? "Starfield.esm" : std::string();
			if (owner.empty()) {
				REX::WARN("book {}: no plugin for its text", a_formId);
				return false;
			}
			a_source.plugin = owner;
			a_source.textId = raw.textId;
			REX::INFO("book {}: text in {} (id in memory {:08X})", a_formId, owner, raw.textId);
			return true;
		}


		bool PlayScene(uint32_t a_sceneId, bool a_start) override
		{
			g_askedScene.store(a_sceneId);
			g_sceneState.store(a_start ? -1 : 0);
			WatchLineEnds();
			if (a_start) {
				// still paused from a stop: ended first, then from the start again
				if (g_stopPending.exchange(0) == a_sceneId) CallScene(a_sceneId, "Stop", {}, true);
				return CallScene(a_sceneId, "Start", {}, true);
			}
			const auto before = g_stopPending.exchange(0);
			if (before && before != a_sceneId) CallScene(before, "Stop", {}, true);
			g_pausedAt.store(SteadyMs());
			// nothing spoken right now (between two lines): no line to wait for, stop at once
			if (!g_subShowing.load()) {
				REX::INFO("scene {:08X}: no line on the screen, stopping it at once", a_sceneId);
				return CallScene(a_sceneId, "Stop", {}, true);
			}
			REX::INFO("scene {:08X}: pausing, the line on the screen began {} ms ago", a_sceneId, SteadyMs() - g_subShownAt.load());
			g_stopPending.store(a_sceneId);
			std::thread([a_sceneId]() {
				// a subtitle that went right at the pause is caught here; at the latest after 20 s
				for (int i = 0; i < 80 && g_stopPending.load() == a_sceneId; ++i) {
					std::this_thread::sleep_for(std::chrono::milliseconds(250));
					if (g_stopPending.load() == a_sceneId && !g_subShowing.load()) StopPaused("no subtitle left");
				}
				if (g_stopPending.load() == a_sceneId) StopPaused("after 20 s");
			}).detach();
			return CallScene(a_sceneId, "Pause", {}, true, 1);
		}

		int SceneState(uint32_t a_sceneId) override
		{
			if (g_askedScene.load() != a_sceneId) {
				g_askedScene.store(a_sceneId);
				g_sceneState.store(-1);
			}
			// ask again at most twice a second; the answer comes on the VM's thread
			const auto now = SteadyMs();
			if (now - g_sceneAskedAt.load() >= 500) {
				g_sceneAskedAt.store(now);
				RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback(new IsPlayingCallback(a_sceneId));
				CallScene(a_sceneId, "IsPlaying", callback, false);
			}
			return g_sceneState.load();
		}

		void SetTimer(const std::string& a_tag, int a_ms) override
		{
			if (HAS(SetTimer)) g_api->SetTimer(g_app, a_tag.c_str(), uint32_t(std::max(0, a_ms)), 1);
		}

		int64_t NowMs() override { return SteadyMs(); }

		void Action(const std::string& a_action, const std::string& a_args, const std::string& a_tag) override
		{
			if (!HAS(Action)) return;
			if (const int32_t r = g_api->Action(g_app, a_action.c_str(), a_args.c_str(), a_tag.c_str()); r != 0) REX::WARN("action {}: the phone refused it ({})", a_action, r);
		}

		int PhoneOut() override
		{
			if (!HAS(GetState)) return -1;
			StarPhoneState st{};
			st.size = sizeof(st);
			if (g_api->GetState(&st) != 0) return -1;
			return st.phone_out ? 1 : 0;
		}

		void Subscribe(const std::string& a_topic) override
		{
			if (!HAS(Subscribe)) return;
			if (g_api->Subscribe(g_app, a_topic.c_str(), 1) != 0) REX::WARN("the phone does not know the topic {}", a_topic);
		}

		std::string GameDataDir() override { return Absolute("Data"); }

		std::string GameLanguage() override
		{
			if (m_language.empty()) {
				std::string lang = IniLanguage(std::filesystem::path("Starfield.ini"));
				if (const char* home = std::getenv("USERPROFILE")) {
					const auto custom = IniLanguage(std::filesystem::path(home) / "Documents" / "My Games" / "Starfield" / "StarfieldCustom.ini");
					if (!custom.empty()) lang = custom;
				}
				m_language = lang.empty() ? "en" : lang;
				REX::INFO("game text language: {}", m_language);
			}
			return m_language;
		}

		std::string PlayerName() override
		{
			char buf[256] = {};
			return g_api->Query("name", buf, sizeof(buf)) > 0 ? std::string(buf) : std::string();
		}

		// The canvas page fills the phone's screen under the status bar. Its size follows PhoneTest.ini the way the
		// phone works it out (Ui::Render / StatusBar of StarPhone Pro Max): the 756 x 1332 texture, screen_rotate,
		// screen_aspect (visible height / width) and screen_inset_*. The phone reads the file on every open, so do we.
		void CanvasSize(int& a_w, int& a_h) override
		{
			int   rotate = 0;
			float aspect = 1.0f, inset[4] = { 0, 0, 0, 0 };  // left, top, right, bottom
			if (const auto ini = Reader::ReadFile(std::filesystem::path(kPhoneIni), 1u << 20)) {
				static constexpr const char* kInsets[4] = { "screen_inset_left=", "screen_inset_top=", "screen_inset_right=", "screen_inset_bottom=" };
				for (auto line : Reader::Split(*ini, '\n')) {
					line = Reader::Trim(line);
					if (line.rfind("screen_rotate=", 0) == 0) rotate = std::atoi(line.c_str() + 14);
					else if (line.rfind("screen_aspect=", 0) == 0) aspect = float(std::atof(line.c_str() + 14));
					for (int k = 0; k < 4; ++k) {
						const std::size_t n = std::strlen(kInsets[k]);
						if (line.rfind(kInsets[k], 0) == 0) inset[k] = std::clamp(float(std::atof(line.c_str() + n)), 0.0f, 0.45f);
					}
				}
			}
			aspect = std::clamp(aspect, 0.2f, 5.0f);
			rotate = ((rotate % 360) + 360) % 360 / 90 * 90;
			const bool sideways = rotate == 90 || rotate == 270;
			const int  cw = sideways ? 1332 : 756;
			const int  ch = std::max(16, int(std::lround(float(cw) * aspect)));
			const int  ix = std::clamp(int(float(cw) * inset[0]), 0, cw - 16), iy = std::clamp(int(float(ch) * inset[1]), 0, ch - 16);
			const int  iw = std::max(16, cw - ix - int(float(cw) * inset[2])), ih = std::max(16, ch - iy - int(float(ch) * inset[3]));
			// the status bar: y = H * 0.018, text f = max(14, H * 0.04), its rule at y + f * 1.45, content from rule + 1
			const float H = float(ih);
			const int   statusBottom = int(H * 0.018f) + int(std::max(14.0f, H * 0.04f) * 1.45f) + 1;
			a_w = iw;
			a_h = std::max(16, ih - statusBottom);
			if (a_w != m_loggedW || a_h != m_loggedH) {
				m_loggedW = a_w, m_loggedH = a_h;
				REX::INFO("tile view: canvas {} x {} (rotate {}, aspect {:.3f})", a_w, a_h, rotate, aspect);
			}
		}

	private:
		Worker      m_worker;
		std::string m_language;
		int    m_loggedW = 0, m_loggedH = 0;
	};

	PhoneHost*   g_host = nullptr;
	Reader::App* g_reader = nullptr;

	int32_t OnEvent(void*, const StarPhoneEvent* a_ev)
	{
		if (!a_ev || !g_reader) return 0;
		Reader::Event ev;
		ev.type = int(a_ev->type);
		ev.target = a_ev->target ? a_ev->target : "";
		ev.key = a_ev->key;
		ev.value = a_ev->value;
		// an older phone sends a shorter event (no text)
		if (a_ev->size >= offsetof(StarPhoneEvent, text) + sizeof(const char*) && a_ev->text) ev.text = a_ev->text;
		std::lock_guard lk(g_lock);
		return g_reader->OnEvent(ev);
	}

	std::string Absolute(const char* a_relative)
	{
		std::error_code ec;
		const auto      p = std::filesystem::absolute(std::filesystem::path(a_relative), ec);
		return Reader::Utf8(ec ? std::filesystem::path(a_relative) : p);
	}

	void OnMessage(SFSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg || a_msg->type != SFSE::MessagingInterface::kPostLoad) return;
		const auto phone = REX::W32::GetModuleHandleW(L"PhoneTest.dll");
		const auto get = phone ? reinterpret_cast<StarPhone_GetAPI_t>(REX::W32::GetProcAddress(phone, "StarPhone_GetAPI")) : nullptr;
		g_api = get ? get(STARPHONE_API_VERSION) : nullptr;
		if (!g_api || !HAS(Query)) {
			REX::WARN("StarPhone Pro Max not found (or too old): no reader app");
			g_api = nullptr;
			return;
		}
		if (!HAS(Fetch)) REX::WARN("this StarPhone version has no Fetch: books from the inventory are off");

		const auto       books = Absolute(kBooksDir);
		StarPhoneAppDesc d{};
		d.size = sizeof(d);
		d.id = Reader::kAppId;
		d.name_zh = "电子书";
		d.name_en = "eBooks";
		d.icon = 0xE82D;  // Dictionary (Segoe Fluent Icons): an open book
		d.drain = 0.08f;  // a reading screen: a little less than video, more than a clock
		d.dir = books.c_str();
		d.on_event = OnEvent;
		d.flags = STARPHONE_APP_HAS_SETTINGS;
		g_app = g_api->RegisterApp(&d);
		if (g_app < 0) {
			REX::ERROR("the phone did not add the app (too many apps?)");
			return;
		}
		REX::INFO("registered with the phone as app {}; books in {}", g_app, books);

		g_host = new PhoneHost();  // lives as long as the game
		std::lock_guard lk(g_lock);
		g_reader = new Reader::App(*g_host, books, Absolute(kSolNetFile));
		g_reader->Start();
	}
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* a_sfse)
{
	SFSE::Init(a_sfse);
	if (const auto* msg = SFSE::GetMessagingInterface(); !msg || !msg->RegisterListener(OnMessage)) {
		REX::ERROR("could not register for SFSE messages");
	}
	return true;
}

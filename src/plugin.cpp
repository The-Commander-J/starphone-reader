// StarPhone Reader: the SFSE plugin. Gets the StarPhone Pro Max API (include/StarPhoneAPI.h), registers the app and
// connects the phone to the reader core (src/core/app.h).
//
// Threads: the phone calls OnEvent on the game thread (outside its own lock). Slow work runs on one worker thread
// (Worker); its results go into the app under g_lock, like the events, so the app sees one thread at a time.

#include "SFSE/SFSE.h"

#include "StarPhoneAPI.h"
#include "core/app.h"
#include "core/util.h"

#include <chrono>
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
			if (HAS(Fetch)) g_api->Fetch(g_app, a_key.c_str(), a_tag.c_str());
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

	private:
		Worker m_worker;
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

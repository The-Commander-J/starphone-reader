/*
 * StarPhoneAPI.h - add your own app to StarPhone Pro Max (PhoneTest.dll), version 1.
 *
 * Copy this header into your SFSE plugin. It is plain C: no CommonLibSF, no C++ runtime types cross the boundary.
 *
 * Getting the API
 *   After every SFSE plugin is loaded (SFSE message kPostLoad or later), ask PhoneTest.dll for its function table:
 *
 *     HMODULE phone = GetModuleHandleW(L"PhoneTest.dll");
 *     StarPhone_GetAPI_t get = phone ? (StarPhone_GetAPI_t)GetProcAddress(phone, "StarPhone_GetAPI") : NULL;
 *     const StarPhoneAPI* api = get ? get(STARPHONE_API_VERSION) : NULL;
 *
 *   NULL means the phone is not installed or is older than this header: run without the phone.
 *
 * Your app
 *   RegisterApp() puts a tile on the phone's home screen (after the built-in apps). When the player opens it, the
 *   phone shows the page you last gave with SetPage(). A page is JSON, the same block format as SolNet sites
 *   (Data\SFSE\Plugins\PhoneTest\web\*.json), so it looks like the rest of the phone:
 *
 *     {
 *       "id": "home",                      optional: a new id resets the scroll position and selection
 *       "title": { "zh": "你好", "en": "Hello" },   optional: the header (default: the app's name)
 *       "back": "go-home",                 optional: Back sends this link event instead of leaving the app
 *       "anim": "push",                    optional: "push" (deeper page) or "pop" (back): slides like the
 *                                          built-in apps when the page is on screen; default no animation
 *       "blocks": [
 *         { "h": "Heading" },
 *         { "p": "A paragraph that wraps." },
 *         { "kv": ["Label", "Value", 0.5] },          third item optional: a 0..1 bar
 *         { "link": "Play", "to": "play", "sub": "a dim second line" },
 *         { "slider": "Volume", "to": "vol:{n}", "sub": "{n} %", "min": 0, "max": 100, "start": 60 },
 *         { "note": "small dim text" },
 *         { "img": "C:\\path\\cover.png" },          absolute, or relative to StarPhoneAppDesc.dir
 *                                                     (never a network path: \\\\server\\share is refused)
 *         { "img": "mem:map" },                       a picture you drew: SetImage(app, "map", ...)
 *         { "chart": [1, 4, 2, 8], "title": "caption" },
 *         { "toggle": "Alarm", "to": "alarm:{on}", "on": true, "sub": "a dim second line" },
 *         { "input": "Name", "to": "name", "value": "KRIS", "hint": "Type a name", "max": 24 },
 *         { "choice": ["Day", "Week", "Month"], "to": "range:{i}", "selected": 0, "label": "Range", "tabs": false },
 *         { "hr": true }
 *       ]
 *     }
 *
 *   Every text can be a string or { "zh": "...", "en": "...", "ru": "..." } (any LanguageCode() as a key); the phone
 *   shows the player's language, else English.
 *   Pictures are cached by path: write a changed picture under a new file name.
 *
 *   Controls (all selectable with Up / Down like links):
 *   - toggle: Enter flips the switch on screen at once and sends STARPHONE_EVENT_LINK with "to", {on} = 1 or 0.
 *   - input: Enter opens the phone's keyboard (A-Z, 0-9, space) with "value" typed in; Enter on its OK key shows the
 *     new text in the field and sends STARPHONE_EVENT_TEXT (target = "to", text = the text, value = 1).
 *   - choice: up to 6 options in a row; Left / Right pick one on screen, Enter sends STARPHONE_EVENT_LINK with "to",
 *     {i} = the option's index (0 = first). With "tabs": true, Left / Right send the link at once (page tabs).
 *   Your next SetPage() shows what it says, so put the new state in it ("on", "value", "selected").
 *
 * Keys
 *   While your page is on screen, every key first goes to you as STARPHONE_EVENT_KEY (with the selected link's "to"
 *   in target). Return 1 if you used it: the phone then does nothing else with it (and clicks). Return 0 and the
 *   phone does its default: Up / Down move between links, Left / Right change a slider, Enter on a link or slider
 *   sends STARPHONE_EVENT_LINK with its "to" ({n} replaced by the slider's number), Back sends the page's "back"
 *   target as a link event, or leaves the app. Holding Back always goes to the app's first page via the home screen.
 *   While the keyboard or a dialog is open, keys go to it, not to you. Return values of other events are ignored.
 *
 * More blocks and page options
 *     { "link": "Notes", "to": "notes", "icon": "E70B" }          icon code point left of the text
 *     { "link": "Photo", "to": "p1", "thumb": "mem:p1" }           small picture left of the text
 *     { "p": "Long text", "size": "l" }                           also on "note": "s", "m", "l", "xl" or 0.7 .. 1.6
 *     { "ring": 0.62, "title": "Survey", "sub": "62 of 100 scanned" }
 *     { "map": [[0.2, 0.3, "You"], [0.7, 0.6, "Outpost"]], "title": "Area", "img": "map.png" }   x, y 0..1
 *     Page { "canvas": "mem:screen" }: the whole page is your picture (SetImage); no blocks needed. Every key comes
 *     to you as STARPHONE_EVENT_KEY; Back without a used key leaves the app (or sends "back"). Redraw it with
 *     SetImage under the same name: small pictures, and only when something changed, keep the game smooth.
 *   SolNet pages can link into an app: "to": "app:<app id>/<path>" opens it with STARPHONE_EVENT_OPEN target <path>.
 *
 * More
 *   - OpenKeyboard / OpenDialog: the phone's keyboard or a dialog over your page (while it is on screen). The answer
 *     comes as STARPHONE_EVENT_TEXT / STARPHONE_EVENT_DIALOG with your tag as target.
 *   - SetTimer: STARPHONE_EVENT_TIMER with your tag as target, once or repeated, also while the phone is put away.
 *   - Query: game data ("name", "level", "credits", "system", "planet", "place", "date", "game_hours", "gps", "lat",
 *     "lon", "location_id", "sneaking", "weapon_drawn"), refreshed about once a second.
 *   - StoreSet / StoreGet: small saved values (text) per app, for every character or for the current one.
 *   - Sound / Vibrate: only if the player has the phone's sound / vibration on.
 *   - Fetch (STARPHONE_EVENT_FETCH answers, JSON; built only when asked, cached about a second, so ask when you
 *     show a page, not every frame): "character", "ship", "location", "planet" (rows of label / value), "quests",
 *     "quest:<id>" (objectives), "crew", "outposts", "nearby" / "nearby:<metres>" (people around, as the scanner),
 *     "bank" (credits, totals), "ledger:<page>" (30 transactions a page), "photos", "inventory" /
 *     "inventory:<BOOK|MISC|WEAP|ARMO|AMMO|ALCH|KEYM>", "book:<form id>" ({ "pages": [...] }, the game's text in its
 *     language with markup removed; books of mods without string files cannot be read).
 *   - Action (STARPHONE_EVENT_ACTION answers; args JSON): "track_quest" { "id", "on" }, "open_app" { "id", "path" },
 *     "open_camera", "message" { "title", "text" }, and sensitive ones the player allows once per app (a dialog
 *     while your page is shown; Settings > App settings > App permissions to undo): "call_companion" { "id" },
 *     "pay" { "amount" } (+ gives, - takes credits), "give_item" / "take_item" { "id", "count" }. Returns -2 when
 *     not allowed (denied, or it cannot ask now: show your page first).
 *   - Subscribe topics (STARPHONE_EVENT_TOPIC): "quest_update", "level_up", "location_change", "weapon_drawn",
 *     "item_added", "photo_taken", "credits_change". Checked only while someone subscribes.
 *   - Send: a text to another app by its id (STARPHONE_EVENT_MESSAGE). SetName: your tile name in a language code
 *     beyond name_zh / name_en ("ru"). SetWidget: one short line on the home screen under the date. PlayFile: a .wav
 *     (relative to dir), with the player's key sound setting.
 *   - flags STARPHONE_APP_HAS_SETTINGS: your app is listed in Settings > App settings; picking it opens your app
 *     with STARPHONE_EVENT_OPEN target "settings" (show your settings page).
 *
 * Papyrus (no SFSE plugin needed)
 *   Script mods can add an app through Debug.ExecuteConsole("starphone ...") and get events in a global function.
 *   See plugin/examples/papyrus/StarPhoneExample.psc.
 *
 * Threads
 *   Every function may be called from any thread. Your on_event callback runs on the game's main thread (the SFSE
 *   task that drives the phone) and must return quickly: do network or disk work on your own thread, then call
 *   SetPage() from there. A crash inside on_event is caught: the phone logs it and sends that app no more events.
 *
 * Stability
 *   This is version 1. Later versions only add functions at the end of StarPhoneAPI and fields at the end of the
 *   structs (that is what the size fields are for); a plugin built against version 1 keeps working.
 */
#ifndef STARPHONE_API_H
#define STARPHONE_API_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STARPHONE_API_VERSION 1

/* event types */
#define STARPHONE_EVENT_OPEN     1 /* your page is now on screen (the player opened the app, or took the phone out on it); target =
                                      "" or the path it was opened on ("settings", an "app:" link, open_app) */
#define STARPHONE_EVENT_CLOSE    2 /* your page left the screen (Back, another app, or the phone was put away) */
#define STARPHONE_EVENT_LINK     3 /* Enter on a link or slider, or Back with a page "back": target = its "to" */
#define STARPHONE_EVENT_KEY      4 /* a key while your page is shown: key = STARPHONE_KEY_*; return 1 if used */
#define STARPHONE_EVENT_LANGUAGE 5 /* to every app: the UI language changed, value = 1 Chinese / 2 any other (LanguageCode) */
#define STARPHONE_EVENT_PHONE    6 /* to every app: value = 1 the phone was taken out, 0 put away */
#define STARPHONE_EVENT_TEXT     7 /* keyboard closed: target = your tag (or the input block's "to"), text = the text;
                                      value = 1 entered (text may be ""), 0 cancelled with Back */
#define STARPHONE_EVENT_DIALOG   8 /* dialog closed: target = your tag, value = 0 first button, 1 second, -1 Back */
#define STARPHONE_EVENT_TIMER    9 /* a timer: target = your tag */
#define STARPHONE_EVENT_FETCH   10 /* answer to Fetch: target = your tag, value = 1 ok (text = JSON) / 0 failed (text = why) */
#define STARPHONE_EVENT_ACTION  11 /* answer to Action: target = your tag, value = 1 done (text = JSON) / 0 not (text = why) */
#define STARPHONE_EVENT_TOPIC   12 /* a topic you subscribed to: target = the topic, text = its data (JSON) */
#define STARPHONE_EVENT_MESSAGE 13 /* another app's Send: target = its id, text = what it sent */

/* StarPhoneAppDesc.flags */
#define STARPHONE_APP_HAS_SETTINGS 1 /* listed in Settings > App settings (opens with STARPHONE_EVENT_OPEN target "settings") */

/* StoreSet / StoreGet scopes */
#define STARPHONE_STORE_GLOBAL    0 /* for every character */
#define STARPHONE_STORE_CHARACTER 1 /* for the character being played (fails while none is loaded) */

/* keys (keyboard arrows / Enter / Backspace and the controller's D-pad / A / B) */
#define STARPHONE_KEY_UP    1
#define STARPHONE_KEY_DOWN  2
#define STARPHONE_KEY_LEFT  3
#define STARPHONE_KEY_RIGHT 4
#define STARPHONE_KEY_ENTER 5
#define STARPHONE_KEY_BACK  6

typedef struct StarPhoneEvent
{
	uint32_t    size;   /* sizeof(StarPhoneEvent) of the phone that sent it */
	uint32_t    type;   /* STARPHONE_EVENT_* */
	int32_t     app;    /* the handle RegisterApp returned */
	const char* target; /* UTF-8; "" when the event has none. Valid only during the callback */
	int32_t     key;    /* STARPHONE_EVENT_KEY: STARPHONE_KEY_*; else 0 */
	int32_t     value;  /* STARPHONE_EVENT_LANGUAGE / _PHONE / _TEXT / _DIALOG: see above; else 0 */
	const char* text;   /* STARPHONE_EVENT_TEXT: the text typed (UTF-8); else "". Valid only during the callback */
} StarPhoneEvent;

/* return 1 to say "used" for STARPHONE_EVENT_KEY; 0 otherwise */
typedef int32_t (*StarPhoneEventFn)(void* user, const StarPhoneEvent* event);

typedef struct StarPhoneAppDesc
{
	uint32_t         size;    /* sizeof(StarPhoneAppDesc) */
	const char*      id;      /* unique, ASCII, e.g. "author.music": registering the same id again updates that app */
	const char*      name_zh; /* tile label in Chinese (UTF-8); also the name in the battery usage list */
	const char*      name_en; /* tile label in English; NULL = name_zh */
	uint32_t         icon;    /* Segoe Fluent Icons / MDL2 code point, e.g. 0xE8D6 (Audio); 0 = first letter of the name */
	float            drain;   /* battery use while shown, on top of the screen (screen at full brightness = 1);
	                             0.05 .. 1, 0 = 0.1 */
	const char*      dir;     /* folder for relative "img" paths (UTF-8); NULL = none */
	StarPhoneEventFn on_event;
	void*            user;    /* passed back to on_event */
	uint32_t         flags;   /* STARPHONE_APP_* */
} StarPhoneAppDesc;

/* the phone's state, from GetState */
typedef struct StarPhoneState
{
	uint32_t size;       /* set it to sizeof(StarPhoneState) before the call */
	int32_t  battery;    /* 0..100 percent (0 = empty: the phone shows only its Charge page) */
	int32_t  can_charge; /* 1 at an outpost, aboard the home ship or in a player house */
	int32_t  signal;     /* SolNet bars 0..4, -1 not measured yet */
	int32_t  language;   /* 1 Chinese, 2 any other language (LanguageCode) */
	int32_t  phone_out;  /* 1 while the phone is in the player's hand */
	int32_t  shown_app;  /* handle of the external app on screen, -1 none */
} StarPhoneState;

typedef struct StarPhoneAPI
{
	uint32_t version; /* STARPHONE_API_VERSION of the phone (>= the one you asked for) */
	uint32_t size;    /* sizeof(StarPhoneAPI) of the phone */

	/* Add (or update, same id) an app tile. Returns the app handle, or -1 (bad desc, or too many apps). The strings
	   are copied. */
	int32_t (*RegisterApp)(const StarPhoneAppDesc* desc);

	/* Replace the app's page (JSON, UTF-8, see above). Returns 0 on success, -1 if the handle is unknown or the JSON
	   does not parse (the old page stays; the reason is written to PhoneTest.log). */
	int32_t (*SetPage)(int32_t app, const char* page_json);

	/* Put a message in the phone's Messages app (with a banner while the phone is out). NULL title = app name. */
	void (*Notify)(int32_t app, const char* title_utf8, const char* text_utf8);

	/* The phone's UI language now: 1 Chinese, 2 any other language (LanguageCode tells which). */
	int32_t (*Language)(void);

	/* 1 while this app's page is on screen and the phone is out, else 0. */
	int32_t (*IsShown)(int32_t app);

	/* Number in a red badge on the app's tile (like unread messages); 0 hides it. Shown up to 99. */
	void (*SetBadge)(int32_t app, int32_t count);

	/* Fill *state (set state->size first; fields past it are not written). Returns 0, or -1 if state is NULL. */
	int32_t (*GetState)(StarPhoneState* state);

	/* The phone's keyboard over your page (A-Z, 0-9, space): hint shows while it is empty, text is already typed (NULL
	   = none), max_len 1..256 (0 = 64). Answer: STARPHONE_EVENT_TEXT with target = tag. Returns 0, or -1 if your page is
	   not on screen. */
	int32_t (*OpenKeyboard)(int32_t app, const char* tag, const char* hint, const char* text, int32_t max_len);

	/* A dialog over your page: title, text and one or two buttons (button0 NULL = "OK", button1 NULL = one button).
	   Answer: STARPHONE_EVENT_DIALOG with target = tag. Returns 0, or -1 if your page is not on screen. */
	int32_t (*OpenDialog)(int32_t app, const char* tag, const char* title, const char* text, const char* button0, const char* button1);

	/* STARPHONE_EVENT_TIMER with target = tag after ms milliseconds (at least 50), again every ms if repeat != 0. The same
	   tag replaces the timer; ms 0 stops it. At most 16 timers per app. Returns 0, or -1. */
	int32_t (*SetTimer)(int32_t app, const char* tag, uint32_t ms, int32_t repeat);

	/* A picture you drew, shown by { "img": "mem:<name>" }: w x h pixels (at most 2048 x 2048) of RGBA, 8 bits each,
	   rows top to bottom; copied. Drawn smaller if it does not fit the page. rgba NULL removes it. Returns 0, or -1. */
	int32_t (*SetImage)(int32_t app, const char* name, const uint8_t* rgba, int32_t w, int32_t h);

	/* A sound (named Sound, not PlaySound: windows.h defines PlaySound as a macro): "move", "ok", "back" (the phone's button sounds) or a game UI sound event name ("UIMenuGeneralOK"). */
	void (*Sound)(int32_t app, const char* name);

	/* Controller rumble: strength 0..1, seconds 0..2. */
	void (*Vibrate)(int32_t app, float strength, float seconds);

	/* Save value (UTF-8, at most 64 KB; NULL removes the key) under key (at most 128 bytes) in scope
	   STARPHONE_STORE_*. Written to disk at once. Returns 0, or -1. */
	int32_t (*StoreSet)(int32_t app, int32_t scope, const char* key, const char* value);

	/* Read a saved value into buf (size bytes, always 0-terminated, cut if too small). Returns the value's full length
	   in bytes, or -1 if there is none. */
	int32_t (*StoreGet)(int32_t app, int32_t scope, const char* key, char* buf, uint32_t size);

	/* Game data by key (see "More" above) into buf (size bytes, always 0-terminated, cut if too small). Returns the
	   full length in bytes, or -1 for an unknown key or before the game has given it. */
	int32_t (*Query)(const char* key, char* buf, uint32_t size);

	/* The phone's UI language now as a code: "zhhans", "en", or a language file's name ("ru"). Check size first:
	   phones before this field have a smaller sizeof(StarPhoneAPI). */
	const char* (*LanguageCode)(void);

	/* --- added later in version 1: check size >= offsetof(StarPhoneAPI, <function>) + sizeof(void*) first --- */

	/* Game data by key (see "More"), answered by STARPHONE_EVENT_FETCH with target = tag. Returns 0 if asked, -1 for an
	   unknown key or app. */
	int32_t (*Fetch)(int32_t app, const char* key, const char* tag);

	/* Ask the phone to act (see "More"); args_json may be NULL. Answer: STARPHONE_EVENT_ACTION with target = tag.
	   Returns 0 if started (or the player is being asked), -1 unknown action, -2 not allowed. */
	int32_t (*Action)(int32_t app, const char* action, const char* args_json, const char* tag);

	/* on = 1 start, 0 stop STARPHONE_EVENT_TOPIC for a topic. Returns 0, or -1 for an unknown topic. */
	int32_t (*Subscribe)(int32_t app, const char* topic, int32_t on);

	/* STARPHONE_EVENT_MESSAGE to the app registered as to_app_id (text at most 64 KB). Returns 0, or -1 if there is
	   no such app. */
	int32_t (*Send)(int32_t app, const char* to_app_id, const char* text);

	/* Your tile name in another UI language (LanguageCode, e.g. "ru"); NULL or "" removes it. Returns 0 or -1. */
	int32_t (*SetName)(int32_t app, const char* language_code, const char* name);

	/* A short line on the home screen under the date (shown "<your name> · <text>"); NULL or "" removes it. Several
	   apps' lines take turns. Returns 0 or -1. */
	int32_t (*SetWidget)(int32_t app, const char* text);

	/* Play a .wav file (absolute, or relative to your dir; not a network path); one at a time. Returns 0, or -1 if the
	   file is missing or the path is refused. */
	int32_t (*PlayFile)(int32_t app, const char* path);
} StarPhoneAPI;

/* exported by PhoneTest.dll; returns NULL if a_version is newer than the phone */
typedef const StarPhoneAPI* (*StarPhone_GetAPI_t)(uint32_t version);

#ifdef __cplusplus
}
#endif

#endif /* STARPHONE_API_H */

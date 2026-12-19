// HelmetKey 0.1.0 - a ViceHook plugin: one numpad key switches the game's own Settings > Gameplay >
// "Auto Equip Helmet" on and off, without going into the menu.
//
// On a key press (Numpad 9 unless HelmetKey.ini says otherwise):
//   1. the setting flips: the byte the game's vehicle code reads when the player gets on or off a bike;
//   2. while the player sits on a bike, the helmet also goes on (On) or comes off (Off) at once, through the same
//      game code the vehicle code runs when the player gets on or off with the setting on: the game's own check
//      whether the helmet may change now, then the game's own helmet routine for that vehicle (a car has no helmet,
//      so nothing happens there). A helmet that is on already is left on; with none on, nothing is taken off;
//   3. "Auto Equip Helmet: On/Off" on screen; HelmetKey.log says what happened and whether the helmet came or went;
//   4. two seconds after the last press the game is asked to save its settings, with the same call it makes when the
//      Settings menu is left, so the choice is still there after a restart.
//
// No hooks, no patches, no threads, no network, no processes, no registry. Files: HelmetKey.ini (read) and
// HelmetKey.log (written), both beside the .asi. hk_game.cpp says where every game address comes from.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "hk_core.h"
#include "hk_game.h"

namespace {

constexpr char kVersion[] = "0.1.0";
constexpr DWORD kIdleMs = 50;           // how often the script looks whether something is to do
constexpr int kReadBackMs = 3000;       // how long the log waits to see the helmet come or go
constexpr int kReadBackStepMs = 100;
constexpr int kPendingFrames = 10;      // a change from the Settings menu waiting to be applied: frames to wait
constexpr int kSaveDelayMs = 2000;      // the save request, this long after the last press
constexpr int kSaveRetryMs = 1000;      // when the moment was not right
constexpr int kSaveTries = 120;         // (about two minutes) then the game's own next settings save takes it along
constexpr int kSaveCheckMs = 3000;      // how long the log waits to see the game's save
constexpr DWORD kMaxLogBytes = 256 * 1024;
constexpr char kOffMessage[] = "HelmetKey is off: see HelmetKey.log";

// ---- ViceHook's exports (sdk/inc/main.h of ViceHook 0.19.0, MIT), looked up by name: a missing one is found here,
// with a log line, instead of the plugin failing to load.
using KeyboardHandler = void (*)(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended, BOOL isWithAlt, BOOL wasDownBefore,
                                 BOOL isUpNow);
struct ViceHook {
    void (*scriptRegister)(HMODULE, void (*)());
    void (*scriptUnregister)(HMODULE);
    void (*scriptWait)(DWORD);
    void (*nativeInit)(uint64_t);
    void (*nativePush64)(uint64_t);
    uint64_t* (*nativeCall)();
    BOOL (*nativeExists)(uint64_t);
    void (*keyboardHandlerRegister)(KeyboardHandler);
    void (*keyboardHandlerUnregister)(KeyboardHandler);
    void (*showNotification)(const char*);
    uint32_t (*getGameVersion)();
    uint32_t (*getHookVersion)();
    void* (*getGameBase)();
    BOOL (*gameInView)();      // since ViceHook 0.9.1; without it the plugin asks Windows itself
    int (*autosaveRunning)();  // since ViceHook 0.9.1; without it the saving check is skipped (logged)
};
ViceHook vh{};
bool g_bound = false;

HMODULE g_module = nullptr;
wchar_t g_iniPath[1024], g_logPath[1024];
HANDLE g_log = INVALID_HANDLE_VALUE;

hk::Config g_cfg;
hk::NativeApi g_natives;
uintptr_t g_base = 0;
bool g_off = false;            // switched off for this session (the log says why)
volatile LONG g_ready = 0;     // the script's first run is done: keys count from then on
volatile LONG g_pending = 0;   // a key press, set by the key handler, taken by the script
uint64_t g_clock = 0;          // milliseconds, counted from the plugin's own waits
uint64_t g_saveAt = 0;         // when to ask the game to save (0: nothing to save)
int g_saveTries = 0, g_saveValue = -1;

// ---- Log and message.

void logLine(const char* text) {
    if (g_log == INVALID_HANDLE_VALUE) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    char line[900];
    const int n = snprintf(line, sizeof(line), "[%02u-%02u %02u:%02u:%02u.%03u] %.850s\r\n", t.wMonth, t.wDay, t.wHour, t.wMinute,
                           t.wSecond, t.wMilliseconds, text);
    if (n <= 0 || n >= int(sizeof(line))) return;
    DWORD written = 0;
    WriteFile(g_log, line, DWORD(n), &written, nullptr);
}
void logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void logf(const char* fmt, ...) {
    char text[800];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    logLine(text);
}
// The short on-screen message (and the same text in the log).
void say(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void say(const char* fmt, ...) {
    char text[200];
    va_list args;
    va_start(args, fmt);
    vsnprintf(text, sizeof(text), fmt, args);
    va_end(args);
    logf("message: %s", text);
    if (g_cfg.messages && vh.showNotification) vh.showNotification(text);
}
// Off for the rest of the session. `announce`: on screen too (not at the game's start, where nobody pressed a key).
void switchOff(const char* why, bool announce = true) {
    if (g_off) return;
    g_off = true;
    g_saveAt = 0;
    logf("OFF for this session: %s. Nothing more is called in the game until it starts again.", why);
    if (announce) say("%s", kOffMessage);
}

void openLog() {
    if (g_log != INVALID_HANDLE_VALUE) return;
    WIN32_FILE_ATTRIBUTE_DATA info{};
    const bool big = GetFileAttributesExW(g_logPath, GetFileExInfoStandard, &info) &&
                     (info.nFileSizeHigh || info.nFileSizeLow > kMaxLogBytes);
    g_log = CreateFileW(g_logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, big ? CREATE_ALWAYS : OPEN_ALWAYS,
                        FILE_ATTRIBUTE_NORMAL, nullptr);
}

// HelmetKey.ini and HelmetKey.log beside the .asi (ViceHook answers GetModuleFileNameW with the mods folder).
bool makePaths() {
    wchar_t path[1024];
    const DWORD n = GetModuleFileNameW(g_module, path, 1024);
    if (!n || n >= 1000) return false;
    wchar_t* dot = wcsrchr(path, L'.');
    const wchar_t* slash = wcsrchr(path, L'\\');
    if (!dot || (slash && dot < slash)) return false;
    *dot = 0;
    _snwprintf(g_iniPath, 1024, L"%ls.ini", path);
    _snwprintf(g_logPath, 1024, L"%ls.log", path);
    g_iniPath[1023] = g_logPath[1023] = 0;
    return true;
}

void readIni() {
    static char text[16 * 1024];
    DWORD got = 0;
    bool read = false;
    HANDLE f = CreateFileW(g_iniPath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        read = ReadFile(f, text, sizeof(text), &got, nullptr) != 0;
        CloseHandle(f);
    }
    if (read) hk::parseIni(text, got, g_cfg);
    else hk::setDefaults(g_cfg);
    char key[16];
    logf("%s: toggle = %s, apply_now %s, messages %s, save %s", read ? "HelmetKey.ini read" : "no HelmetKey.ini: built-in settings",
         hk::vkName(g_cfg.vkToggle, key, sizeof(key)), g_cfg.applyNow ? "on" : "off", g_cfg.messages ? "on" : "off",
         g_cfg.save ? "on" : "off");
    for (int i = 0; i < g_cfg.warnings; ++i) logf("HelmetKey.ini: %s", g_cfg.warning[i]);
    if (const char* note = hk::keyNote(g_cfg.vkToggle)) logf("note: %s: %s", key, note);
}

// ---- Waiting, and whether the moment is right.

void wait(DWORD ms) {
    vh.scriptWait(ms);
    g_clock += ms;
}
bool inFront() {
    if (vh.gameInView) return vh.gameInView() != FALSE;
    DWORD pid = 0;
    const HWND fg = GetForegroundWindow();
    GetWindowThreadProcessId(fg, &pid);
    return fg && pid == GetCurrentProcessId();
}
bool saving() { return vh.autosaveRunning && vh.autosaveRunning() == 1; }

// Null when everything is still as it was; else why not.
const char* interrupted(hk::Entity ped) {
    if (!inFront()) return "the game is not in front";
    if (saving()) return "the game is saving";
    hk::Entity now;
    const hk::Gate g = hk::checkPlayer(g_natives, &now);
    if (g != hk::Gate::Ok) return hk::gateText(g);
    if (now != ped) return "the player character changed";
    return nullptr;
}

// ---- The helmet, now.

enum class Applied { Nothing, Called, Kept, Refused, Fault };

struct Change {
    Applied what = Applied::Nothing;
    hk::Entity ped;
    int before = -1;  // a helmet on before: 1, 0, or below zero when the game's query could not tell
};

// While the player sits in a vehicle: the game's check, then the game's helmet routine (hk::changeHelmet).
Change applyNow(bool on) {
    Change c;
    if (!g_cfg.applyNow) return c;
    const hk::Gate g = hk::checkPlayer(g_natives, &c.ped);
    if (g != hk::Gate::Ok) {
        logf("helmet not changed now (%s): the game uses the setting the next time the player gets on or off", hk::gateText(g));
        return c;
    }
    if (!hk::sittingInVehicle(g_natives, c.ped)) {
        logLine("on foot (or getting on or off): the game uses the setting the next time the player gets on or off");
        return c;
    }
    c.before = hk::wearsHelmet(g_base, c.ped);
    if (c.before == hk::kFault) {
        switchOff("the game's category query faulted", false);
        c.what = Applied::Fault;
        return c;
    }
    if (on && c.before == 1) {
        logLine("sitting in a vehicle with a helmet on already: it is left as it is");
        c.what = Applied::Kept;
        return c;
    }
    if (!on && c.before == 0) {
        logLine("sitting in a vehicle with no helmet on: nothing to take off");
        c.what = Applied::Kept;
        return c;
    }
    int stage = 0;
    const int r = hk::changeHelmet(g_base, c.ped, on, &stage);
    if (r == hk::kFault) {
        char why[120];
        snprintf(why, sizeof(why), "%s faulted", hk::stageText(stage));
        switchOff(why, false);
        c.what = Applied::Fault;
        return c;
    }
    if (r == hk::kNotReady) {
        logf("sitting in a vehicle, but %s found none for the player: the helmet is left as it is", hk::stageText(stage));
        return c;
    }
    if (r == hk::kNo) {
        logf("the game's own helmet check says the helmet may not %s right now (a mission or scene rule): left as it is",
             on ? "go on" : "come off");
        c.what = Applied::Refused;
        return c;
    }
    logf("the game's helmet routine was asked to %s the vehicle's helmet (a helmet was %s before)", on ? "put on" : "take off",
         c.before == 1 ? "on" : c.before == 0 ? "not on" : "not known to be on");
    c.what = Applied::Called;
    return c;
}

// For the log only: did the helmet come or go? Stops early for a new key press.
void readBack(const Change& c, bool on) {
    const int want = on ? 1 : 0;
    int now = c.before, waited = 0;
    while (waited < kReadBackMs) {
        wait(kReadBackStepMs);
        waited += kReadBackStepMs;
        if (g_pending) {
            logLine("helmet read-back: stopped by the next key press");
            return;
        }
        if (const char* cut = interrupted(c.ped)) {
            logf("helmet read-back: stopped (%s)", cut);
            return;
        }
        now = hk::wearsHelmet(g_base, c.ped);
        if (now == hk::kFault) {
            switchOff("the game's category query faulted");
            return;
        }
        if (now == want) {
            logf("helmet %s after %.1f s: WORKED", on ? "on" : "off", waited / 1000.0);
            return;
        }
    }
    if (now < 0) logf("helmet read-back: the game's query could not tell (%d)", now);
    else if (on) logf("no helmet after %.1f s: this vehicle has no helmet of its own (cars don't), or the game did not put one on", kReadBackMs / 1000.0);
    else logf("the helmet is still on after %.1f s: the game did not take it off (a helmet put on by hand is not the vehicle's, and the vehicle code leaves it on)", kReadBackMs / 1000.0);
}

// ---- One key press.

void onPress() {
    if (g_off) {
        say("%s", kOffMessage);
        return;
    }
    if (!inFront()) return;
    if (saving()) {
        say("Auto Equip Helmet: not now (the game is saving)");
        return;
    }
    if (hk::loadingScreen(g_natives)) {
        say("Auto Equip Helmet: not now (loading)");
        return;
    }
    hk::SettingsState st;
    const char* why = nullptr;
    int r = hk::kNotReady;
    for (int frame = 0;; ++frame) {  // a change from the Settings menu is applied on the game's next update
        r = hk::settingsState(g_base, &st, &why);
        if (r != hk::kOk || !st.pendingApply || frame >= kPendingFrames) break;
        wait(0);
    }
    if (r == hk::kFault || r == hk::kNo) {
        logf("the game's settings are not as in build 1.0.2.1: %s", why);
        switchOff(r == hk::kFault ? "reading the game's settings faulted" : "the game's settings object is not as expected");
        return;
    }
    if (r == hk::kNotReady) {
        logf("key: %s", why);
        say("Auto Equip Helmet: not now (the game's settings aren't loaded yet)");
        return;
    }
    if (st.menuOpen) {
        say("Auto Equip Helmet: not now (the Settings menu is open)");
        return;
    }
    if (st.pendingApply) {
        logLine("key: a change from the Settings menu is still waiting to be applied");
        say("Auto Equip Helmet: not now (try again)");
        return;
    }
    const int want = st.value ? 0 : 1;
    r = hk::writeSetting(g_base, want, &why);
    if (r != hk::kOk) {
        logf("the setting could not be written: %s", why);
        switchOff("the setting could not be written");
        return;
    }
    char key[16];
    logf("key %s: Auto Equip Helmet %s -> %s", hk::vkName(g_cfg.vkToggle, key, sizeof(key)), st.value ? "On" : "Off", want ? "On" : "Off");
    const Change c = applyNow(want == 1);
    const char* extra = "";
    if (c.what == Applied::Refused) extra = want ? " (no helmet allowed right now)" : " (the helmet has to stay on right now)";
    else if (c.what == Applied::Fault) extra = " (HelmetKey is off now: see HelmetKey.log)";
    say("Auto Equip Helmet: %s%s", want ? "On" : "Off", extra);
    if (g_cfg.save && !g_off) {
        g_saveAt = g_clock + kSaveDelayMs;
        g_saveTries = 0;
        g_saveValue = want;
    }
    if (c.what == Applied::Called) readBack(c, want == 1);
}

// ---- The save request (the game's own RequestSave, as when the Settings menu is left).

void trySave() {
    hk::SettingsState st;
    const char* why = nullptr;
    int r = hk::settingsState(g_base, &st, &why);
    if (r == hk::kFault || r == hk::kNo) {
        logf("save: the game's settings are not as in build 1.0.2.1: %s", why);
        switchOff("the game's settings object is not as expected");
        return;
    }
    const char* notNow = r == hk::kNotReady ? why
                         : saving()         ? "the game is saving"
                         : hk::loadingScreen(g_natives) ? "loading"
                         : st.menuOpen      ? "the Settings menu is open"
                         : st.pendingApply  ? "a change from the Settings menu is waiting"
                         : st.busy          ? "a settings write is running, or the last one failed"
                                            : nullptr;
    if (!notNow) {  // only in plain play: no cutscene, switch, faded screen or downed player
        hk::Entity player;
        const hk::Gate gate = hk::checkPlayer(g_natives, &player);
        if (gate != hk::Gate::Ok) notNow = hk::gateText(gate);
    }
    if (r == hk::kOk && st.value != g_saveValue) {
        logf("save: the setting changed elsewhere since the key press (now %s): left to the game", st.value ? "On" : "Off");
        g_saveAt = 0;
        return;
    }
    if (notNow) {
        if (++g_saveTries >= kSaveTries) {
            logf("save: not asked for (%s, %d tries): the game takes the value along the next time it saves its settings, e.g. when "
                 "the Settings menu is left",
                 notNow, g_saveTries);
            g_saveAt = 0;
        } else {
            g_saveAt = g_clock + kSaveRetryMs;
        }
        return;
    }
    g_saveAt = 0;
    r = hk::requestSave(g_base, &why);
    if (r == hk::kFault) {
        switchOff("the game's settings save request faulted", false);
        return;
    }
    if (r != hk::kOk) {
        logf("save: not asked for (%s)", why);
        return;
    }
    logf("save: the game was asked to save its settings (Auto Equip Helmet %s)", g_saveValue ? "On" : "Off");
    // For the log: the game's next update clears its request flag, and its copy of the last saved settings takes the
    // value when that update saves them.
    int saved = -1, waited = 0;
    bool requested = true, writing = false, failed = false, seen = false;
    while (waited < kSaveCheckMs) {
        wait(kReadBackStepMs);
        waited += kReadBackStepMs;
        if (g_pending) {
            logLine("save: the check was stopped by the next key press");
            return;
        }
        if (hk::savedState(g_base, &saved, &requested, &writing, &failed, &why) != hk::kOk) {
            logf("save: the check stopped (%s)", why);
            return;
        }
        if (!requested && saved == g_saveValue) seen = true;
        if (seen && !writing) break;
    }
    if (!seen && requested) logf("save: after %.1f s the game has not taken up the request yet: it saves at its next update", kSaveCheckMs / 1000.0);
    else if (!seen) logf("save: after %.1f s the game's saved copy still says %d: not seen", kSaveCheckMs / 1000.0, saved);
    else if (writing) logf("save: the game took the value and is still writing after %.1f s", kSaveCheckMs / 1000.0);
    else if (failed) logLine("save: the game took the value, but reports that its settings write failed (profile storage)");
    else logf("save: WORKED: the game saved its settings with Auto Equip Helmet %s (%.1f s)", g_saveValue ? "On" : "Off", waited / 1000.0);
}

// ---- ViceHook's two callbacks.

// On the script thread, outside the script's fiber: no natives and no game calls here, only "my key went down".
void onKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (isUpNow || wasDownBefore || !g_ready) return;
    if (int(key) != g_cfg.vkToggle) return;
    InterlockedExchange(&g_pending, 1);
}

void init() {
    if (makePaths()) openLog();
    const uint32_t hook = vh.getHookVersion ? vh.getHookVersion() : 0;
    logf("---- HelmetKey %s (ViceHook %u.%u.%u) ----", kVersion, (hook >> 16) & 0xFF, (hook >> 8) & 0xFF, hook & 0xFF);
    readIni();
    g_natives.init = vh.nativeInit;
    g_natives.push = vh.nativePush64;
    g_natives.call = vh.nativeCall;
    g_natives.exists = vh.nativeExists;
    g_base = reinterpret_cast<uintptr_t>(vh.getGameBase());
    if (!vh.autosaveRunning) logLine("this ViceHook has no autosaveRunning(): the \"game is saving\" check is skipped");
    if (!hk::verifyGame(g_base, vh.getGameVersion(), g_natives, logLine)) {
        switchOff("this is not the game build the plugin was written for, or a routine or native is not where it should be", false);
        return;
    }
    int value = -1;
    const char* why = nullptr;
    const int r = hk::readSetting(g_base, &value, &why);
    char key[16];
    hk::vkName(g_cfg.vkToggle, key, sizeof(key));
    if (r == hk::kOk)
        logf("ready: game build 1.0.2.1, 13 pieces of code as expected, 9 natives bound. Auto Equip Helmet is %s now. Key: %s",
             value ? "On" : "Off", key);
    else if (r == hk::kNotReady)
        logf("ready: game build 1.0.2.1, 13 pieces of code as expected, 9 natives bound (%s: read at the first key press). Key: %s",
             why, key);
    else {
        logf("the game's settings are not as in build 1.0.2.1: %s", why);
        switchOff("the game's settings object is not as expected", false);
    }
}

void scriptMain() {
    init();
    InterlockedExchange(&g_ready, 1);
    for (;;) {
        if (InterlockedExchange(&g_pending, 0)) {
            onPress();
            continue;  // a key pressed while it worked is taken right away
        }
        if (g_saveAt && g_clock >= g_saveAt && !g_off) {
            trySave();
            continue;
        }
        wait(kIdleMs);
    }
}

template <typename T>
bool find(HMODULE dll, const char* name, T* out) {
    const FARPROC p = GetProcAddress(dll, name);
    static_assert(sizeof(*out) == sizeof(p), "a function pointer");
    memcpy(out, &p, sizeof(p));
    return p != nullptr;
}

bool bind() {
    const HMODULE dll = GetModuleHandleW(L"ViceHook.dll");
    if (!dll) return false;
    bool ok = true;
    ok = find(dll, "scriptRegister", &vh.scriptRegister) && ok;
    ok = find(dll, "scriptUnregister", &vh.scriptUnregister) && ok;
    ok = find(dll, "scriptWait", &vh.scriptWait) && ok;
    ok = find(dll, "nativeInit", &vh.nativeInit) && ok;
    ok = find(dll, "nativePush64", &vh.nativePush64) && ok;
    ok = find(dll, "nativeCall", &vh.nativeCall) && ok;
    ok = find(dll, "nativeExists", &vh.nativeExists) && ok;
    ok = find(dll, "keyboardHandlerRegister", &vh.keyboardHandlerRegister) && ok;
    ok = find(dll, "keyboardHandlerUnregister", &vh.keyboardHandlerUnregister) && ok;
    ok = find(dll, "showNotification", &vh.showNotification) && ok;
    ok = find(dll, "getGameVersion", &vh.getGameVersion) && ok;
    ok = find(dll, "getHookVersion", &vh.getHookVersion) && ok;
    ok = find(dll, "getGameBase", &vh.getGameBase) && ok;
    find(dll, "gameInView", &vh.gameInView);
    find(dll, "autosaveRunning", &vh.autosaveRunning);
    return ok;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID reserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = module;
        DisableThreadLibraryCalls(module);
        g_bound = bind();
        if (!g_bound) {  // not under ViceHook: loaded, and does nothing at all
            if (makePaths()) openLog();
            logLine("OFF: ViceHook.dll or one of its functions was not found. HelmetKey needs ViceHook (0.19.0 or later)");
            if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log), g_log = INVALID_HANDLE_VALUE;
            return TRUE;
        }
        vh.scriptRegister(module, scriptMain);
        vh.keyboardHandlerRegister(onKey);
    } else if (reason == DLL_PROCESS_DETACH) {
        if (reserved) return TRUE;  // the process is ending: nothing to tidy up
        if (g_bound) {
            vh.keyboardHandlerUnregister(onKey);
            vh.scriptUnregister(module);
        }
        if (g_log != INVALID_HANDLE_VALUE) CloseHandle(g_log), g_log = INVALID_HANDLE_VALUE;
    }
    return TRUE;
}

// HelmetKey - everything that touches the game: the build check, the setting, the game's own settings accessors,
// the five engine routines called directly (each behind a first-bytes check and an exception handler) and the
// natives. hk_game.cpp says where each address comes from.
#pragma once
#include <cstdint>

namespace hk {

// A script entity reference: two cells, as ViceHook's types.h (Entity).
struct Entity {
    uint64_t a = 0, b = 0;
    bool valid() const { return a != 0 || b != 0; }
    bool operator==(const Entity& o) const { return a == o.a && b == o.b; }
    bool operator!=(const Entity& o) const { return !(*this == o); }
};

// How natives are called: ViceHook's nativeInit / nativePush64 / nativeCall / nativeExists (sdk/inc/main.h).
struct NativeApi {
    void (*init)(uint64_t id) = nullptr;
    void (*push)(uint64_t cell) = nullptr;
    uint64_t* (*call)() = nullptr;
    int (*exists)(uint64_t id) = nullptr;
};

// Xbox Series 1.0.2.1: PE timestamp 1794606036 and SizeOfImage of the game image.
constexpr uint32_t kGameStamp = 0x6AF783D4u;
constexpr uint32_t kImageSize = 0x0B06D000u;

// Results.
constexpr int kOk = 1;
constexpr int kNo = 0;         // the game said no, or something is not what this build has (the text says which)
constexpr int kNotReady = -1;  // not there right now (settings not loaded yet, no ped, no vehicle)
constexpr int kFault = -2;     // an exception was caught: the plugin switches itself off

using LogFn = void (*)(const char* line);

// Once per session, before anything else: the image is build 1.0.2.1 (its own header and the build ViceHook
// reports), the routines and the pieces of code that pin the settings layout start with the bytes they have in that
// build, and every native used is bound. Anything else: false, and `log` gets one line per difference.
bool verifyGame(uintptr_t base, uint32_t hostBuild, const NativeApi& n, LogFn log);

// Settings > Gameplay > Auto Equip Helmet, as the game's vehicle code reads it, read only (no game code runs).
// kOk with *value 0 or 1; kNotReady while the game has no settings object yet (title screen); kNo when the object
// or the value is not what this build has. *why says what, for every result but kOk.
int readSetting(uintptr_t base, int* value, const char** why);

struct SettingsState {
    int value = -1;             // Auto Equip Helmet: 0 or 1
    bool menuOpen = false;      // the Settings menu is entered: it pushes its own copy back when it is left
    bool pendingApply = false;  // a change from the menu waits for the game's next update (vtable slot 7)
    bool busy = false;          // a settings write runs, or the last one failed (vtable slot 15)
};
// All of the above, through two reads and the game's own accessors. Results as readSetting, plus kFault.
int settingsState(uintptr_t base, SettingsState* s, const char** why);
// The setting set to value (0 or 1) and read back: kOk, kNotReady, kNo (with *why).
int writeSetting(uintptr_t base, int value, const char** why);
// The game's RequestSave(settings, true) (vtable slot 14): the call the game makes when the Settings menu is left.
// The game's next update then writes its settings from the live copy. kOk, kNotReady, kNo (with *why) or kFault.
int requestSave(uintptr_t base, const char** why);
// For the log: Auto Equip Helmet in the game's copy of its last saved settings (refreshed when the game saves them),
// whether a save request still waits for the game's update, whether a write runs, and whether the game's last
// settings write failed. kOk, kNotReady, kNo (with *why).
int savedState(uintptr_t base, int* saved, bool* requested, bool* writing, bool* failed, const char** why);

// Whether the player may be touched now. Ok: in the world, alive, nothing loading, playing or switching.
enum class Gate { Ok, Loading, Cutscene, Switching, Faded, NoPed, Dead };
const char* gateText(Gate g);  // for the message and the log
Gate checkPlayer(const NativeApi& n, Entity* ped);
bool loadingScreen(const NativeApi& n);
bool sittingInVehicle(const NativeApi& n, Entity ped);

// The helmet on (on) or off now, through the game's own code, as the game's vehicle code does it when the player
// gets on a bike (on) or off it (off) with Auto Equip Helmet on: the game's check whether the helmet may change now,
// then the game's helmet routine for that vehicle.
// kOk: the routine was called; kNo: the game's check said no; kNotReady: no ped or no vehicle; kFault.
// *stage: how far it got (0 ped, 1 vehicle, 2 the game's check, 3 the helmet routine), for the log.
int changeHelmet(uintptr_t base, Entity ped, bool on, int* stage);
const char* stageText(int stage);
// Whether the ped wears something in the game's "helmets" category now: 1, 0, kNotReady or kFault.
int wearsHelmet(uintptr_t base, Entity ped);

}  // namespace hk

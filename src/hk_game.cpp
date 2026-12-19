// HelmetKey - the game side.
//
// Every address below was found on 2026-12-19 by disassembling the running game (build 1.0.2.1 under VODKA 0.8.1)
// read-only (docs/TECHNICAL.md, "How the addresses were found"):
//
// The setting
//   game+0x0AAD3CE0  a pointer to the holder of the game's settings object; the object is at holder+8. Its vtable
//                    is game+0x06194CC0. Slot 9 (game+0x05073A10, `lea rax,[rcx+848h]; ret`) hands out the settings
//                    the game plays with ("live"): object+0x848.
//   live+0x2B4       Auto Equip Helmet, one byte, 0 or 1. The vehicle-entry code at game+0x01628DA7 fetches the
//                    object exactly as above and compares that byte with 1 before it calls the helmet routine;
//                    game+0x0193E740 reads it too. Nothing else in gameplay reads it, and no other copy is read.
//   The Settings menu never writes live: it edits a copy of its own and, when it is left, hands the whole copy to
//   slot 8, which the game's per-frame update (slot 3, game+0x00CAB420) applies when object+0x2488 is set (slot 7,
//   game+0x022427E0, returns that flag). While the menu is entered, game+0x078AEF40 holds the menu (set at
//   game+0x023A5515, cleared at game+0x023A59F9): a write then would be undone when the menu is left.
//   Saving: slot 14 (game+0x02242910) RequestSave(object, changed) sets object+0x2489 (and +0x248A); the next
//   update then runs the commit (game+0x022437A0): the copy of the last saved settings (object+0x1D30) is set from
//   live and the settings are written to the profile ("SettingsProfileSettings") and settings.xml. Under VODKA these
//   are separate from the save slots. The game's own caller is the pause-menu flow when the Settings menu is left
//   (game+0x027DABA0, RequestSave(true)). Slot 15 (game+0x02242930) is "a write runs (+0x840 == 1) or the last one
//   failed (+0x844 bit 1)".
//
// The helmet
//   game+0x0526E340  CPed* from a script entity reference (also used by the Kerosene and VISE mods).
//   game+0x05234A80  the vehicle a ped sits in: (CPed*, 0, 0) -> CVehicle* or null (the game's own helmet code
//                    calls it so, game+0x0384FFD0).
//   game+0x0193E740  may the helmet change now: (CPed*, CVehicle*, bool on, bool needSetting, int seat) -> bool.
//                    False for anyone but the player, while a mission forbids putting a helmet on (on) or taking it
//                    off (off), and, with needSetting, while the setting is off. seat -1 skips the seat test.
//                    The vehicle code calls it with (on 1, needSetting 0, its seat) when the player gets on
//                    (game+0x01628D9E) and with (on 0, needSetting 1) when he gets off (game+0x0078D733,
//                    game+0x0078C9FD, the latter with seat -1).
//   game+0x0384FA70  the helmet routine: (CPed*, CVehicle*, bool on). Takes the vehicle's helmet (or the one the
//                    game picked for that vehicle before, game+0x05922FE0) and asks the game's outfit system to put
//                    it on (on) or take it off (off); a vehicle without a helmet (a car) is left alone. Called right
//                    after the check above at game+0x01628DCE (on) and game+0x0078D745 / game+0x0078CAB2 (off).
//   game+0x00329F40  does the ped wear something in a category: (CPed*, category hash) -> bool; a query, used
//                    here to know whether a helmet is on and to write into the log whether it came or went.
//
// Why calling these from a script is the game's own way: the script command SET_PED_INTO_VEHICLE (handler
// game+0x04BF8EA0 -> game+0x04C03030 -> game+0x04C03280, flags 0x10) seats the player through game+0x01628870,
// the same routine that runs the check (game+0x01628D9E) and the helmet routine (game+0x01628DCE). So whenever a
// game script puts the player on a bike, these two run from script context, where ViceHook runs this plugin. The
// game's own helmet natives (0xA3F46D34A1C2DB17 take off, 0x03660B6150CC4169 put on) also reach the same outfit
// request (game+0x027993D0) from scripts. The byte game+0x0A945284 the helmet routine indexes with is a fixed
// component number set once by a static initializer (game+0x02EB09FE), nothing thread-bound. The one thing the seat
// routine checks that this plugin does not is its own flag bit 39 (game+0x01628D87), which none of its callers set
// as a constant (they pass 0x10, 0x18 or 0x400000010).
//
// Rules: script fiber only (ViceHook runs it on the game's script update thread, where the game's own helmet
// natives run too); the ped and the settings object are looked up again for every call, no game pointer is kept;
// no hooks, no patches; the only byte this file writes is the setting (RequestSave writes the game's own flags).
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "hk_game.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

#define HK_NOINLINE __attribute__((noinline))

namespace hk {
namespace {

using Ptr = uintptr_t;

constexpr Ptr kRvaResolve = 0x0526E340, kRvaVehicleOf = 0x05234A80, kRvaAllowed = 0x0193E740, kRvaHelmet = 0x0384FA70,
              kRvaWears = 0x00329F40;
constexpr Ptr kRvaSettingsHolder = 0x0AAD3CE0, kRvaSettingsVtable = 0x06194CC0, kRvaEntryRead = 0x01628DA7,
              kRvaMenuOpen = 0x078AEF40, kRvaMenuEnterStore = 0x023A5515, kRvaMenuLeaveStore = 0x023A59F9,
              kRvaCommit = 0x022437A0;
constexpr Ptr kRvaSlotPending = 0x022427E0, kRvaSlotGet = 0x05073A10, kRvaSlotRequestSave = 0x02242910,
              kRvaSlotBusy = 0x02242930;
constexpr int kSlotPending = 7, kSlotGet = 9, kSlotRequestSave = 14, kSlotBusy = 15;
constexpr uint32_t kOffObject = 0x8, kOffLive = 0x848, kOffSaved = 0x1D30, kOffSaveState = 0x840, kOffSaveFlags = 0x844,
                   kOffSaveRequested = 0x2489, kOffAutoHelmet = 0x2B4;
constexpr uint32_t kCatHelmets = 0x119F1244u;  // joaat("helmets")
constexpr int kAnySeat = -1;

// The first bytes of each routine in 1.0.2.1 (read from the running game).
// resolve: push rsi; sub rsp,20h; call game+0x004372D0
const uint8_t kSigResolve[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB};
// vehicle of: push rsi/rdi/rbx; sub rsp,20h; mov rax,rcx; movzx ecx,byte [rcx+30h]; cmp ecx,3; jne; mov esi,[rax+9Ch]
const uint8_t kSigVehicleOf[] = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xC8, 0x0F, 0xB6, 0x49,
                                 0x30, 0x83, 0xF9, 0x03, 0x75, 0x56, 0x8B, 0xB0, 0x9C, 0x00, 0x00, 0x00};
// may it change: six pushes; sub rsp,28h; mov rax,[rip -> game+0x0AAD3CE0]; mov rsi,rcx; mov ebp,r9d; mov ebx,r8d;
// mov rdi,rdx
const uint8_t kSigAllowed[] = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x8D,
                               0x55, 0x19, 0x09, 0x48, 0x89, 0xCE, 0x44, 0x89, 0xCD, 0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7};
// the helmet routine: six pushes; sub rsp,98h; mov ebp,[rcx+9Ch]; mov rsi,rcx; mov ebx,r8d; mov rdi,rdx; mov ecx,ebp
const uint8_t kSigHelmet[] = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x8B,
                              0xA9, 0x9C, 0x00, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7, 0x89, 0xE9};
// wears category: push rsi; sub rsp,20h; test rcx,rcx; je; mov ecx,[rcx+9Ch]; mov esi,edx
const uint8_t kSigWears[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x85, 0xC9, 0x74,
                             0x35, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00, 0x89, 0xD6};
// The vehicle-entry code: mov rax,[rip -> game+0x0AAD3CE0]; mov rcx,[rax+8]; mov rax,[rcx]; call [rax+48h];
// cmp byte [rax+2B4h],1
const uint8_t kSigEntryRead[] = {0x48, 0x8B, 0x05, 0x32, 0xAF, 0x4A, 0x09, 0x48, 0x8B, 0x48, 0x08, 0x48,
                                 0x8B, 0x01, 0xFF, 0x50, 0x48, 0x80, 0xB8, 0xB4, 0x02, 0x00, 0x00, 0x01};
// Slot 9: lea rax,[rcx+848h]; ret
const uint8_t kSigSlotGet[] = {0x48, 0x8D, 0x81, 0x48, 0x08, 0x00, 0x00, 0xC3};
// Slot 7: mov al,[rcx+2488h]; ret
const uint8_t kSigSlotPending[] = {0x8A, 0x81, 0x88, 0x24, 0x00, 0x00, 0xC3};
// Slot 14: mov byte [rcx+2489h],1; test dl,dl; je +7; mov byte [rcx+248Ah],1; ret
const uint8_t kSigSlotRequestSave[] = {0xC6, 0x81, 0x89, 0x24, 0x00, 0x00, 0x01, 0x84, 0xD2, 0x74,
                                       0x07, 0xC6, 0x81, 0x8A, 0x24, 0x00, 0x00, 0x01, 0xC3};
// Slot 15: cmp dword [rcx+840h],1; mov al,[rcx+844h]; sete dl; and al,2; shr al,1; or al,dl; ret
const uint8_t kSigSlotBusy[] = {0x83, 0xB9, 0x40, 0x08, 0x00, 0x00, 0x01, 0x8A, 0x81, 0x44, 0x08, 0x00,
                                0x00, 0x0F, 0x94, 0xC2, 0x24, 0x02, 0xD0, 0xE8, 0x08, 0xD0, 0xC3};
// The commit: four pushes; sub rsp,68h; cmp byte [rcx+248Ah],1; mov rsi,rcx; jne; mov rax,[rip]; lea rdi,[rsi+848h];
// lea rbx,[rsi+1D30h] (live and the copy of the last saved settings)
const uint8_t kSigCommit[] = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x68, 0x80, 0xB9, 0x8A, 0x24, 0x00,
                              0x00, 0x01, 0x48, 0x89, 0xCE, 0x75, 0x6F, 0x48, 0x8B, 0x05, 0xBC, 0x8F, 0x32, 0x06,
                              0x48, 0x8D, 0xBE, 0x48, 0x08, 0x00, 0x00, 0x48, 0x8D, 0x9E, 0x30, 0x1D, 0x00, 0x00};
// Settings menu enter / leave: mov [rip -> game+0x078AEF40],rsi / mov [rip -> game+0x078AEF40],rdi
const uint8_t kSigMenuEnterStore[] = {0x48, 0x89, 0x35, 0x24, 0x9A, 0x50, 0x05};
const uint8_t kSigMenuLeaveStore[] = {0x48, 0x89, 0x3D, 0x40, 0x95, 0x50, 0x05};

// Natives: ids as in ViceHook 0.19.0's native table (data/natives-1794606036.json).
constexpr uint64_t kNPlayerPedId = 0x6471F11FF69D8A77ull;       // () -> Entity
constexpr uint64_t kNDoesEntityExist = 0xD1F0E9882BD42914ull;   // (Entity) -> BOOL
constexpr uint64_t kNSittingInVehicle = 0x124601077D955A79ull;  // (Entity) -> BOOL; false while getting on or off
constexpr uint64_t kNDeadOrDying = 0x7736AFC7CCE82124ull;       // (Entity, BOOL) -> BOOL
constexpr uint64_t kNLoadingScreen = 0x6F9A64F38E2B40A7ull;     // () -> BOOL
constexpr uint64_t kNCutscene = 0x5729033625EDA6F2ull;          // () -> BOOL (as clean-shaven-jason uses it)
constexpr uint64_t kNCharacterSwap = 0xDDDB538E4C474272ull;     // () -> BOOL
constexpr uint64_t kNPlayerSwitch = 0xAD6886E212DF34E0ull;      // () -> BOOL
constexpr uint64_t kNScreenFadedIn = 0x0430B50DC8065BD9ull;     // () -> BOOL
const uint64_t kNatives[] = {kNPlayerPedId,   kNDoesEntityExist, kNSittingInVehicle, kNDeadOrDying, kNLoadingScreen,
                             kNCutscene,      kNCharacterSwap,   kNPlayerSwitch,     kNScreenFadedIn};

bool plausible(Ptr p) { return p >= 0x10000 && p <= 0x00007FFFFFFEFFFFull; }

// ---- Raw parts: each runs only inside the __try of its guarded twin below. They are separate functions that are
// never inlined because this compiler (clang, MinGW target) catches a hardware exception only when it happens
// inside a call made from the __try block. The offline tests fault in each of them on purpose.

using ResolveFn = Ptr (*)(const Entity*);
using VehicleOfFn = Ptr (*)(Ptr ped, uint8_t, uint8_t);
using AllowedFn = uint8_t (*)(Ptr ped, Ptr vehicle, uint8_t on, uint8_t needSetting, int seat);
using HelmetFn = void (*)(Ptr ped, Ptr vehicle, uint8_t on);
using WearsFn = uint8_t (*)(Ptr ped, uint32_t category);
using FlagFn = uint8_t (*)(Ptr object);
using RequestSaveFn = void (*)(Ptr object, uint8_t changed);

HK_NOINLINE bool rawCopy(void* dst, Ptr src, size_t n) {
    memcpy(dst, reinterpret_cast<const void*>(src), n);
    return true;
}
HK_NOINLINE bool rawPut(Ptr dst, uint8_t value) {
    *reinterpret_cast<volatile uint8_t*>(dst) = value;
    return true;
}
HK_NOINLINE Ptr rawResolve(Ptr base, const Entity* ref) { return reinterpret_cast<ResolveFn>(base + kRvaResolve)(ref); }

HK_NOINLINE int rawChange(Ptr base, const Entity* ref, uint8_t on, int* stage) {
    *stage = 0;
    const Ptr ped = rawResolve(base, ref);
    if (!plausible(ped)) return kNotReady;
    *stage = 1;
    const Ptr vehicle = reinterpret_cast<VehicleOfFn>(base + kRvaVehicleOf)(ped, 0, 0);
    if (!plausible(vehicle)) return kNotReady;
    *stage = 2;
    if (!reinterpret_cast<AllowedFn>(base + kRvaAllowed)(ped, vehicle, on, 0, kAnySeat)) return kNo;
    *stage = 3;
    reinterpret_cast<HelmetFn>(base + kRvaHelmet)(ped, vehicle, on);
    return kOk;
}

HK_NOINLINE int rawWears(Ptr base, const Entity* ref) {
    const Ptr ped = rawResolve(base, ref);
    if (!plausible(ped)) return kNotReady;
    return reinterpret_cast<WearsFn>(base + kRvaWears)(ped, kCatHelmets) ? 1 : 0;
}

HK_NOINLINE int rawFlag(Ptr fn, Ptr object) { return reinterpret_cast<FlagFn>(fn)(object) ? 1 : 0; }
HK_NOINLINE int rawRequestSave(Ptr fn, Ptr object) {
    reinterpret_cast<RequestSaveFn>(fn)(object, 1);
    return kOk;
}

// ---- Guarded twins.

bool guardedCopy(void* dst, Ptr src, size_t n) {
    __try {
        return rawCopy(dst, src, n);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool guardedPut(Ptr dst, uint8_t value) {
    __try {
        return rawPut(dst, value);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
int guardedChange(Ptr base, const Entity* ref, uint8_t on, int* stage) {
    __try {
        return rawChange(base, ref, on, stage);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kFault;
    }
}
int guardedWears(Ptr base, const Entity* ref) {
    __try {
        return rawWears(base, ref);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kFault;
    }
}
int guardedFlag(Ptr fn, Ptr object) {
    __try {
        return rawFlag(fn, object);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kFault;
    }
}
int guardedRequestSave(Ptr fn, Ptr object) {
    __try {
        return rawRequestSave(fn, object);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return kFault;
    }
}

void hex(const uint8_t* p, size_t n, char* out, size_t cap) {
    size_t at = 0;
    out[0] = 0;
    for (size_t i = 0; i < n && at + 4 < cap; ++i) at += size_t(snprintf(out + at, cap - at, "%02X ", p[i]));
}

bool sameBytes(Ptr base, const char* name, Ptr rva, const uint8_t* sig, size_t n, LogFn log) {
    uint8_t found[48] = {};
    char line[600], want[150], got[150];
    const bool readable = n <= sizeof(found) && guardedCopy(found, base + rva, n);
    if (readable && memcmp(found, sig, n) == 0) return true;
    hex(sig, n, want, sizeof(want));
    if (readable) hex(found, n, got, sizeof(got));
    else snprintf(got, sizeof(got), "unreadable");
    snprintf(line, sizeof(line), "%s at game+0x%llX: expected %s, found %s", name, static_cast<unsigned long long>(rva), want, got);
    if (log) log(line);
    return false;
}

// The settings object: kOk with *object, kNotReady while there is none yet, kNo when it is not the one this build
// has (its vtable, and the four slots used here, are checked every time).
int locate(Ptr base, Ptr* object, const char** why) {
    Ptr holder = 0, obj = 0, vtable = 0;
    if (!guardedCopy(&holder, base + kRvaSettingsHolder, sizeof(holder))) {
        *why = "the game's settings pointer can't be read";
        return kNo;
    }
    if (!holder) {
        *why = "the game's settings aren't loaded yet";
        return kNotReady;
    }
    if (!plausible(holder) || !guardedCopy(&obj, holder + kOffObject, sizeof(obj))) {
        *why = "the game's settings holder can't be read";
        return kNo;
    }
    if (!obj) {
        *why = "the game's settings aren't loaded yet";
        return kNotReady;
    }
    if (!plausible(obj) || !guardedCopy(&vtable, obj, sizeof(vtable))) {
        *why = "the game's settings object can't be read";
        return kNo;
    }
    if (vtable != base + kRvaSettingsVtable) {
        *why = "the game's settings object is not of the type this build has";
        return kNo;
    }
    const struct {
        int slot;
        Ptr rva;
    } slots[] = {{kSlotPending, kRvaSlotPending}, {kSlotGet, kRvaSlotGet}, {kSlotRequestSave, kRvaSlotRequestSave}, {kSlotBusy, kRvaSlotBusy}};
    for (const auto& s : slots) {
        Ptr fn = 0;
        if (!guardedCopy(&fn, vtable + Ptr(s.slot) * sizeof(Ptr), sizeof(fn)) || fn != base + s.rva) {
            *why = "the game's settings object has other functions than in this build";
            return kNo;
        }
    }
    *object = obj;
    return kOk;
}

int readByte(Ptr at, int* value, const char** why) {
    uint8_t v = 0xFF;
    if (!guardedCopy(&v, at, 1)) {
        *why = "the setting can't be read";
        return kNo;
    }
    if (v > 1) {
        *why = "the setting holds a value other than 0 or 1";
        return kNo;
    }
    *value = v;
    return kOk;
}

// ---- Natives.

uint64_t* call(const NativeApi& n, uint64_t id) {
    n.init(id);
    return n.call();
}
uint64_t* call(const NativeApi& n, uint64_t id, Entity e) {
    n.init(id);
    n.push(e.a);
    n.push(e.b);
    return n.call();
}
// A flag that must be clear: any bit set in the result counts as set.
bool flagSet(const uint64_t* r) { return r && uint32_t(r[0]) != 0; }
// A flag that must be set: the result's low byte, as ViceHook's bool results are read.
bool isTrue(const uint64_t* r) { return r && (r[0] & 0xFF) != 0; }

const char* g_unusedWhy;

}  // namespace

bool verifyGame(uintptr_t base, uint32_t hostBuild, const NativeApi& n, LogFn log) {
    char line[200];
    auto say = [&](const char* text) {
        if (log) log(text);
    };
    if (hostBuild != kGameStamp) {
        snprintf(line, sizeof(line), "ViceHook reports game build %u, this plugin is for 1794606036 (Xbox Series 1.0.2.1)", hostBuild);
        say(line);
        return false;
    }
    if (!plausible(base)) {
        say("ViceHook gave no game image");
        return false;
    }
    uint16_t mz = 0;
    uint32_t pe = 0, sig = 0, stamp = 0, size = 0;
    if (!guardedCopy(&mz, base, 2) || mz != 0x5A4D || !guardedCopy(&pe, base + 0x3C, 4) || pe < 0x40 || pe > 0x1000 ||
        !guardedCopy(&sig, base + pe, 4) || sig != 0x00004550 || !guardedCopy(&stamp, base + pe + 8, 4) ||
        !guardedCopy(&size, base + pe + 0x18 + 0x38, 4)) {
        say("the game image's header is not readable as a PE header");
        return false;
    }
    if (stamp != kGameStamp || size != kImageSize) {
        snprintf(line, sizeof(line), "the game image is not 1.0.2.1: timestamp %08X (want %08X), image size %08X (want %08X)", stamp,
                 kGameStamp, size, kImageSize);
        say(line);
        return false;
    }
    const struct {
        const char* name;
        Ptr rva;
        const uint8_t* sig;
        size_t n;
    } checks[] = {
        {"ped resolver", kRvaResolve, kSigResolve, sizeof(kSigResolve)},
        {"vehicle of a ped", kRvaVehicleOf, kSigVehicleOf, sizeof(kSigVehicleOf)},
        {"helmet check", kRvaAllowed, kSigAllowed, sizeof(kSigAllowed)},
        {"helmet routine", kRvaHelmet, kSigHelmet, sizeof(kSigHelmet)},
        {"category query", kRvaWears, kSigWears, sizeof(kSigWears)},
        {"vehicle entry's setting read", kRvaEntryRead, kSigEntryRead, sizeof(kSigEntryRead)},
        {"settings getter (slot 9)", kRvaSlotGet, kSigSlotGet, sizeof(kSigSlotGet)},
        {"settings pending flag (slot 7)", kRvaSlotPending, kSigSlotPending, sizeof(kSigSlotPending)},
        {"settings save request (slot 14)", kRvaSlotRequestSave, kSigSlotRequestSave, sizeof(kSigSlotRequestSave)},
        {"settings write state (slot 15)", kRvaSlotBusy, kSigSlotBusy, sizeof(kSigSlotBusy)},
        {"settings commit", kRvaCommit, kSigCommit, sizeof(kSigCommit)},
        {"Settings menu enter", kRvaMenuEnterStore, kSigMenuEnterStore, sizeof(kSigMenuEnterStore)},
        {"Settings menu leave", kRvaMenuLeaveStore, kSigMenuLeaveStore, sizeof(kSigMenuLeaveStore)},
    };
    bool ok = true;  // every difference is logged, not only the first
    for (const auto& c : checks) ok = sameBytes(base, c.name, c.rva, c.sig, c.n, log) && ok;
    if (!n.init || !n.push || !n.call || !n.exists) {
        say("ViceHook's native functions are missing");
        return false;
    }
    for (uint64_t id : kNatives)
        if (!n.exists(id)) {
            snprintf(line, sizeof(line), "native 0x%016llX is not bound in this game", static_cast<unsigned long long>(id));
            say(line);
            ok = false;
        }
    return ok;
}

int readSetting(uintptr_t base, int* value, const char** why) {
    if (!why) why = &g_unusedWhy;
    Ptr object = 0;
    const int r = locate(base, &object, why);
    if (r != kOk) return r;
    return readByte(object + kOffLive + kOffAutoHelmet, value, why);
}

int settingsState(uintptr_t base, SettingsState* s, const char** why) {
    if (!why) why = &g_unusedWhy;
    *s = SettingsState{};
    Ptr object = 0, menu = 0;
    int r = locate(base, &object, why);
    if (r != kOk) return r;
    r = readByte(object + kOffLive + kOffAutoHelmet, &s->value, why);
    if (r != kOk) return r;
    if (!guardedCopy(&menu, base + kRvaMenuOpen, sizeof(menu))) {
        *why = "the Settings menu pointer can't be read";
        return kNo;
    }
    s->menuOpen = menu != 0;
    const int pending = guardedFlag(base + kRvaSlotPending, object);
    const int busy = guardedFlag(base + kRvaSlotBusy, object);
    if (pending == kFault || busy == kFault) {
        *why = "a settings accessor faulted";
        return kFault;
    }
    s->pendingApply = pending == 1;
    s->busy = busy == 1;
    return kOk;
}

int writeSetting(uintptr_t base, int value, const char** why) {
    if (!why) why = &g_unusedWhy;
    if (value != 0 && value != 1) {
        *why = "only 0 and 1 are written";
        return kNo;
    }
    Ptr object = 0;
    const int r = locate(base, &object, why);
    if (r != kOk) return r;
    const Ptr at = object + kOffLive + kOffAutoHelmet;
    int now = -1;
    if (readByte(at, &now, why) != kOk) return kNo;
    uint8_t v = 0xFF;
    if (!guardedPut(at, uint8_t(value)) || !guardedCopy(&v, at, 1) || v != value) {
        *why = "the setting did not take the new value";
        return kNo;
    }
    return kOk;
}

int requestSave(uintptr_t base, const char** why) {
    if (!why) why = &g_unusedWhy;
    Ptr object = 0;
    const int r = locate(base, &object, why);
    if (r != kOk) return r;
    if (guardedRequestSave(base + kRvaSlotRequestSave, object) == kFault) {
        *why = "the game's save request faulted";
        return kFault;
    }
    return kOk;
}

int savedState(uintptr_t base, int* saved, bool* requested, bool* writing, bool* failed, const char** why) {
    if (!why) why = &g_unusedWhy;
    Ptr object = 0;
    const int r = locate(base, &object, why);
    if (r != kOk) return r;
    uint32_t state = 0;
    uint8_t flags = 0, request = 0, v = 0xFF;
    if (!guardedCopy(&v, object + kOffSaved + kOffAutoHelmet, 1) || !guardedCopy(&state, object + kOffSaveState, 4) ||
        !guardedCopy(&flags, object + kOffSaveFlags, 1) || !guardedCopy(&request, object + kOffSaveRequested, 1)) {
        *why = "the game's saved copy can't be read";
        return kNo;
    }
    *saved = v <= 1 ? int(v) : -1;
    *requested = request != 0;
    *writing = state == 1;
    *failed = (flags & 0x02) != 0;
    return kOk;
}

const char* gateText(Gate g) {
    switch (g) {
        case Gate::Ok: return "ok";
        case Gate::Loading: return "loading";
        case Gate::Cutscene: return "cutscene";
        case Gate::Switching: return "character switch";
        case Gate::Faded: return "screen is faded";
        case Gate::NoPed: return "no player character";
        case Gate::Dead: return "the player is down";
    }
    return "?";
}

bool loadingScreen(const NativeApi& n) { return flagSet(call(n, kNLoadingScreen)); }

Gate checkPlayer(const NativeApi& n, Entity* ped) {
    *ped = Entity{};
    if (flagSet(call(n, kNLoadingScreen))) return Gate::Loading;
    if (flagSet(call(n, kNCharacterSwap))) return Gate::Switching;
    if (flagSet(call(n, kNCutscene))) return Gate::Cutscene;
    if (flagSet(call(n, kNPlayerSwitch))) return Gate::Switching;
    if (!isTrue(call(n, kNScreenFadedIn))) return Gate::Faded;
    const uint64_t* r = call(n, kNPlayerPedId);
    Entity me;
    if (r) me.a = r[0], me.b = r[1];
    if (!me.valid() || !isTrue(call(n, kNDoesEntityExist, me))) return Gate::NoPed;
    n.init(kNDeadOrDying);
    n.push(me.a);
    n.push(me.b);
    n.push(1);
    if (flagSet(n.call())) return Gate::Dead;
    *ped = me;
    return Gate::Ok;
}

bool sittingInVehicle(const NativeApi& n, Entity ped) { return isTrue(call(n, kNSittingInVehicle, ped)); }

int changeHelmet(uintptr_t base, Entity ped, bool on, int* stage) {
    static int unused;
    if (!stage) stage = &unused;
    alignas(16) Entity ref = ped;
    return guardedChange(base, &ref, on ? 1 : 0, stage);
}

const char* stageText(int stage) {
    switch (stage) {
        case 0: return "the ped resolver";
        case 1: return "the vehicle lookup";
        case 2: return "the game's helmet check";
        case 3: return "the game's helmet routine";
    }
    return "?";
}

int wearsHelmet(uintptr_t base, Entity ped) {
    alignas(16) Entity ref = ped;
    return guardedWears(base, &ref);
}

}  // namespace hk

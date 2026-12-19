// HelmetKey offline tests. No game, no ViceHook: the built HelmetKey.asi itself is loaded into this program, next
// to a stand-in ViceHook.dll (mock_vicehook.cpp) and a stand-in game:
//   * a "game image" of the real size with only the pages that matter committed: a PE header with the build's
//     timestamp and size; at each of the five routine RVAs a routine that starts with the real routine's first bytes
//     (so the plugin's check passes on real bytes and the call goes through the real calling convention) and then
//     jumps into this program, which plays the game; the four settings accessors (vtable slots 7, 9, 14, 15) as
//     their real bytes, run as they are; the code the plugin only compares (the entry read, the commit, the
//     Settings menu's two stores);
//   * the settings object (0x2490 bytes) with its holder and vtable, and the game's per-frame settings update played
//     here: a change from the menu applied, a save request taken up (the copy of the last saved settings set from
//     live), a write that takes a few frames;
//   * the natives the plugin calls, answered from the same simulation;
//   * the script fiber and the key handler driven the way ViceHook drives them.
// Time is the plugin's own waits, so seconds of read-back run in a moment.
// The first part tests hk_core.cpp directly (ini and key names).
//
// usage: helmetkey_tests.exe <HelmetKey.asi> <mock ViceHook.dll or "none"> <work folder> <suite> [the shipped HelmetKey.ini]
//   suites: main (full stand-in), nooptional (ViceHook without gameInView / autosaveRunning),
//           norequired (a required export is missing), nohook (no ViceHook.dll at all)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <vector>

#include "../src/hk_core.h"
#include "mock_api.h"

namespace {

// ---------------------------------------------------------------------------------------------------------------
// A very small test frame
// ---------------------------------------------------------------------------------------------------------------
int g_pass = 0, g_fail = 0;
void check(bool ok, const std::string& what, int line) {
    if (ok) ++g_pass;
    else ++g_fail;
    printf("%s %s", ok ? "  ok  " : "  FAIL", what.c_str());
    if (!ok) printf("   <-- tests.cpp line %d", line);
    printf("\n");
}
#define CHECK(cond, what) check((cond), (what), __LINE__)
void section(const std::string& name) { printf("\n== %s\n", name.c_str()); }
// Checked after every single case; only said out loud when one fails (the count is in the summary).
int g_quiet = 0;
void invariant(bool ok, const char* what, int line) {
    if (ok) ++g_quiet, ++g_pass;
    else check(false, what, line);
}

template <typename T>
void poke(uint8_t* at, T v) {
    memcpy(at, &v, sizeof(T));
}

// ---------------------------------------------------------------------------------------------------------------
// Constants of the game, written out again here on purpose (the tests do not share them with the plugin)
// ---------------------------------------------------------------------------------------------------------------
constexpr uint32_t kStamp = 0x6AF783D4u, kImageSize = 0x0B06D000u;
constexpr uintptr_t kRvaResolve = 0x0526E340, kRvaResolveCallee = 0x004372D0, kRvaVehicleOf = 0x05234A80, kRvaAllowed = 0x0193E740,
                    kRvaHelmet = 0x0384FA70, kRvaWears = 0x00329F40;
constexpr uintptr_t kRvaHolder = 0x0AAD3CE0, kRvaVtable = 0x06194CC0, kRvaEntryRead = 0x01628DA7, kRvaMenuOpen = 0x078AEF40,
                    kRvaMenuEnter = 0x023A5515, kRvaMenuLeave = 0x023A59F9, kRvaCommit = 0x022437A0;
constexpr uintptr_t kRvaSlotPending = 0x022427E0, kRvaSlotGet = 0x05073A10, kRvaSlotSave = 0x02242910, kRvaSlotBusy = 0x02242930;
constexpr size_t kLive = 0x848 + 0x2B4, kPendingCopy = 0xF40 + 0x2B4, kSavedCopy = 0x1D30 + 0x2B4;
constexpr size_t kFlagPending = 0x2488, kFlagSave = 0x2489, kFlagChanged = 0x248A, kSaveState = 0x840, kSaveFlags = 0x844;
constexpr uint32_t kEcs = 0x00071234u, kCatHelmets = 0x119F1244u;
constexpr int VK_NUM0_ = 0x60, VK_NUM8_ = 0x68, VK_NUM9_ = 0x69, VK_SUB_ = 0x6D;

// The thirteen pieces of code the plugin compares, with the names its log uses, in its order.
const std::vector<uint8_t> kSigResolve = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F, 0x1C, 0xFB};
const std::vector<uint8_t> kSigVehicleOf = {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xC8, 0x0F, 0xB6, 0x49,
                                            0x30, 0x83, 0xF9, 0x03, 0x75, 0x56, 0x8B, 0xB0, 0x9C, 0x00, 0x00, 0x00};
const std::vector<uint8_t> kSigAllowed = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x8B, 0x05, 0x8D,
                                          0x55, 0x19, 0x09, 0x48, 0x89, 0xCE, 0x44, 0x89, 0xCD, 0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7};
const std::vector<uint8_t> kSigHelmet = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x98, 0x00, 0x00, 0x00, 0x8B,
                                         0xA9, 0x9C, 0x00, 0x00, 0x00, 0x48, 0x89, 0xCE, 0x44, 0x89, 0xC3, 0x48, 0x89, 0xD7, 0x89, 0xE9};
const std::vector<uint8_t> kSigWears = {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x85, 0xC9, 0x74, 0x35, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00, 0x89, 0xD6};
const std::vector<uint8_t> kSigEntryRead = {0x48, 0x8B, 0x05, 0x32, 0xAF, 0x4A, 0x09, 0x48, 0x8B, 0x48, 0x08, 0x48,
                                            0x8B, 0x01, 0xFF, 0x50, 0x48, 0x80, 0xB8, 0xB4, 0x02, 0x00, 0x00, 0x01};
const std::vector<uint8_t> kSigSlotGet = {0x48, 0x8D, 0x81, 0x48, 0x08, 0x00, 0x00, 0xC3};
const std::vector<uint8_t> kSigSlotPending = {0x8A, 0x81, 0x88, 0x24, 0x00, 0x00, 0xC3};
const std::vector<uint8_t> kSigSlotSave = {0xC6, 0x81, 0x89, 0x24, 0x00, 0x00, 0x01, 0x84, 0xD2, 0x74,
                                           0x07, 0xC6, 0x81, 0x8A, 0x24, 0x00, 0x00, 0x01, 0xC3};
const std::vector<uint8_t> kSigSlotBusy = {0x83, 0xB9, 0x40, 0x08, 0x00, 0x00, 0x01, 0x8A, 0x81, 0x44, 0x08, 0x00,
                                           0x00, 0x0F, 0x94, 0xC2, 0x24, 0x02, 0xD0, 0xE8, 0x08, 0xD0, 0xC3};
const std::vector<uint8_t> kSigCommit = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x68, 0x80, 0xB9, 0x8A, 0x24, 0x00,
                                         0x00, 0x01, 0x48, 0x89, 0xCE, 0x75, 0x6F, 0x48, 0x8B, 0x05, 0xBC, 0x8F, 0x32, 0x06,
                                         0x48, 0x8D, 0xBE, 0x48, 0x08, 0x00, 0x00, 0x48, 0x8D, 0x9E, 0x30, 0x1D, 0x00, 0x00};
const std::vector<uint8_t> kSigMenuEnter = {0x48, 0x89, 0x35, 0x24, 0x9A, 0x50, 0x05};
const std::vector<uint8_t> kSigMenuLeave = {0x48, 0x89, 0x3D, 0x40, 0x95, 0x50, 0x05};
struct Check {
    const char* name;
    uintptr_t rva;
    const std::vector<uint8_t>* sig;
};
const Check kChecks[] = {
    {"ped resolver", kRvaResolve, &kSigResolve},
    {"vehicle of a ped", kRvaVehicleOf, &kSigVehicleOf},
    {"helmet check", kRvaAllowed, &kSigAllowed},
    {"helmet routine", kRvaHelmet, &kSigHelmet},
    {"category query", kRvaWears, &kSigWears},
    {"vehicle entry's setting read", kRvaEntryRead, &kSigEntryRead},
    {"settings getter (slot 9)", kRvaSlotGet, &kSigSlotGet},
    {"settings pending flag (slot 7)", kRvaSlotPending, &kSigSlotPending},
    {"settings save request (slot 14)", kRvaSlotSave, &kSigSlotSave},
    {"settings write state (slot 15)", kRvaSlotBusy, &kSigSlotBusy},
    {"settings commit", kRvaCommit, &kSigCommit},
    {"Settings menu enter", kRvaMenuEnter, &kSigMenuEnter},
    {"Settings menu leave", kRvaMenuLeave, &kSigMenuLeave},
};
constexpr int kCheckCount = int(sizeof(kChecks) / sizeof(kChecks[0]));

// Natives.
constexpr uint64_t kNPlayerPedId = 0x6471F11FF69D8A77ull, kNDoesEntityExist = 0xD1F0E9882BD42914ull, kNSitting = 0x124601077D955A79ull,
                   kNDeadOrDying = 0x7736AFC7CCE82124ull, kNLoading = 0x6F9A64F38E2B40A7ull, kNCutscene = 0x5729033625EDA6F2ull,
                   kNSwap = 0xDDDB538E4C474272ull, kNSwitch = 0xAD6886E212DF34E0ull, kNFadedIn = 0x0430B50DC8065BD9ull;

// ---------------------------------------------------------------------------------------------------------------
// The stand-in game
// ---------------------------------------------------------------------------------------------------------------
struct Ent {
    uint64_t a = 0, b = 0;
    bool operator==(const Ent& o) const { return a == o.a && b == o.b; }
};
struct Pending {
    int frames;
    std::function<void()> fn;
};
struct Sim {
    // what the natives answer
    bool loading = false, cutscene = false, switching = false, swap = false, fadedIn = true, inView = true, exists = true, dead = false,
         sitting = false;
    int autosave = 0;
    uint32_t hostBuild = kStamp;
    Ent player{0x1111222233334444ull, 0x5555ull};
    std::set<uint64_t> missingNatives;
    // the vehicle and the helmet
    bool inVehicle = false;      // the game's vehicle lookup finds the player's vehicle
    bool vehicleHelmet = true;   // the vehicle has a helmet of its own (a bike); false: a car
    bool allowOn = true, allowOff = true;  // the game's own helmet check
    bool helmetOn = false;       // what the "helmets" category query answers
    int helmetFrames = 6;        // frames until the outfit request lands
    bool helmetIgnored = false;  // the game's routine does nothing
    // the settings update
    bool pendingStuck = false;   // a change from the menu that the update never applies
    int pendingFrames = 0;       // frames before the update applies a change from the menu
    bool storageFails = false;   // the profile can't be written
    int writeFrames = 3, writingLeft = 0, commits = 0;
    // what was called
    std::vector<std::string> calls;  // the game's helmet code, the vehicle lookup, the update's work, in order
    std::vector<uint64_t> natives;   // every native id
    std::vector<std::string> notes;  // on-screen messages
    std::vector<DWORD> waits;
    int reads = 0, unknownNatives = 0, badArgs = 0, registered = 0, unregistered = 0, keyRegistered = 0, keyUnregistered = 0;
    std::vector<Pending> pending;
};
Sim S;

alignas(16) uint8_t g_cped[0x400], g_vehicle[0x400], g_holder[0x40], g_obj[0x2490];
uint8_t* g_image = nullptr;

void rebuildMemory() {
    memset(g_cped, 0, sizeof(g_cped));
    g_cped[0x30] = 3;  // a ped
    poke<uint32_t>(g_cped + 0x9C, kEcs);
    memset(g_vehicle, 0, sizeof(g_vehicle));
    g_vehicle[0x30] = 2;  // a vehicle
    poke<uint32_t>(g_vehicle + 0x9C, 0x00081234u);
}
void resetSettings(uint8_t value) {
    memset(g_obj, 0, sizeof(g_obj));
    poke<uint64_t>(g_obj, uint64_t(g_image + kRvaVtable));
    g_obj[kLive] = g_obj[kPendingCopy] = g_obj[kSavedCopy] = value;
    poke<uint32_t>(g_obj + kSaveState, 2);
    g_obj[kSaveFlags] = 0x18;
    memset(g_holder, 0, sizeof(g_holder));
    poke<uint64_t>(g_holder + 8, uint64_t(g_obj));
    poke<uint64_t>(g_image + kRvaHolder, uint64_t(g_holder));
    poke<uint64_t>(g_image + kRvaMenuOpen, 0);
}
int settingNow() { return g_obj[kLive]; }
int savedNow() { return g_obj[kSavedCopy]; }

void later(int frames, std::function<void()> fn) {
    if (frames <= 0) fn();
    else S.pending.push_back({frames, std::move(fn)});
}
// The game's per-frame settings update (slot 3): a menu change applied, then a save request taken up.
void gameUpdate() {
    if (g_obj[kFlagPending] == 1 && !S.pendingStuck) {
        if (S.pendingFrames > 0) {
            --S.pendingFrames;
        } else {
            g_obj[kLive] = g_obj[kPendingCopy];
            g_obj[kFlagPending] = 0;
            S.calls.push_back("game: menu change applied");
        }
    }
    if (S.writingLeft > 0 && --S.writingLeft == 0) poke<uint32_t>(g_obj + kSaveState, 2);
    if (g_obj[kFlagSave] == 1) {
        ++S.commits;
        S.calls.push_back(g_obj[kFlagChanged] == 1 ? "game: settings saved (changed)" : "game: settings saved");
        if (g_obj[kFlagChanged] == 1) g_obj[kSavedCopy] = g_obj[kLive], g_obj[kFlagChanged] = 0;
        if (S.storageFails) {
            g_obj[kSaveFlags] |= 0x02;
            poke<uint32_t>(g_obj + kSaveState, 2);
        } else {
            poke<uint32_t>(g_obj + kSaveState, 1);
            S.writingLeft = S.writeFrames;
        }
        g_obj[kFlagSave] = 0;
    }
}
void simFrame() {
    std::vector<Pending> now;
    now.swap(S.pending);
    for (Pending& p : now) {
        if (--p.frames <= 0) p.fn();
        else S.pending.push_back(std::move(p));
    }
    gameUpdate();
}

// ---- The five engine routines (called from the machine-code stubs in the image).

uintptr_t cbResolve(const Ent* ref) {
    ++S.reads;
    if (!ref || !(*ref == S.player) || !S.exists) {
        ++S.badArgs;  // the plugin only ever resolves the player it was just given
        return 0;
    }
    return uintptr_t(g_cped);
}
uintptr_t cbVehicleOf(uintptr_t ped, uint64_t a, uint64_t b) {
    if (ped != uintptr_t(g_cped) || (a & 0xFF) != 0 || (b & 0xFF) != 0) ++S.badArgs;
    S.calls.push_back("vehicle lookup");
    return S.inVehicle ? uintptr_t(g_vehicle) : 0;
}
uint64_t cbAllowed(uintptr_t ped, uintptr_t vehicle, uint64_t on, uint64_t need, int seat) {
    const int o = int(on & 0xFF), n = int(need & 0xFF);
    if (ped != uintptr_t(g_cped) || vehicle != uintptr_t(g_vehicle) || o > 1 || n != 0 || seat != -1) ++S.badArgs;
    S.calls.push_back(std::string("check on=") + char('0' + o));
    return (o ? S.allowOn : S.allowOff) ? 1 : 0;
}
void cbHelmet(uintptr_t ped, uintptr_t vehicle, uint64_t on) {
    const int o = int(on & 0xFF);
    if (ped != uintptr_t(g_cped) || vehicle != uintptr_t(g_vehicle) || o > 1) ++S.badArgs;
    S.calls.push_back(std::string("helmet on=") + char('0' + o));
    if (!S.helmetIgnored && S.vehicleHelmet) later(S.helmetFrames, [o] { S.helmetOn = o == 1; });
}
uint64_t cbWears(uint64_t ecs, uint64_t category) {
    ++S.reads;
    if (uint32_t(ecs) != kEcs || uint32_t(category) != kCatHelmets) ++S.badArgs;
    return S.helmetOn ? 1 : 0;
}

// ---- The stand-in game image.

struct ImageOpts {
    uint32_t stamp = kStamp, size = kImageSize;
    int breakCheck = -1;  // this check's last byte differs
    bool noHeader = false;
};

void add(std::vector<uint8_t>& v, std::initializer_list<uint8_t> bytes) { v.insert(v.end(), bytes); }
void addMovRax(std::vector<uint8_t>& v, const void* fn) {
    add(v, {0x48, 0xB8});
    const uint64_t a = reinterpret_cast<uint64_t>(fn);
    for (int i = 0; i < 8; ++i) v.push_back(uint8_t(a >> (8 * i)));
}
void commit(uintptr_t rva, const std::vector<uint8_t>& bytes) {
    const uintptr_t first = rva & ~uintptr_t(0xFFF), last = (rva + bytes.size() + 0xFFF) & ~uintptr_t(0xFFF);
    VirtualAlloc(g_image + first, last - first, MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    memcpy(g_image + rva, bytes.data(), bytes.size());
}
const std::vector<uint8_t> kEpilogue6 = {0x48, 0x83, 0xC4, 0x28, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0x41, 0x5F, 0xC3};
void buildImage(const ImageOpts& o) {
    g_image = static_cast<uint8_t*>(VirtualAlloc(nullptr, kImageSize, MEM_RESERVE, PAGE_NOACCESS));
    if (!o.noHeader) {
        std::vector<uint8_t> header(0x200, 0);
        header[0] = 'M', header[1] = 'Z';
        poke<uint32_t>(header.data() + 0x3C, 0x100);
        poke<uint32_t>(header.data() + 0x100, 0x00004550);
        poke<uint32_t>(header.data() + 0x100 + 8, o.stamp);
        poke<uint32_t>(header.data() + 0x100 + 0x18 + 0x38, o.size);
        commit(0, header);
    }
    std::vector<uint8_t> code;
    // resolve(const Entity*): push rsi; sub rsp,20h; call game+0x4372D0 (the real rel32), then add rsp,20h; pop rsi;
    // ret. At game+0x4372D0: jmp to the callback (rcx is still the entity reference).
    code = kSigResolve;
    add(code, {0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3});
    commit(kRvaResolve, code);
    code.clear();
    addMovRax(code, reinterpret_cast<const void*>(&cbResolve));
    add(code, {0xFF, 0xE0});
    commit(kRvaResolveCallee, code);
    // vehicleOf(ped, a, b): the real start (rax = ped; ecx = its type, 3 for a ped; esi = its handle), then
    // mov rcx,rax; call cb(ped, a, b); the epilogue. Its jne (not a ped) lands at +0x69: return null.
    code = kSigVehicleOf;
    add(code, {0x48, 0x89, 0xC1});
    addMovRax(code, reinterpret_cast<const void*>(&cbVehicleOf));
    add(code, {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0x5F, 0x5E, 0xC3});
    code.resize(0x69, 0xCC);
    add(code, {0x31, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5B, 0x5F, 0x5E, 0xC3});
    commit(kRvaVehicleOf, code);
    // allowed(ped, vehicle, on, need, seat): the real start (six pushes, sub rsp,28h, the rip load of the settings
    // holder, four register copies), then the fifth argument from [rsp+80h] to [rsp+20h]; call cb; the epilogue.
    code = kSigAllowed;
    add(code, {0x8B, 0x84, 0x24, 0x80, 0x00, 0x00, 0x00, 0x89, 0x44, 0x24, 0x20});
    addMovRax(code, reinterpret_cast<const void*>(&cbAllowed));
    add(code, {0xFF, 0xD0});
    code.insert(code.end(), kEpilogue6.begin(), kEpilogue6.end());
    commit(kRvaAllowed, code);
    // helmet(ped, vehicle, on): the real start (six pushes, sub rsp,98h, ebp = the ped's handle, rsi/ebx/rdi copies,
    // ecx = handle), then rcx = rsi, rdx = rdi, r8d = ebx; call cb; add rsp,98h and the pops.
    code = kSigHelmet;
    add(code, {0x48, 0x89, 0xF1, 0x48, 0x89, 0xFA, 0x41, 0x89, 0xD8});
    addMovRax(code, reinterpret_cast<const void*>(&cbHelmet));
    add(code, {0xFF, 0xD0, 0x48, 0x81, 0xC4, 0x98, 0x00, 0x00, 0x00, 0x5B, 0x5D, 0x5F, 0x5E, 0x41, 0x5E, 0x41, 0x5F, 0xC3});
    commit(kRvaHelmet, code);
    // wears(ped, category): the real start (ecx = the ped's handle, esi = category), then edx = esi; call cb(handle,
    // category); the epilogue. Its je (no ped) lands at +0x3F: return false.
    code = kSigWears;
    add(code, {0x89, 0xF2});
    addMovRax(code, reinterpret_cast<const void*>(&cbWears));
    add(code, {0xFF, 0xD0, 0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3});
    code.resize(0x3F, 0xCC);
    add(code, {0x31, 0xC0, 0x48, 0x83, 0xC4, 0x20, 0x5E, 0xC3});
    commit(kRvaWears, code);
    // As they are: the accessors run, the rest is only compared.
    commit(kRvaEntryRead, kSigEntryRead);
    commit(kRvaSlotGet, kSigSlotGet);
    commit(kRvaSlotPending, kSigSlotPending);
    commit(kRvaSlotSave, kSigSlotSave);
    commit(kRvaSlotBusy, kSigSlotBusy);
    commit(kRvaCommit, kSigCommit);
    commit(kRvaMenuEnter, kSigMenuEnter);
    commit(kRvaMenuLeave, kSigMenuLeave);
    // The vtable: slots 7, 9, 14 and 15 point at the accessors; the others at nothing the plugin may call.
    std::vector<uint8_t> vt(32 * 8, 0);
    for (int i = 0; i < 32; ++i) poke<uint64_t>(vt.data() + i * 8, uint64_t(g_image + 0x10));
    poke<uint64_t>(vt.data() + 7 * 8, uint64_t(g_image + kRvaSlotPending));
    poke<uint64_t>(vt.data() + 9 * 8, uint64_t(g_image + kRvaSlotGet));
    poke<uint64_t>(vt.data() + 14 * 8, uint64_t(g_image + kRvaSlotSave));
    poke<uint64_t>(vt.data() + 15 * 8, uint64_t(g_image + kRvaSlotBusy));
    commit(kRvaVtable, vt);
    commit(kRvaHolder, std::vector<uint8_t>(8, 0));
    commit(kRvaMenuOpen, std::vector<uint8_t>(8, 0));
    if (o.breakCheck >= 0) {
        const Check& c = kChecks[o.breakCheck];
        g_image[c.rva + c.sig->size() - 1] ^= 0x01;
    }
}
// From now on the code at rva faults at its first instruction (ud2), as code the game no longer has would.
void makeFault(uintptr_t rva) {
    g_image[rva] = 0x0F;
    g_image[rva + 1] = 0x0B;
}
void destroyImage() {
    if (g_image) VirtualFree(g_image, 0, MEM_RELEASE);
    g_image = nullptr;
}

// ---------------------------------------------------------------------------------------------------------------
// The stand-in ViceHook: fibers, keys, natives, exports
// ---------------------------------------------------------------------------------------------------------------
std::wstring g_asiPath, g_mockPath, g_workDir;
std::string g_suite, g_shippedIni;
bool g_haveShippedIni = false;
HMODULE g_mock = nullptr, g_asi = nullptr;
std::wstring g_caseDir;
int g_caseNo = 0;
void (*g_scriptMain)() = nullptr;
KeyboardHandler g_onKey = nullptr;
LPVOID g_mainFiber = nullptr, g_pluginFiber = nullptr;
uint64_t g_clock = 0, g_wakeAt = 0;
bool g_scriptReturned = false;

void mScriptRegister(HMODULE, void (*f)()) {
    g_scriptMain = f;
    ++S.registered;
}
void mScriptUnregister(HMODULE) { ++S.unregistered; }
void mScriptWait(DWORD ms) {
    S.waits.push_back(ms);
    g_wakeAt = g_clock + ms;
    SwitchToFiber(g_mainFiber);
}
void mKeyRegister(KeyboardHandler h) {
    g_onKey = h;
    ++S.keyRegistered;
}
void mKeyUnregister(KeyboardHandler) {
    g_onKey = nullptr;
    ++S.keyUnregistered;
}
void mNotify(const char* text) { S.notes.push_back(text); }
uint32_t mGameVersion() { return S.hostBuild; }
uint32_t mHookVersion() { return 0x001300; }
void* mGameBase() { return g_image; }
BOOL mInView() { return S.inView ? TRUE : FALSE; }
int mAutosave() { return S.autosave; }

uint64_t g_native = 0;
std::vector<uint64_t> g_args;
uint64_t g_result[16];
void mNativeInit(uint64_t id) {
    g_native = id;
    g_args.clear();
}
void mNativePush(uint64_t cell) { g_args.push_back(cell); }
uint64_t* mNativeCall() {
    S.natives.push_back(g_native);
    memset(g_result, 0, sizeof(g_result));
    auto argc = [&](size_t n) {
        if (g_args.size() != n) ++S.badArgs;
    };
    auto isPlayer = [&] { return g_args.size() >= 2 && g_args[0] == S.player.a && g_args[1] == S.player.b; };
    switch (g_native) {
        case kNPlayerPedId: argc(0), g_result[0] = S.player.a, g_result[1] = S.player.b; break;
        case kNDoesEntityExist: argc(2), g_result[0] = isPlayer() && S.exists; break;
        case kNSitting:
            argc(2);
            if (!isPlayer()) ++S.badArgs;
            g_result[0] = S.sitting;
            break;
        case kNDeadOrDying:
            argc(3);
            if (!isPlayer() || g_args.size() < 3 || g_args[2] != 1) ++S.badArgs;
            g_result[0] = S.dead;
            break;
        case kNLoading: argc(0), g_result[0] = S.loading; break;
        case kNCutscene: argc(0), g_result[0] = S.cutscene; break;
        case kNSwap: argc(0), g_result[0] = S.swap; break;
        case kNSwitch: argc(0), g_result[0] = S.switching; break;
        case kNFadedIn: argc(0), g_result[0] = S.fadedIn; break;
        default: ++S.unknownNatives;
    }
    return g_result;
}
BOOL mNativeExists(uint64_t id) { return S.missingNatives.count(id) ? FALSE : TRUE; }

VOID CALLBACK fiberEntry(LPVOID) {
    g_scriptMain();
    g_scriptReturned = true;  // a script must never return
    for (;;) SwitchToFiber(g_mainFiber);
}

// What the plugin's imports from user32 answer when ViceHook has no gameInView (the tests patch its import table).
HWND WINAPI mForeground() { return S.inView ? reinterpret_cast<HWND>(uintptr_t(0x1234)) : nullptr; }
DWORD WINAPI mWindowPid(HWND w, LPDWORD pid) {
    if (pid) *pid = w ? GetCurrentProcessId() : 0;
    return 1;
}
bool patchImport(HMODULE mod, const char* dll, const char* fn, const void* replacement) {
    uint8_t* base = reinterpret_cast<uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
        if (_stricmp(reinterpret_cast<const char*>(base + imp->Name), dll) != 0) continue;
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        auto* slots = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + imp->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++slots) {
            if (names->u1.Ordinal & IMAGE_ORDINAL_FLAG64) continue;
            const auto* by = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData);
            if (strcmp(by->Name, fn) != 0) continue;
            DWORD old = 0;
            VirtualProtect(&slots->u1.Function, 8, PAGE_READWRITE, &old);
            slots->u1.Function = reinterpret_cast<ULONGLONG>(replacement);
            VirtualProtect(&slots->u1.Function, 8, old, &old);
            return true;
        }
    }
    return false;
}
// The DLLs the plugin imports from, and every function name: for the "what can it reach" check.
std::vector<std::string> importsOf(HMODULE mod, std::vector<std::string>* functions) {
    std::vector<std::string> dlls;
    uint8_t* base = reinterpret_cast<uint8_t*>(mod);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return dlls;
    for (auto* imp = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); imp->Name; ++imp) {
        dlls.push_back(reinterpret_cast<const char*>(base + imp->Name));
        auto* names = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
        for (; names->u1.AddressOfData; ++names)
            if (!(names->u1.Ordinal & IMAGE_ORDINAL_FLAG64))
                functions->push_back(reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + names->u1.AddressOfData)->Name);
    }
    return dlls;
}

std::wstring wide(const std::string& s) {
    std::wstring w(s.size() + 1, L'\0');
    const int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &w[0], int(w.size()));
    w.resize(n > 0 ? size_t(n - 1) : 0);
    return w;
}
void writeFile(const std::wstring& path, const std::string& bytes) {
    HANDLE f = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD w = 0;
    WriteFile(f, bytes.data(), DWORD(bytes.size()), &w, nullptr);
    CloseHandle(f);
}
std::string readFile(const std::wstring& path) {
    std::string out;
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (f == INVALID_HANDLE_VALUE) return out;
    char buf[65536];
    DWORD got = 0;
    while (ReadFile(f, buf, sizeof(buf), &got, nullptr) && got) out.append(buf, got);
    CloseHandle(f);
    return out;
}
std::string logText() { return readFile(g_caseDir + L"\\HelmetKey.log"); }
bool logHas(const std::string& text) { return logText().find(text) != std::string::npos; }
std::string lastNote() { return S.notes.empty() ? "" : S.notes.back(); }
int called(const std::string& prefix) {
    int n = 0;
    for (const std::string& c : S.calls) n += c.compare(0, prefix.size(), prefix) == 0;
    return n;
}
std::string callList(bool withGame = false) {
    std::string s;
    for (const std::string& c : S.calls)
        if (withGame || c.compare(0, 5, "game:") != 0) s += (s.empty() ? "" : " | ") + c;
    return s;
}
std::string hexRva(uintptr_t rva) {
    char b[24];
    snprintf(b, sizeof(b), "game+0x%llX", static_cast<unsigned long long>(rva));
    return b;
}

struct LoadOpts {
    const char* ini = nullptr;     // the text of HelmetKey.ini; null: no file
    ImageOpts image;
    uint8_t setting = 1;           // Auto Equip Helmet when the game starts
    std::function<void()> before;  // changes to the simulation before the plugin's first run
};

void tick(int frames = 1) {
    for (int i = 0; i < frames; ++i) {
        simFrame();
        g_clock += 33;
        if (g_pluginFiber && g_clock >= g_wakeAt) SwitchToFiber(g_pluginFiber);
    }
}
// Until the script is back in its idle loop (two idle waits in a row). Returns the frames it took.
int runUntilIdle(int maxFrames = 3000) {
    const size_t start = S.waits.size();
    int frames = 0;
    for (; frames < maxFrames; ++frames) {
        tick();
        const size_t n = S.waits.size();
        if (n >= start + 2 && S.waits[n - 1] == 50 && S.waits[n - 2] == 50) break;
    }
    return frames;
}
// Game time: this many milliseconds of frames.
void runFor(int ms) {
    const uint64_t until = g_clock + uint64_t(ms);
    while (g_clock < until) tick();
}
void keyDown(int vk) {
    if (g_onKey) g_onKey(DWORD(vk), 1, 0, FALSE, FALSE, FALSE, FALSE);
}
void keyUp(int vk) {
    if (g_onKey) g_onKey(DWORD(vk), 1, 0, FALSE, FALSE, TRUE, TRUE);
}
// A key press as ViceHook reports it (down, then up a frame later), and the plugin's whole reaction.
int tap(int vk) {
    keyDown(vk);
    tick();
    keyUp(vk);
    return runUntilIdle() + 1;
}
void forget() {  // what was called so far is of no interest to the next check
    S.calls.clear();
    S.natives.clear();
    S.notes.clear();
    S.reads = 0;
    S.commits = 0;
}

bool loadPlugin(const LoadOpts& o = {}) {
    S = Sim{};
    rebuildMemory();
    wchar_t name[64];
    _snwprintf(name, 64, L"\\case%03d", ++g_caseNo);
    g_caseDir = g_workDir + name;
    CreateDirectoryW(g_workDir.c_str(), nullptr);
    CreateDirectoryW(g_caseDir.c_str(), nullptr);
    const std::wstring asi = g_caseDir + L"\\HelmetKey.asi";
    DeleteFileW((g_caseDir + L"\\HelmetKey.ini").c_str());
    DeleteFileW((g_caseDir + L"\\HelmetKey.log").c_str());
    if (!CopyFileW(g_asiPath.c_str(), asi.c_str(), FALSE)) {
        printf("cannot copy the plugin into the work folder (error %lu)\n", GetLastError());
        return false;
    }
    if (o.ini) writeFile(g_caseDir + L"\\HelmetKey.ini", o.ini);
    buildImage(o.image);
    resetSettings(o.setting);
    if (o.before) o.before();
    g_scriptMain = nullptr, g_onKey = nullptr, g_pluginFiber = nullptr, g_scriptReturned = false;
    g_clock = 0, g_wakeAt = 0;
    g_asi = LoadLibraryW(asi.c_str());
    if (!g_asi) {
        printf("LoadLibrary failed (error %lu)\n", GetLastError());
        return false;
    }
    patchImport(g_asi, "USER32.dll", "GetForegroundWindow", reinterpret_cast<const void*>(&mForeground));
    patchImport(g_asi, "USER32.dll", "GetWindowThreadProcessId", reinterpret_cast<const void*>(&mWindowPid));
    if (g_scriptMain) g_pluginFiber = CreateFiber(1 << 20, fiberEntry, nullptr);
    tick(3);  // the script's first run: its init
    return true;
}
void unloadPlugin() {
    invariant(S.unknownNatives == 0, "no native outside the plugin's nine was called", __LINE__);
    invariant(S.badArgs == 0, "every routine and native got the arguments the game expects", __LINE__);
    invariant(!g_scriptReturned, "the script never returned", __LINE__);
    if (g_asi) FreeLibrary(g_asi);
    g_asi = nullptr;
    if (g_pluginFiber) DeleteFiber(g_pluginFiber);
    g_pluginFiber = nullptr;
    destroyImage();
}
// On a bike, sitting, the vehicle found: the usual start for the helmet cases.
LoadOpts onBike(uint8_t setting, bool helmetOn) {
    LoadOpts o;
    o.setting = setting;
    o.before = [helmetOn] {
        S.sitting = true;
        S.inVehicle = true;
        S.helmetOn = helmetOn;
    };
    return o;
}

// ---------------------------------------------------------------------------------------------------------------
// Part 1: hk_core.cpp on its own
// ---------------------------------------------------------------------------------------------------------------
hk::Config parse(const std::string& text) {
    hk::Config c;
    hk::parseIni(text.data(), text.size(), c);
    return c;
}
bool anyWarning(const hk::Config& c, const char* text) {
    for (int i = 0; i < c.warnings; ++i)
        if (strstr(c.warning[i], text)) return true;
    return false;
}

void coreTests() {
    section("core: key names");
    CHECK(hk::vkFromName("Num9") == 0x69 && hk::vkFromName("num0") == 0x60 && hk::vkFromName("NUMPAD5") == 0x65 &&
              hk::vkFromName("Numpad1") == 0x61,
          "Num0..Num9 and Numpad0..Numpad9, in any case");
    CHECK(hk::vkFromName("NumMultiply") == 0x6A && hk::vkFromName("Num*") == 0x6A && hk::vkFromName("numpaddivide") == 0x6F &&
              hk::vkFromName("Num/") == 0x6F,
          "NumMultiply and NumDivide");
    CHECK(hk::vkFromName("Num-") == 0x6D && hk::vkFromName("NumAdd") == 0x6B && hk::vkFromName("Num.") == 0x6E && hk::keyRefusal(0x6D) &&
              hk::keyRefusal(0x6B) && hk::keyRefusal(0x6E) && strstr(hk::keyRefusal(0x6D), "RadioVolume"),
          "Num-, Num+ and Num. are known and refused: the radio volume keys");
    CHECK(hk::vkFromName("") == 0 && hk::vkFromName(nullptr) == 0 && hk::vkFromName("Num10") == 0 && hk::vkFromName("Num") == 0 &&
              hk::vkFromName("Numpad") == 0 && hk::vkFromName("F1") == 0 && hk::vkFromName("A") == 0 && hk::vkFromName("0x69") == 0 &&
              hk::vkFromName("Home") == 0 && hk::vkFromName("Num 9") == 0,
          "anything else is no key");
    CHECK(!hk::keyRefusal(0x60) && !hk::keyRefusal(0x69) && !hk::keyRefusal(0x6A) && !hk::keyRefusal(0x6F) && hk::keyRefusal(0x24) &&
              hk::keyRefusal(0x70),
          "numpad digits, * and / are taken; other keys are refused");
    CHECK(hk::keyNote(0x60) && hk::keyNote(0x62) && hk::keyNote(0x64) && hk::keyNote(0x65) && hk::keyNote(0x66) && hk::keyNote(0x68) &&
              !hk::keyNote(0x69) && !hk::keyNote(0x67) && !hk::keyNote(0x61) && !hk::keyNote(0x6A),
          "a note for the keys Octane's open menu uses (Num0/2/4/5/6/8), none for Num9");
    char b[16];
    CHECK(std::string(hk::vkName(0x69, b, sizeof(b))) == "Num9" && std::string(hk::vkName(0x6A, b, sizeof(b))) == "NumMultiply" &&
              std::string(hk::vkName(0x6F, b, sizeof(b))) == "NumDivide" && std::string(hk::vkName(0x24, b, sizeof(b))) == "0x24",
          "key names for the log");

    section("core: HelmetKey.ini");
    hk::Config c = parse("");
    CHECK(c.vkToggle == 0x69 && c.applyNow && c.messages && c.save && c.warnings == 0, "an empty ini: the defaults, no warning");
    c = parse("[keys]\ntoggle = Num0\n[options]\napply_now = 0\nmessages = off\nsave = no\n");
    CHECK(c.vkToggle == 0x60 && !c.applyNow && !c.messages && !c.save && c.warnings == 0, "every setting is read");
    c = parse("[options]\napply_now = 0\napply_now = yes\nmessages = TRUE\nsave = 1\n");
    CHECK(c.applyNow && c.messages && c.save && c.warnings == 0, "the last line wins; yes/true/1 are on");
    c = parse("\xEF\xBB\xBF; a comment\r\n[KEYS]\r\n  Toggle=NumDivide   ; a comment after the value\r\n# another\r\n");
    CHECK(c.vkToggle == 0x6F && c.warnings == 0, "a BOM, CRLF, comments, any case, blanks");
    c = parse("[keys]\ntoggle = Num-\n");
    CHECK(c.vkToggle == 0x69 && anyWarning(c, "radio volume"), "Num- is refused with its reason; the default stays");
    c = parse("[keys]\ntoggle = F5\n");
    CHECK(c.vkToggle == 0x69 && anyWarning(c, "not a key name"), "F5 is refused; the default stays");
    c = parse("[options]\napply_now = maybe\nfoo = 1\n[other]\nx = 1\ntoggle = Num1\n");
    CHECK(c.applyNow && c.vkToggle == 0x69 && anyWarning(c, "neither 1 nor 0") && anyWarning(c, "unknown setting \"foo\"") &&
              anyWarning(c, "unknown section [other]"),
          "a bad value, an unknown setting and an unknown section: warnings, the defaults stay");
    c = parse("toggle = Num1\n[keys]\nnonsense line\n[broken\n");
    CHECK(c.vkToggle == 0x69 && anyWarning(c, "before any section") && anyWarning(c, "has no '='") && anyWarning(c, "not a section name"),
          "a line before any section, a line without '=', a broken section name");
    std::string many;
    for (int i = 0; i < 20; ++i) many += "[x" + std::to_string(i) + "]\n";
    c = parse(many);
    CHECK(c.warnings == hk::kMaxWarnings, "at most eight warnings are kept");
    std::string longLine = "[keys]\ntoggle = " + std::string(1000, 'x') + "\n";
    c = parse(longLine);
    CHECK(c.vkToggle == 0x69 && c.warnings == 1, "a very long line is cut, not overrun");
    if (g_haveShippedIni) {
        c = parse(g_shippedIni);
        CHECK(c.vkToggle == 0x69 && c.applyNow && c.messages && c.save && c.warnings == 0,
              "the HelmetKey.ini that ships: Num9, everything on, no warning");
    }
}

// ---------------------------------------------------------------------------------------------------------------
// Part 2: the built plugin against the stand-in game
// ---------------------------------------------------------------------------------------------------------------
void expectOff(const std::string& what, const std::string& logNeedle) {
    CHECK(logHas("OFF for this session"), what + ": the plugin is off, and the log says so");
    if (!logNeedle.empty()) CHECK(logHas(logNeedle), what + ": the log names the difference (" + logNeedle + ")");
    const int before = settingNow();
    forget();
    tap(VK_NUM9_);
    runFor(4000);
    CHECK(S.calls.empty() && S.natives.empty() && S.reads == 0 && S.commits == 0 && settingNow() == before,
          what + ": a key press calls nothing in the game and changes nothing");
    CHECK(lastNote() == "HelmetKey is off: see HelmetKey.log", what + ": the key press says the plugin is off");
}

void startupTests() {
    section("start: the right game");
    loadPlugin();
    CHECK(S.registered == 1 && S.keyRegistered == 1, "one script and one key handler registered");
    CHECK(logHas("ready: game build 1.0.2.1, 13 pieces of code as expected, 9 natives bound. Auto Equip Helmet is On now. Key: Num9"),
          "the log says it is ready, with the setting as it is now and the key");
    CHECK(logHas("no HelmetKey.ini: built-in settings: toggle = Num9, apply_now on, messages on, save on"), "the log shows the settings in use");
    CHECK(S.calls.empty() && S.natives.empty() && S.reads == 0 && S.notes.empty() && settingNow() == 1,
          "loading called no game routine and no native, showed nothing and changed nothing");
    std::vector<std::string> fns;
    const std::vector<std::string> dlls = importsOf(g_asi, &fns);
    bool onlyBasics = true;
    for (const std::string& d : dlls) {
        std::string l = d;
        std::transform(l.begin(), l.end(), l.begin(), [](char ch) { return char(tolower(static_cast<unsigned char>(ch))); });
        onlyBasics = onlyBasics && (l == "kernel32.dll" || l == "user32.dll" || l.compare(0, 15, "api-ms-win-crt-") == 0);
    }
    CHECK(onlyBasics && !dlls.empty(), "the .asi imports only kernel32, user32 and the C runtime");
    const char* const forbidden[] = {"CreateProcess", "WinExec", "ShellExecute", "CreateThread", "CreateRemoteThread", "OpenProcess",
                                     "WriteProcessMemory", "Reg", "socket", "connect", "WSAStartup", "Internet", "WinHttp",
                                     "URLDownload", "DeleteFile", "MoveFile", "LoadLibrary", "SetWindowsHook", "VirtualAlloc",
                                     "GetAsyncKeyState", "SendInput", "keybd_event"};
    bool clean = true;
    for (const std::string& f : fns)
        for (const char* bad : forbidden) clean = clean && f.compare(0, strlen(bad), bad) != 0;
    CHECK(clean, "no import for processes, threads, the registry, the network, deleting files, loading code or faking input");
    forget();
    tick(300);
    bool idle = true;
    for (size_t i = 1; i < S.waits.size(); ++i) idle = idle && S.waits[i] == 50;
    CHECK(S.calls.empty() && S.natives.empty() && S.reads == 0 && S.commits == 0 && idle,
          "300 idle frames: nothing called, one 50 ms wait after another");
    unloadPlugin();
    CHECK(S.unregistered == 1 && S.keyUnregistered == 1, "unloading takes the script and the key handler away");

    section("start: Auto Equip Helmet off");
    LoadOpts o;
    o.setting = 0;
    loadPlugin(o);
    CHECK(logHas("Auto Equip Helmet is Off now"), "the log shows the setting off");
    unloadPlugin();

    section("start: the game's settings not loaded yet");
    o = LoadOpts{};
    o.before = [] { poke<uint64_t>(g_image + kRvaHolder, 0); };
    loadPlugin(o);
    CHECK(logHas("the game's settings aren't loaded yet: read at the first key press") && !logHas("OFF"),
          "not loaded yet: ready all the same, the setting is read at the first key press");
    forget();
    tap(VK_NUM9_);
    CHECK(lastNote() == "Auto Equip Helmet: not now (the game's settings aren't loaded yet)" && S.calls.empty(),
          "a key press then: not now, nothing called");
    poke<uint64_t>(g_image + kRvaHolder, uint64_t(g_holder));
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: Off", "once the settings are there, the key works");
    poke<uint64_t>(g_holder + 8, 0);
    forget();
    tap(VK_NUM9_);
    CHECK(lastNote() == "Auto Equip Helmet: not now (the game's settings aren't loaded yet)",
          "a holder without its object: not loaded yet either");
    unloadPlugin();

    section("start: not the right game");
    o = LoadOpts{};
    o.before = [] { S.hostBuild = 1800000000u; };
    loadPlugin(o);
    expectOff("another build number from ViceHook", "ViceHook reports game build 1800000000");
    unloadPlugin();
    o = LoadOpts{};
    o.image.stamp = 0x6AF783D5u;
    loadPlugin(o);
    expectOff("another timestamp in the image", "the game image is not 1.0.2.1: timestamp 6AF783D5");
    unloadPlugin();
    o = LoadOpts{};
    o.image.size = 0x0B06E000u;
    loadPlugin(o);
    expectOff("another image size", "image size 0B06E000");
    unloadPlugin();
    o = LoadOpts{};
    o.image.noHeader = true;
    loadPlugin(o);
    expectOff("an image whose header cannot be read", "not readable as a PE header");
    unloadPlugin();
    for (int i = 0; i < kCheckCount; ++i) {
        o = LoadOpts{};
        o.image.breakCheck = i;
        loadPlugin(o);
        expectOff(std::string("one byte different in the ") + kChecks[i].name,
                  std::string(kChecks[i].name) + " at " + hexRva(kChecks[i].rva) + ": expected");
        unloadPlugin();
    }
    o = LoadOpts{};
    o.before = [] { S.missingNatives.insert(kNSitting); };
    loadPlugin(o);
    expectOff("a native that is not bound", "native 0x124601077D955A79 is not bound in this game");
    unloadPlugin();
    o = LoadOpts{};
    o.before = [] { poke<uint64_t>(g_obj, uint64_t(g_image + kRvaVtable + 8)); };
    loadPlugin(o);
    expectOff("a settings object of another type", "not of the type this build has");
    unloadPlugin();
    o = LoadOpts{};
    o.before = [] { poke<uint64_t>(g_image + kRvaVtable + 14 * 8, uint64_t(g_image + 0x20)); };
    loadPlugin(o);
    expectOff("a settings object with another save function", "other functions than in this build");
    unloadPlugin();
    o = LoadOpts{};
    o.setting = 2;
    loadPlugin(o);
    expectOff("a setting that holds 2", "a value other than 0 or 1");
    unloadPlugin();
}

void keyTests() {
    section("keys: on foot");
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: Off" && S.notes.size() == 1, "Num9: the setting goes off, one message");
    CHECK(callList().empty() && S.reads == 0, "on foot: no game routine is called");
    CHECK(logHas("key Num9: Auto Equip Helmet On -> Off") && logHas("on foot (or getting on or off)"), "the log says what happened");
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && lastNote() == "Auto Equip Helmet: On", "Num9 again: back on");
    forget();
    tap(VK_NUM8_);
    tap('H');
    tap(VK_SUB_);
    CHECK(settingNow() == 1 && S.notes.empty() && S.natives.empty(), "other keys (Num8, H, Num-) do nothing");
    forget();
    g_onKey(VK_NUM9_, 1, 0, FALSE, FALSE, TRUE, FALSE);  // a repeat while held
    runUntilIdle();
    g_onKey(VK_NUM9_, 1, 0, FALSE, FALSE, TRUE, TRUE);  // the release
    runUntilIdle();
    CHECK(settingNow() == 1 && S.notes.empty() && S.natives.empty(), "a held key's repeats and its release do nothing");
    forget();
    S.inView = false;
    tap(VK_NUM9_);
    S.inView = true;
    CHECK(settingNow() == 1 && S.notes.empty(), "the game not in front: nothing");
    unloadPlugin();

    section("keys: from HelmetKey.ini");
    LoadOpts o;
    o.ini = "[keys]\ntoggle = Num0\n";
    loadPlugin(o);
    CHECK(logHas("HelmetKey.ini read: toggle = Num0") && logHas("note: Num0: Octane also uses this key while its menu is open"),
          "Num0 is taken, with a note about Octane's menu");
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && S.notes.empty(), "Num9 then does nothing");
    tap(VK_NUM0_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: Off", "Num0 switches");
    unloadPlugin();
    o.ini = "[keys]\ntoggle = Num+\n";
    loadPlugin(o);
    CHECK(logHas("HelmetKey.ini: line 2: toggle = Num+ is not used (Num-, Num+ and Num. are the radio volume keys (RadioVolume))") &&
              logHas("toggle = Num9"),
          "Num+ from the ini is refused with its reason, and Num9 is used");
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0, "Num9 works then");
    unloadPlugin();
    o.ini = "[options]\nmessages = 0\n";
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && S.notes.empty() && logHas("message: Auto Equip Helmet: Off"), "messages = 0: nothing on screen, the log still has it");
    unloadPlugin();
}

void helmetTests() {
    section("on a bike: the helmet goes on");
    loadPlugin(onBike(0, false));
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && S.notes.size() == 1 && lastNote() == "Auto Equip Helmet: On", "the setting goes on, one message");
    CHECK(callList() == "vehicle lookup | check on=1 | helmet on=1", "the game's check, then the game's helmet routine with on=1");
    CHECK(S.helmetOn, "the helmet came (the stand-in game puts it on six frames later)");
    CHECK(logHas("the game's helmet routine was asked to put on the vehicle's helmet (a helmet was not on before)") &&
              logHas("helmet on after") && logHas("WORKED"),
          "the log says the helmet came");
    unloadPlugin();

    section("on a bike: the helmet comes off");
    loadPlugin(onBike(1, true));
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: Off" && callList() == "vehicle lookup | check on=0 | helmet on=0" && !S.helmetOn,
          "the setting goes off and the game takes the helmet off (on=0)");
    CHECK(logHas("helmet off after") && logHas("WORKED"), "the log says it went");
    unloadPlugin();

    section("on a bike: a helmet on already, or none to take off");
    loadPlugin(onBike(0, true));
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && callList().empty() && S.helmetOn && logHas("with a helmet on already: it is left as it is"),
          "on, with a helmet on already (one put on by hand, say): the game's routine is not called, the helmet stays");
    unloadPlugin();
    loadPlugin(onBike(1, false));
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && callList().empty() && logHas("with no helmet on: nothing to take off"), "off, with no helmet on: nothing called");
    unloadPlugin();

    section("in a car");
    LoadOpts o = onBike(0, false);
    o.before = [] {
        S.sitting = true;
        S.inVehicle = true;
        S.vehicleHelmet = false;
    };
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && callList() == "vehicle lookup | check on=1 | helmet on=1" && !S.helmetOn && lastNote() == "Auto Equip Helmet: On",
          "the game's routine is asked, and puts nothing on (a car has no helmet)");
    CHECK(logHas("no helmet after 3.0 s: this vehicle has no helmet of its own"), "the log says no helmet came");
    unloadPlugin();

    section("the game's own check says no");
    o = onBike(0, false);
    o.before = [] {
        S.sitting = true;
        S.inVehicle = true;
        S.allowOn = false;
    };
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && callList() == "vehicle lookup | check on=1" && !S.helmetOn &&
              lastNote() == "Auto Equip Helmet: On (no helmet allowed right now)",
          "on: the setting changes, the helmet routine is not called, the message says why");
    unloadPlugin();
    o = onBike(1, true);
    o.before = [] {
        S.sitting = true;
        S.inVehicle = true;
        S.helmetOn = true;
        S.allowOff = false;
    };
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && callList() == "vehicle lookup | check on=0" && S.helmetOn &&
              lastNote() == "Auto Equip Helmet: Off (the helmet has to stay on right now)" && logHas("may not come off right now"),
          "off: the setting changes, the helmet stays on, the message says why");
    unloadPlugin();

    section("sitting, but the game finds no vehicle");
    o = onBike(0, false);
    o.before = [] { S.sitting = true; };
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && callList() == "vehicle lookup" && logHas("the vehicle lookup found none for the player"),
          "no vehicle from the game's lookup: the check and the routine are not called");
    unloadPlugin();

    section("apply_now = 0");
    o = onBike(0, false);
    o.ini = "[options]\napply_now = 0\n";
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && callList().empty() && S.reads == 0 && lastNote() == "Auto Equip Helmet: On",
          "only the setting changes, nothing else is called");
    unloadPlugin();

    section("while the player may not be touched");
    struct G {
        const char* name;
        std::function<void()> set;
        const char* log;
    };
    const G gates[] = {
        {"a cutscene", [] { S.cutscene = true; }, "helmet not changed now (cutscene)"},
        {"a faded screen", [] { S.fadedIn = false; }, "helmet not changed now (screen is faded)"},
        {"a character switch", [] { S.switching = true; }, "helmet not changed now (character switch)"},
        {"a character swap", [] { S.swap = true; }, "helmet not changed now (character switch)"},
        {"the player down", [] { S.dead = true; }, "helmet not changed now (the player is down)"},
        {"no player character", [] { S.exists = false; }, "helmet not changed now (no player character)"},
    };
    for (const G& g : gates) {
        o = onBike(0, false);
        loadPlugin(o);
        g.set();
        forget();
        tap(VK_NUM9_);
        CHECK(settingNow() == 1 && callList().empty() && S.reads == 0 && logHas(g.log),
              std::string(g.name) + ": the setting changes, the helmet code is not called");
        unloadPlugin();
    }
    o = onBike(0, false);
    loadPlugin(o);
    S.loading = true;
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: not now (loading)" && callList().empty(), "a loading screen: not now, nothing changes");
    S.loading = false;
    S.autosave = 1;
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: not now (the game is saving)", "the game saving: not now, nothing changes");
    unloadPlugin();

    section("the read-back stops for the next key press");
    o = onBike(0, false);
    o.before = [] {
        S.sitting = true;
        S.inVehicle = true;
        S.helmetFrames = 200;  // slow
    };
    loadPlugin(o);
    forget();
    keyDown(VK_NUM9_);
    tick();
    keyUp(VK_NUM9_);
    tick(12);  // the read-back has started
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && S.notes.size() == 2 && S.notes[0] == "Auto Equip Helmet: On" && S.notes[1] == "Auto Equip Helmet: Off",
          "the second press is taken at once: on, then off");
    CHECK(logHas("helmet read-back: stopped by the next key press"), "the log says the read-back stopped");
    unloadPlugin();

    section("the read-back stops when the scene changes");
    loadPlugin(o);
    forget();
    keyDown(VK_NUM9_);
    tick();
    keyUp(VK_NUM9_);
    tick(12);
    S.cutscene = true;
    runUntilIdle();
    CHECK(settingNow() == 1 && logHas("helmet read-back: stopped (cutscene)"), "a cutscene during the read-back stops it");
    unloadPlugin();
}

void settingsTests() {
    section("settings: the Settings menu is open");
    loadPlugin();
    poke<uint64_t>(g_image + kRvaMenuOpen, 0x12345678ull);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && lastNote() == "Auto Equip Helmet: not now (the Settings menu is open)",
          "not while the menu is entered (it would push its own copy back when left)");
    poke<uint64_t>(g_image + kRvaMenuOpen, 0);
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0, "after the menu is left, the key works");
    unloadPlugin();

    section("settings: a change from the menu waiting to be applied");
    loadPlugin();
    g_obj[kPendingCopy] = 0;  // the menu set it off; the game applies that a few frames after the key press
    g_obj[kFlagPending] = 1;
    S.pendingFrames = 4;
    forget();
    tap(VK_NUM9_);
    CHECK(called("game: menu change applied") == 1 && settingNow() == 1 && lastNote() == "Auto Equip Helmet: On" &&
              logHas("key Num9: Auto Equip Helmet Off -> On"),
          "the plugin waits for the game to apply the menu's change, then switches from that value");
    unloadPlugin();
    loadPlugin();
    S.pendingStuck = true;
    g_obj[kFlagPending] = 1;
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 1 && lastNote() == "Auto Equip Helmet: not now (try again)", "a change that is never applied: not now, nothing written");
    unloadPlugin();

    section("settings: changed later under the plugin");
    loadPlugin();
    poke<uint64_t>(g_obj, uint64_t(g_image + kRvaVtable + 8));
    forget();
    tap(VK_NUM9_);
    CHECK(logHas("OFF for this session") && logHas("not of the type this build has") && settingNow() == 1 &&
              lastNote() == "HelmetKey is off: see HelmetKey.log",
          "a settings object of another type at a key press: off, nothing written");
    unloadPlugin();
    loadPlugin();
    g_obj[kLive] = 7;
    forget();
    tap(VK_NUM9_);
    CHECK(logHas("a value other than 0 or 1") && logHas("OFF for this session") && g_obj[kLive] == 7, "a setting holding 7: off, left as it is");
    unloadPlugin();

    section("settings: nothing else is written");
    LoadOpts o;
    o.ini = "[options]\nsave = 0\n";
    loadPlugin(o);
    std::vector<uint8_t> objBefore(g_obj, g_obj + sizeof(g_obj)), holderBefore(g_holder, g_holder + sizeof(g_holder));
    std::vector<uint8_t> vtBefore(g_image + kRvaVtable, g_image + kRvaVtable + 32 * 8);
    forget();
    tap(VK_NUM9_);
    runFor(5000);
    int diffs = 0, at = -1;
    for (size_t i = 0; i < sizeof(g_obj); ++i)
        if (g_obj[i] != objBefore[i]) ++diffs, at = int(i);
    CHECK(diffs == 1 && at == int(kLive) && memcmp(g_holder, holderBefore.data(), sizeof(g_holder)) == 0 &&
              memcmp(g_image + kRvaVtable, vtBefore.data(), vtBefore.size()) == 0 && S.commits == 0,
          "save = 0: one byte changed in the whole settings object, the setting; no save");
    unloadPlugin();
}

void saveTests() {
    section("save: two seconds after the last key press");
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    CHECK(S.commits == 0 && savedNow() == 1, "right after the press: not saved yet");
    runFor(1000);
    CHECK(S.commits == 0, "a second later: still not");
    runFor(4000);
    CHECK(S.commits == 1 && savedNow() == 0 && called("game: settings saved (changed)") == 1,
          "then the game saves, once, with the new value (the request says \"changed\", as the menu's does)");
    CHECK(logHas("save: the game was asked to save its settings (Auto Equip Helmet Off)") &&
              logHas("save: WORKED: the game saved its settings with Auto Equip Helmet Off"),
          "the log says it was asked and that it worked");
    forget();
    runFor(5000);
    CHECK(S.commits == 0, "and only once");
    unloadPlugin();

    section("save: once for several presses");
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    runFor(500);
    tap(VK_NUM9_);
    runFor(500);
    tap(VK_NUM9_);
    CHECK(S.commits == 0, "three presses within two seconds: not saved yet");
    runFor(6000);
    CHECK(S.commits == 1 && settingNow() == 0 && savedNow() == 0, "one save, with the last value");
    unloadPlugin();

    section("save: waits for the right moment");
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    S.autosave = 1;
    runFor(6000);
    CHECK(S.commits == 0, "not while the game saves a game");
    S.autosave = 0;
    runFor(3000);
    CHECK(S.commits == 1 && savedNow() == 0, "then it is asked");
    unloadPlugin();
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    poke<uint64_t>(g_image + kRvaMenuOpen, 0x1234ull);
    runFor(6000);
    CHECK(S.commits == 0, "not while the Settings menu is open");
    poke<uint64_t>(g_image + kRvaMenuOpen, 0);
    runFor(3000);
    CHECK(S.commits == 1, "then it is asked");
    unloadPlugin();
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    poke<uint32_t>(g_obj + kSaveState, 1);  // a write that never ends
    runFor(100000);
    CHECK(S.commits == 0 && !logHas("save: not asked for"), "a settings write running: still waiting after 100 s");
    runFor(80000);
    CHECK(S.commits == 0 && logHas("save: not asked for (a settings write is running, or the last one failed, 120 tries)"),
          "a settings write running all the time: it gives up after 120 tries (about two minutes) and says so");
    unloadPlugin();
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    S.cutscene = true;
    runFor(6000);
    CHECK(S.commits == 0, "not during a cutscene");
    S.cutscene = false;
    S.fadedIn = false;
    runFor(4000);
    CHECK(S.commits == 0, "not while the screen is faded");
    S.fadedIn = true;
    runFor(3000);
    CHECK(S.commits == 1 && savedNow() == 0, "then, in plain play, it is asked");
    unloadPlugin();

    section("save: the profile can't be written");
    loadPlugin();
    S.storageFails = true;
    forget();
    tap(VK_NUM9_);
    runFor(5000);
    CHECK(S.commits == 1 && logHas("reports that its settings write failed"), "the log says the game's write failed");
    unloadPlugin();

    section("save: the setting changed elsewhere meanwhile");
    loadPlugin();
    forget();
    tap(VK_NUM9_);
    g_obj[kLive] = 1;  // changed back by something else
    runFor(5000);
    CHECK(S.commits == 0 && logHas("save: the setting changed elsewhere since the key press (now On): left to the game"),
          "nothing is saved for a value that is gone");
    unloadPlugin();

    section("save = 0");
    LoadOpts o;
    o.ini = "[options]\nsave = 0\n";
    loadPlugin(o);
    forget();
    tap(VK_NUM9_);
    runFor(8000);
    CHECK(S.commits == 0 && settingNow() == 0 && !logHas("save:"), "the setting changes for the session, the game is never asked to save");
    unloadPlugin();
}

void failureTests() {
    section("failures: a routine faults");
    struct F {
        const char* name;
        uintptr_t rva;
        std::function<LoadOpts()> setup;
        const char* log;
    };
    const F faults[] = {
        {"the ped resolver", kRvaResolve, [] { return onBike(0, false); }, "the game's category query faulted"},
        {"the category query", kRvaWears, [] { return onBike(0, false); }, "the game's category query faulted"},
        {"the vehicle lookup", kRvaVehicleOf, [] { return onBike(0, false); }, "the vehicle lookup faulted"},
        {"the helmet check", kRvaAllowed, [] { return onBike(0, false); }, "the game's helmet check faulted"},
        {"the helmet routine", kRvaHelmet, [] { return onBike(0, false); }, "the game's helmet routine faulted"},
        {"the pending flag accessor", kRvaSlotPending, [] { return LoadOpts{}; }, "reading the game's settings faulted"},
        {"the write state accessor", kRvaSlotBusy, [] { return LoadOpts{}; }, "reading the game's settings faulted"},
    };
    for (const F& f : faults) {
        loadPlugin(f.setup());
        makeFault(f.rva);
        forget();
        tap(VK_NUM9_);
        CHECK(logHas("OFF for this session") && logHas(f.log), std::string(f.name) + " faults: off, and the log says which");
        const bool inGame = f.rva != kRvaSlotPending && f.rva != kRvaSlotBusy;
        if (inGame)
            CHECK(lastNote() == "Auto Equip Helmet: On (HelmetKey is off now: see HelmetKey.log)" && settingNow() == 1,
                  std::string(f.name) + " faults: the setting changed before, the message says the plugin is off now");
        else
            CHECK(lastNote() == "HelmetKey is off: see HelmetKey.log" && settingNow() == 1, std::string(f.name) + " faults: nothing written");
        forget();
        tap(VK_NUM9_);
        runFor(5000);
        CHECK(S.calls.empty() && S.reads == 0 && S.commits == 0 && lastNote() == "HelmetKey is off: see HelmetKey.log",
              std::string(f.name) + " faults: afterwards a key press calls nothing, and no save follows");
        unloadPlugin();
    }
    loadPlugin();
    makeFault(kRvaSlotSave);
    forget();
    tap(VK_NUM9_);
    runFor(5000);
    CHECK(settingNow() == 0 && S.commits == 0 && logHas("the game's settings save request faulted") && logHas("OFF for this session"),
          "the save request faults: off, the setting stays as switched");
    unloadPlugin();
    LoadOpts slow = onBike(0, false);
    slow.before = [] {
        S.sitting = true;
        S.inVehicle = true;
        S.helmetFrames = 200;  // the helmet does not come during the read-back
    };
    loadPlugin(slow);
    forget();
    keyDown(VK_NUM9_);
    tick();
    keyUp(VK_NUM9_);
    tick(4);
    makeFault(kRvaWears);  // during the read-back
    runUntilIdle();
    CHECK(logHas("OFF for this session: the game's category query faulted") && lastNote() == "HelmetKey is off: see HelmetKey.log",
          "the category query faults during the read-back: off, and the message says so");
    unloadPlugin();
}

void shippedIniTest() {
    if (!g_haveShippedIni) return;
    section("the HelmetKey.ini that ships");
    LoadOpts o;
    o.ini = g_shippedIni.c_str();
    loadPlugin(o);
    CHECK(logHas("HelmetKey.ini read: toggle = Num9, apply_now on, messages on, save on") && !logHas("HelmetKey.ini: line"),
          "read without a warning");
    unloadPlugin();
}

void noOptionalSuite() {
    section("an older ViceHook: no gameInView, no autosaveRunning");
    loadPlugin();
    CHECK(logHas("this ViceHook has no autosaveRunning(): the \"game is saving\" check is skipped") && logHas("ready:"),
          "the log says the saving check is skipped; ready all the same");
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && lastNote() == "Auto Equip Helmet: Off", "the key works (the game in front, asked from Windows)");
    S.inView = false;
    forget();
    tap(VK_NUM9_);
    CHECK(settingNow() == 0 && S.notes.empty(), "another window in front (from Windows): nothing");
    unloadPlugin();
}

void notBoundSuite(const char* what) {
    section(what);
    S = Sim{};
    wchar_t name[64];
    _snwprintf(name, 64, L"\\case%03d", ++g_caseNo);
    g_caseDir = g_workDir + name;
    CreateDirectoryW(g_workDir.c_str(), nullptr);
    CreateDirectoryW(g_caseDir.c_str(), nullptr);
    const std::wstring asi = g_caseDir + L"\\HelmetKey.asi";
    DeleteFileW((g_caseDir + L"\\HelmetKey.log").c_str());
    CopyFileW(g_asiPath.c_str(), asi.c_str(), FALSE);
    g_scriptMain = nullptr, g_onKey = nullptr;
    HMODULE m = LoadLibraryW(asi.c_str());
    CHECK(m != nullptr, "the plugin loads");
    CHECK(S.registered == 0 && S.keyRegistered == 0 && g_scriptMain == nullptr && g_onKey == nullptr, "it registers no script and no key handler");
    CHECK(logHas("OFF: ViceHook.dll or one of its functions was not found"), "its log says why it is off");
    if (m) FreeLibrary(m);
    CHECK(S.unregistered == 0 && S.keyUnregistered == 0, "unloading calls nothing either");
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc < 5) {
        printf("usage: helmetkey_tests.exe <HelmetKey.asi> <mock ViceHook.dll or none> <work folder> <suite> [HelmetKey.ini]\n");
        return 2;
    }
    g_asiPath = wide(argv[1]);
    g_mockPath = wide(argv[2]);
    g_workDir = wide(argv[3]);
    g_suite = argv[4];
    if (argc >= 6) g_haveShippedIni = true, g_shippedIni = readFile(wide(argv[5]));
    printf("HelmetKey offline tests, suite \"%s\"\n", g_suite.c_str());
    g_mainFiber = ConvertThreadToFiber(nullptr);

    if (g_suite != "nohook") {
        g_mock = LoadLibraryW(g_mockPath.c_str());
        if (!g_mock) {
            printf("cannot load the stand-in ViceHook.dll (error %lu)\n", GetLastError());
            return 2;
        }
        const MockTable table = {mScriptRegister, mScriptUnregister, mScriptWait, mNativeInit,  mNativePush, mNativeCall, mNativeExists, mKeyRegister,
                                 mKeyUnregister,  mNotify,           mGameVersion, mHookVersion, mGameBase,   mInView,     mAutosave};
        using Install = void (*)(const MockTable*);
        const Install install = reinterpret_cast<Install>(reinterpret_cast<void*>(GetProcAddress(g_mock, "mockInstall")));
        if (!install) return 2;
        install(&table);
    }

    if (g_suite == "main") {
        coreTests();
        startupTests();
        keyTests();
        helmetTests();
        settingsTests();
        saveTests();
        failureTests();
        shippedIniTest();
    } else if (g_suite == "nooptional") {
        noOptionalSuite();
    } else if (g_suite == "norequired") {
        notBoundSuite("a ViceHook.dll without a function the plugin needs");
    } else if (g_suite == "nohook") {
        notBoundSuite("no ViceHook.dll in the process");
    } else {
        printf("unknown suite\n");
        return 2;
    }
    printf("\n%s: %d passed, %d failed", g_suite.c_str(), g_pass, g_fail);
    if (g_quiet) printf(" (%d of the passed are the three checks made after every case: only the plugin's nine natives called, every\n"
                        "routine and native given the arguments the game expects, the script never returned)", g_quiet);
    printf("\n");
    return g_fail ? 1 : 0;
}

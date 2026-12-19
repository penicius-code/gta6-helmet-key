# HelmetKey: do the offline tests catch a broken plugin?
# Builds the plugin once per entry below, each time with one deliberate mistake (a "mutant"), runs the main test suite
# against each and lists which mutants the tests caught. Every one must be caught.
#
#   py -3 -I tests\mutants.py <llvm-mingw folder>     (after src\build.ps1 has built the test program;
#                                                      or set LLVM_MINGW to the folder)
#
# Reads only src\*; writes only under build\mutants\NN\. Nothing here touches the game.
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
SRC = os.path.join(ROOT, "src")
TOOLCHAIN = sys.argv[1] if len(sys.argv) > 1 else os.environ.get("LLVM_MINGW", "")
OUT = os.path.join(ROOT, "build")
CXX = os.path.join(TOOLCHAIN, "bin", "x86_64-w64-mingw32-clang++.exe")
TESTS = os.path.join(OUT, "tests", "helmetkey_tests.exe")
MOCK = os.path.join(OUT, "tests", "mock-full", "ViceHook.dll")
FLAGS = ["-std=c++17", "-O2", "-Wall", "-Wextra", "-Wformat=2", "-fms-extensions", "-fno-exceptions", "-fno-rtti",
         "-static", "-nostdlib++", "-shared", "-Wl,--no-insert-timestamp", "-Wl,-s", "-Wl,--exclude-all-symbols"]

MUTANTS = [
    ("the game's check asked to need the setting", "hk_game.cpp",
     "(base + kRvaAllowed)(ped, vehicle, on, 0, kAnySeat)", "(base + kRvaAllowed)(ped, vehicle, on, 1, kAnySeat)"),
    ("a seat instead of 'any seat'", "hk_game.cpp", "constexpr int kAnySeat = -1;", "constexpr int kAnySeat = 0;"),
    ("the helmet routine with the opposite direction", "hk_game.cpp",
     "reinterpret_cast<HelmetFn>(base + kRvaHelmet)(ped, vehicle, on);",
     "reinterpret_cast<HelmetFn>(base + kRvaHelmet)(ped, vehicle, uint8_t(!on));"),
    ("the game's check ignored", "hk_game.cpp",
     "if (!reinterpret_cast<AllowedFn>(base + kRvaAllowed)(ped, vehicle, on, 0, kAnySeat)) return kNo;",
     "reinterpret_cast<AllowedFn>(base + kRvaAllowed)(ped, vehicle, on, 0, kAnySeat);"),
    ("the settings object's type not checked", "hk_game.cpp",
     "if (vtable != base + kRvaSettingsVtable) {", "if (false) {"),
    ("the Settings menu never seen as open", "hk_game.cpp", "s->menuOpen = menu != 0;", "s->menuOpen = false;"),
    ("the save request without 'changed'", "hk_game.cpp",
     "reinterpret_cast<RequestSaveFn>(fn)(object, 1);", "reinterpret_cast<RequestSaveFn>(fn)(object, 0);"),
    ("no exception handler around the helmet calls", "hk_game.cpp",
     "        return rawChange(base, ref, on, stage);\n    } __except (EXCEPTION_EXECUTE_HANDLER) {",
     "        return rawChange(base, ref, on, stage);\n    } __except (EXCEPTION_CONTINUE_SEARCH) {"),
    ("the helmet routine's first bytes not compared", "hk_game.cpp",
     "for (const auto& c : checks) ok = sameBytes(base, c.name, c.rva, c.sig, c.n, log) && ok;",
     "for (const auto& c : checks) ok = (sameBytes(base, c.name, c.rva, c.sig, c.n, log) || c.rva == kRvaHelmet) && ok;"),
    ("the setting's offset one byte off", "hk_game.cpp", "kOffAutoHelmet = 0x2B4;", "kOffAutoHelmet = 0x2B5;"),
    ("a helmet that is on already is replaced", "hk_plugin.cpp", "if (on && c.before == 1) {", "if (false) {"),
    ("the save asked for at once", "hk_plugin.cpp", "g_saveAt = g_clock + kSaveDelayMs;", "g_saveAt = g_clock;"),
    ("no wait for a menu change to be applied", "hk_plugin.cpp",
     "if (r != hk::kOk || !st.pendingApply || frame >= kPendingFrames) break;", "break;"),
    ("the loading screen not checked", "hk_plugin.cpp",
     "if (hk::loadingScreen(g_natives)) {\n        say(\"Auto Equip Helmet: not now (loading)\");",
     "if (false) {\n        say(\"Auto Equip Helmet: not now (loading)\");"),
    ("key repeats taken as presses", "hk_plugin.cpp",
     "if (isUpNow || wasDownBefore || !g_ready) return;", "if (isUpNow || !g_ready) return;"),
    ("the read-back not stopped by the next press", "hk_plugin.cpp",
     "        if (g_pending) {\n            logLine(\"helmet read-back: stopped by the next key press\");",
     "        if (false) {\n            logLine(\"helmet read-back: stopped by the next key press\");"),
    ("a stale value saved", "hk_plugin.cpp", "if (r == hk::kOk && st.value != g_saveValue) {", "if (false) {"),
    ("a running settings write not waited for", "hk_plugin.cpp",
     ": st.busy          ? \"a settings write is running, or the last one failed\"",
     ": false            ? \"a settings write is running, or the last one failed\""),
    ("the helmet changed on foot too", "hk_plugin.cpp", "if (!hk::sittingInVehicle(g_natives, c.ped)) {", "if (false) {"),
    ("the save asked for during a cutscene", "hk_plugin.cpp",
     "if (gate != hk::Gate::Ok) notNow = hk::gateText(gate);", "if (false) notNow = hk::gateText(gate);"),
    ("always on instead of a toggle", "hk_plugin.cpp", "const int want = st.value ? 0 : 1;", "const int want = 1;"),
]


def main():
    if not os.path.exists(CXX):
        sys.exit("pass the llvm-mingw 20261117 folder (or set LLVM_MINGW): no compiler at " + CXX)
    if not os.path.exists(TESTS):
        sys.exit("build the test program first: src\\build.ps1")
    root = os.path.join(OUT, "mutants")
    if os.path.exists(root):
        shutil.rmtree(root)
    caught = 0
    for i, (what, name, old, new) in enumerate(MUTANTS, 1):
        work = os.path.join(root, f"{i:02d}")
        src = os.path.join(work, "src")
        os.makedirs(src)
        for f in os.listdir(SRC):
            if f.endswith((".cpp", ".h")):
                shutil.copy(os.path.join(SRC, f), src)
        path = os.path.join(src, name)
        with open(path, encoding="utf-8") as fh:
            text = fh.read()
        if text.count(old) != 1:
            print(f"{i:02d} {what}: the text to change was found {text.count(old)} times: the mutant list is stale")
            sys.exit(2)
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(text.replace(old, new))
        asi = os.path.join(work, "HelmetKey.asi")
        build = subprocess.run([CXX] + FLAGS + ["-o", asi] + [os.path.join(src, f) for f in ("hk_plugin.cpp", "hk_game.cpp", "hk_core.cpp")],
                               capture_output=True, text=True)
        if build.returncode != 0:
            print(f"{i:02d} {what}: does not compile\n{build.stderr[:600]}")
            sys.exit(2)
        run = subprocess.run([TESTS, asi, MOCK, os.path.join(work, "run"), "main"], capture_output=True, text=True,
                             errors="replace", timeout=600)
        fails = [l.strip() for l in run.stdout.splitlines() if l.strip().startswith("FAIL")]
        hit = run.returncode != 0
        caught += hit
        how = f"{len(fails)} checks failed, first: {fails[0][:110]}" if fails else f"the test program ended with code {run.returncode:#x}"
        print(f"{i:02d} {'CAUGHT ' if hit else 'MISSED '} {what}: {how if hit else 'every check passed'}")
    print(f"\n{caught} of {len(MUTANTS)} mutants caught")
    sys.exit(0 if caught == len(MUTANTS) else 1)


if __name__ == "__main__":
    main()

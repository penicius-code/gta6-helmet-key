# HelmetKey: technical notes

Version 0.1.0, written in December 2026 for VODKA 0.8.1, ViceHook 0.19.0 and game build 1.0.2.1 (ViceHook build
number 1794606036). Tested in game on 2026-12-19.

## What it does

**Numpad 9** switches the game's own **Settings > Gameplay > Auto Equip Helmet** on and off without the menu. A short
message says the new state: "Auto Equip Helmet: On" or "Auto Equip Helmet: Off".

- **It changes the game's own setting**, the one the menu shows. Open the menu after a press and it shows the new state.
- **While you sit on a bike, the helmet changes right away.** On puts the bike's helmet on, Off takes it off. This runs
  the same game code as getting on or off with the setting on (see "How it works").
  - A helmet that is on already stays on, for example one you chose in the item wheel.
  - In a car nothing happens, because a car has no helmet.
- **On foot only the setting changes.** The game uses it the next time you get on or off, as after a change in the menu.
- **The choice survives a restart.** Two seconds after the last press the game is asked to save its settings, with the
  same call it makes when you leave the Settings menu.

Keys only count while the game window is in front.

## Settings (`HelmetKey.ini`)

| Setting | Default | What |
|---|---|---|
| `[keys] toggle` | `Num9` | `Num0` to `Num9`, `NumMultiply` (*) or `NumDivide` (/). |
| `[options] apply_now` | `1` | 0: only the setting changes, never the helmet you wear. |
| `[options] messages` | `1` | 0: no on-screen message (the log still has it). |
| `[options] save` | `1` | 0: the change lasts until the game closes, or until you next leave the Settings menu, which saves it. |

- `Num0` to `Num9` need **NumLock on**. With NumLock off, Numpad 9 sends PageUp and HelmetKey ignores it.
- `Num-`, `Num+` and `Num.` are not accepted.
- `Num0/2/4/5/6/8` also move through Octane's menu while that menu is open (the log notes it).
- The ini is read when the game starts.

## How it works

On a key press, and only then:

1. **May it act?**
   - The game is in front, not saving, not on a loading screen.
   - The game's settings are loaded and the Settings menu is not open.
   - If the menu has just handed over a change, HelmetKey waits up to ten frames for the game to apply it, so it
     switches from the right value.
2. **The setting flips** (one byte, 0 or 1; the only byte HelmetKey writes).
3. **While the player sits in a vehicle** (alive, in the world, no cutscene or switch; the game's "sitting in any
   vehicle" says no while getting on or off):
   - It asks whether a helmet is on.
   - It then runs the game's own two steps from getting on or off: the game's check whether the helmet may change now,
     then the game's helmet routine for that vehicle with on or off.
   - The check says no while a mission forbids putting a helmet on or taking it off. The setting still changes, and the
     message says the helmet can't change right now.
4. **The message**, then a read-back for up to three seconds that only writes to the log whether the helmet came or
   went. A new press stops it at once.
5. **Two seconds after the last press: the game's RequestSave.** The game's next update then writes its settings
   (`SettingsProfileSettings` and `settings.xml`, separate from the save slots), exactly as after the Settings menu.
   - It waits while the game saves a game, a Settings menu is open, a menu change is pending or a settings write runs.
     It also waits through a cutscene, a character switch, a faded screen or a downed player, so the game writes only
     in plain play. After 120 tries (about two minutes) it leaves the saving to the game's next save of its own.
   - The log says whether the game's copy of its saved settings took the value.

Nothing is hooked or patched. No thread, network, process, registry key or key faking is used. HelmetKey reads
`HelmetKey.ini` and writes `HelmetKey.log`; those are its only files. With no key pressed and no save waiting it checks
one flag every 50 ms and calls nothing in the game.

### What it calls in the game (build 1.0.2.1)

Before anything else HelmetKey checks:
- the build (ViceHook's number, and the timestamp and size in the image's own header);
- the first bytes of all 13 pieces of code below;
- that its 9 natives are bound.

At every press it also checks the settings object's type and four of its function slots. Every call into the game runs
under an exception handler.

| Address | What | Use |
|---|---|---|
| game+0x0AAD3CE0 → object, vtable game+0x06194CC0 | the game's settings object | slot 9 hands out the live settings; Auto Equip Helmet is live+0x2B4 |
| game+0x01628DA7 | the vehicle-entry code reading that byte | compared only: pins the offset |
| game+0x022427E0 (slot 7), game+0x02242930 (slot 15) | "a menu change is pending", "a settings write runs or failed" | called |
| game+0x02242910 (slot 14) | RequestSave(object, true), as when the Settings menu is left | called once, 2 s after the last press |
| game+0x022437A0 | the commit the game's update runs after RequestSave | compared only |
| game+0x023A5515 / game+0x023A59F9 | the Settings menu storing / clearing its pointer at game+0x078AEF40 | compared only; the pointer is read |
| game+0x0526E340 | CPed* from a script entity reference | called |
| game+0x05234A80 | the vehicle a ped sits in | called |
| game+0x0193E740 | may the helmet change now (player only; mission rules) | called (on, needSetting 0, any seat) |
| game+0x0384FA70 | the helmet routine of the vehicle code | called (on or off) |
| game+0x00329F40 | does the ped wear something in category "helmets" | called (a query) |

Natives (ids from ViceHook 0.19.0's table): PLAYER_PED_ID, DOES_ENTITY_EXIST, IS_PED_SITTING_IN_ANY_VEHICLE,
IS_PED_DEAD_OR_DYING, GET_IS_LOADING_SCREEN_ACTIVE, IS_SCREEN_FADED_IN, IS_PLAYER_SWITCH_IN_PROGRESS, and two unnamed
ones for "cutscene playing" and "character swap active".

**Why calling the helmet code from a plugin is the game's own way:** the script command `SET_PED_INTO_VEHICLE` seats the
player through the same routine that runs the check and the helmet routine (game+0x01628870). So whenever a game script
puts the player on a bike, these two calls run from script context, where ViceHook runs its plugins.

### When it switches itself off

HelmetKey switches itself off for the rest of the session in these cases. The log gets a line, and the next press shows
"HelmetKey is off: see HelmetKey.log".
- Another game build, or a piece of code whose first bytes differ. The log shows the expected and found bytes.
- A native that is not bound.
- A settings object of another type, or a setting holding something other than 0 or 1.
- An exception in any game call.

## Limits

- **A helmet put on by hand is not the bike's helmet.** Off takes off only the bike's helmet, exactly as getting off
  does; a helmet from the item wheel stays on.
- **Pressing Off while riding with the bike's helmet on** takes it off now. If Off is pressed while getting on or off,
  during a fade, or with `apply_now = 0`, the bike's helmet stays on when you get off, because the game only removes it
  at the dismount while the setting is on. Press Off again once seated, or take it off in the item wheel.
- **Pressing On while riding** puts the bike's helmet on even if a scripted seat placement had skipped it. The only rules
  that stop it are a mission's "no helmet" rule (the game's check) and the gates above (cutscene, switch and so on).
- **Saving the settings during play** is what the game does when you leave the Settings menu. If it ever causes a hitch
  on your PC, set `save = 0`.
- **In the pause menu** a press may arrive only after the menu closes, or not at all. While the Settings menu is open the
  press is refused, because the menu would push back its own copy when left.

## Files

- `HelmetKey.ini`: settings, goes beside `HelmetKey.asi`.
- `src\`:
  - `hk_plugin.cpp`: the ViceHook side, the press, the read-back and the save;
  - `hk_game.cpp` / `hk_game.h`: the game side, with where every address came from;
  - `hk_core.cpp` / `hk_core.h`: the ini and key names;
  - `build.ps1`.
- `tests\`:
  - `tests.cpp`, `mock_vicehook.cpp`, `mock_api.h`: the stand-in game and the stand-in ViceHook;
  - `mutants.py`: 21 deliberately broken builds that the tests must catch.

## Building and testing

```powershell
pwsh -NoProfile -File .\src\build.ps1 -Toolchain <llvm-mingw folder>
py -3 -I .\tests\mutants.py <llvm-mingw folder>
```

- Compiler: [llvm-mingw 20261117](https://github.com/mstorsjo/llvm-mingw/releases/tag/20261117) (clang 23.1.6, UCRT),
  `llvm-mingw-20261117-ucrt-x86_64.zip`, SHA-256 `4d002e330a0f703625aa5ccbc37e96f8f824413e163bfc7336774aabd2c3a412`.
  Unpack it anywhere and pass the folder that holds `bin\`.
- `build.ps1` compiles the plugin into `build\` and runs four test suites:
  - the built `.asi` is loaded into a test program, with a stand-in `ViceHook.dll` and a stand-in game image whose
    routines start with the real first bytes;
  - 430 checks: 416 with the full stand-in ViceHook, 6 with an older one, 4 with a required export missing, 4 without
    ViceHook.
- `mutants.py` builds the plugin 21 times, each with one deliberate mistake (a wrong argument, a missing check, a
  skipped wait). The tests must catch every one; they catch 21 of 21.
- The same sources and compiler give the same file, byte for byte. The released `HelmetKey.asi` (SHA-256
  `c4f30dec3acd066c76497eb9db54e8a69d295de342cefe0554908a655c0bb7b6`) is the one tested in game, and this
  repository's CI builds it from these sources.

## How the addresses were found

By disassembling the running game, read-only: the process was opened with query and read rights only, and nothing was
written to it. No game files were used, and none are included here. `src\hk_game.cpp` notes the evidence for every
address: the game's own callers, the vehicle-entry and exit code, and the script command that reaches the same
routines.

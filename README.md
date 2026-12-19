# HelmetKey

![HelmetKey: one key switches Auto Equip Helmet](docs/media/banner.png)

One numpad key switches GTA VI's own **Settings > Gameplay > Auto Equip Helmet** on and off, no menu needed. On a bike the helmet goes on or comes off at once.

Version 0.1.0 | Tested in game on 2026-12-19 (VODKA 0.8.1, ViceHook 0.19.0, game build 1.0.2.1)

**Download:** [latest release](https://github.com/penicius-code/gta6-helmet-key/releases/latest)

> Unofficial fan-made mod, single-player only. Not affiliated with or endorsed by Rockstar Games or Take-Two Interactive. No game files are included.

## Install

1. Have [ViceHook](https://github.com/0x000NULL/vicehook) 0.19.0 or newer running in VODKA.
2. With the game closed, copy `HelmetKey.asi` and `HelmetKey.ini` from the release zip into VODKA's `mods` folder, next to `ViceHook.dll`.
3. In game press **Numpad 9** (NumLock on). A message shows "Auto Equip Helmet: On" or "Off".

To uninstall, delete `HelmetKey.asi`, `HelmetKey.ini` and `HelmetKey.log`.

## Good to know

- It changes the game's own setting, so the Settings menu shows the same state. The game saves it two seconds after your last press, so it survives a restart.
- Off takes off only the bike's own helmet. A helmet you put on yourself in the item wheel stays on.
- Key and options are in `HelmetKey.ini`: `toggle`, `apply_now`, `messages`, `save`.
- It works only on game build 1.0.2.1. On anything else it switches itself off and says why in `HelmetKey.log`. Nothing is hooked or patched.

How it works, the game addresses and the tests: [docs/TECHNICAL.md](docs/TECHNICAL.md).

MIT licence ([LICENSE](LICENSE)); credits in [NOTICE.md](NOTICE.md). Built with AI assistance (Claude); designed, tested and maintained by me.

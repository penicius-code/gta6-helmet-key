# Credits and notices

HelmetKey is under the MIT licence (`LICENSE`). It was written in December 2026.

- **The game addresses** (routines, offsets, the settings object and its slots) were found by disassembling the running
  game read-only. No mod's code was copied for them.
  - The ped resolver game+0x0526E340 is also used by the Kerosene, clean-shaven-jason and VISE mods.
  - The category hash joaat("helmets") = 0x119F1244 also appears in Kerosene's `src/metaped.cpp`; here it was computed
    anew.
- **ViceHook 0.19.0** (https://github.com/0x000NULL/vicehook, MIT, Copyright (c) 2026 Ethan Aldrich):
  - from `sdk/inc/main.h`: the names and signatures of the exports HelmetKey looks up, and the keyboard handler's
    signature;
  - from `data/natives-1794606036.json`: the ids of the nine natives.
  - ViceHook's import library is not used, and nothing of ViceHook is included here.
- **Octane 2.0.0** (https://github.com/Nihtmaere/Octane, MIT): its menu code was read for the numpad keys the open menu
  uses, so the default key avoids them. No code was taken.
- **llvm-mingw** (https://github.com/mstorsjo/llvm-mingw) builds the plugin; it is not included.

The MIT permission notice for ViceHook, with its copyright line above:

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

Grand Theft Auto, GTA and Vice City are trademarks of Take-Two Interactive Software, Inc. HelmetKey is an unofficial
fan project, not affiliated with or endorsed by Rockstar Games or Take-Two Interactive. No game files or game assets are
included; the source contains short byte patterns used to recognise the game build.

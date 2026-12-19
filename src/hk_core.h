// HelmetKey - the part with no Windows and no game in it: HelmetKey.ini and key names.
// The plugin and the offline tests both compile this file's implementation (hk_core.cpp).
#pragma once
#include <cstddef>
#include <cstdint>

namespace hk {

constexpr int kMaxWarnings = 8;
constexpr int kVkNum0 = 0x60, kVkNum9 = 0x69, kVkMultiply = 0x6A, kVkAdd = 0x6B, kVkSubtract = 0x6D, kVkDecimal = 0x6E,
              kVkDivide = 0x6F;
constexpr int kDefaultKey = kVkNum9;  // free in this setup: no VODKA binding, no installed mod uses it

struct Config {
    int vkToggle = kDefaultKey;
    bool applyNow = true;   // while the player sits on a bike, the helmet goes on or comes off at once
    bool messages = true;   // the short on-screen message
    bool save = true;       // ask the game to save its settings after a change, as leaving the Settings menu does
    int warnings = 0;       // lines the parser did not use, for the log
    char warning[kMaxWarnings][160] = {};
};
void setDefaults(Config& c);
// Reads ini text into c (c is reset to the defaults first). Whatever is missing or wrong keeps its default and adds
// a warning; it never fails.
void parseIni(const char* text, size_t len, Config& c);
// A numpad key name ("Num9", "Numpad9", "NumMultiply", "Num*", "NumDivide", "Num/", any case) as a virtual-key code.
// 0 for anything else. Num-, Num+ and Num. are known (so the warning can name them) but refused: see keyRefusal.
int vkFromName(const char* name);
// Why a key from the ini is not taken, or null when it is fine.
const char* keyRefusal(int vk);
// A note for the log about a key that is taken but shared with something else while that is open, or null.
const char* keyNote(int vk);
// The name of a virtual-key code for the log ("Num9", or "0x24" when it has no name here).
const char* vkName(int vk, char* buf, size_t cap);

}  // namespace hk

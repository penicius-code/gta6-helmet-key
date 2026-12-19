// HelmetKey - ini and key names. No Windows headers, no game: see hk_core.h.
#include "hk_core.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace hk {
namespace {

char lower(char c) { return c >= 'A' && c <= 'Z' ? char(c + 32) : c; }
bool same(const char* a, const char* b) {
    for (; *a && *b; ++a, ++b)
        if (lower(*a) != lower(*b)) return false;
    return !*a && !*b;
}

struct KeyName {
    const char* name;
    int vk;
};
// Every spelling the ini accepts. The three radio keys are listed so that a warning can say why they are refused.
const KeyName kKeys[] = {
    {"NumMultiply", kVkMultiply}, {"NumpadMultiply", kVkMultiply}, {"Num*", kVkMultiply},
    {"NumDivide", kVkDivide},     {"NumpadDivide", kVkDivide},     {"Num/", kVkDivide},
    {"NumSubtract", kVkSubtract}, {"NumpadSubtract", kVkSubtract}, {"Num-", kVkSubtract},
    {"NumAdd", kVkAdd},           {"NumpadAdd", kVkAdd},           {"Num+", kVkAdd},
    {"NumDecimal", kVkDecimal},   {"NumpadDecimal", kVkDecimal},   {"Num.", kVkDecimal},
};

void warn(Config& c, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void warn(Config& c, const char* fmt, ...) {
    if (c.warnings >= kMaxWarnings) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(c.warning[c.warnings], sizeof(c.warning[0]), fmt, args);
    va_end(args);
    ++c.warnings;
}

// "1", "on", "yes", "true" / "0", "off", "no", "false". -1 for anything else.
int boolValue(const char* v) {
    if (same(v, "1") || same(v, "on") || same(v, "yes") || same(v, "true")) return 1;
    if (same(v, "0") || same(v, "off") || same(v, "no") || same(v, "false")) return 0;
    return -1;
}

bool isSpace(char ch) { return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n'; }
// Trims both ends in place; returns the start.
char* trim(char* s) {
    while (isSpace(*s)) ++s;
    size_t n = strlen(s);
    while (n && isSpace(s[n - 1])) s[--n] = 0;
    return s;
}

}  // namespace

void setDefaults(Config& c) { c = Config{}; }

int vkFromName(const char* name) {
    if (!name || !*name) return 0;
    for (const KeyName& k : kKeys)
        if (same(name, k.name)) return k.vk;
    // Num0..Num9 and Numpad0..Numpad9: the prefix, then exactly one digit.
    const char* digit = nullptr;
    if (lower(name[0]) == 'n' && lower(name[1]) == 'u' && lower(name[2]) == 'm') {
        digit = name + 3;
        if (lower(digit[0]) == 'p' && lower(digit[1]) == 'a' && lower(digit[2]) == 'd') digit += 3;
    }
    if (digit && digit[0] >= '0' && digit[0] <= '9' && digit[1] == 0) return kVkNum0 + (digit[0] - '0');
    return 0;
}

const char* keyRefusal(int vk) {
    if (vk == kVkSubtract || vk == kVkAdd || vk == kVkDecimal) return "Num-, Num+ and Num. are the radio volume keys (RadioVolume)";
    if ((vk >= kVkNum0 && vk <= kVkNum9) || vk == kVkMultiply || vk == kVkDivide) return nullptr;
    return "only Num0 to Num9, NumMultiply (*) and NumDivide (/) can be used";
}

const char* keyNote(int vk) {
    // Octane 2.0.0 (src/menu.cpp) moves through its menu with Num8/2/4/6, selects with Num5 and goes back with Num0,
    // and only while that menu is open.
    if (vk == kVkNum0 || vk == kVkNum0 + 2 || vk == kVkNum0 + 4 || vk == kVkNum0 + 5 || vk == kVkNum0 + 6 || vk == kVkNum0 + 8)
        return "Octane also uses this key while its menu is open";
    return nullptr;
}

const char* vkName(int vk, char* buf, size_t cap) {
    if (vk >= kVkNum0 && vk <= kVkNum9) snprintf(buf, cap, "Num%d", vk - kVkNum0);
    else if (vk == kVkMultiply) snprintf(buf, cap, "NumMultiply");
    else if (vk == kVkDivide) snprintf(buf, cap, "NumDivide");
    else snprintf(buf, cap, "0x%02X", vk & 0xFF);
    return buf;
}

void parseIni(const char* text, size_t len, Config& c) {
    setDefaults(c);
    if (!text) return;
    if (len >= 3 && uint8_t(text[0]) == 0xEF && uint8_t(text[1]) == 0xBB && uint8_t(text[2]) == 0xBF) text += 3, len -= 3;
    char section[32] = "";
    size_t at = 0;
    int lineNo = 0;
    while (at < len) {
        size_t end = at;
        while (end < len && text[end] != '\n') ++end;
        ++lineNo;
        char line[320];
        const size_t n = end - at < sizeof(line) - 1 ? end - at : sizeof(line) - 1;
        memcpy(line, text + at, n);
        line[n] = 0;
        at = end + 1;
        // A comment starts at ';' or '#' at the start of the line or after a blank.
        for (size_t i = 0; line[i]; ++i)
            if ((line[i] == ';' || line[i] == '#') && (i == 0 || isSpace(line[i - 1]))) {
                line[i] = 0;
                break;
            }
        char* s = trim(line);
        if (!*s) continue;
        if (*s == '[') {
            char* close = strchr(s, ']');
            if (!close || close[1] != 0) {
                warn(c, "line %d: \"%.60s\" is not a section name: ignored", lineNo, s);
                continue;
            }
            *close = 0;
            snprintf(section, sizeof(section), "%s", trim(s + 1));
            if (!same(section, "keys") && !same(section, "options")) warn(c, "line %d: unknown section [%.40s]: its lines are ignored", lineNo, section);
            continue;
        }
        char* eq = strchr(s, '=');
        if (!eq) {
            warn(c, "line %d: \"%.60s\" has no '=': ignored", lineNo, s);
            continue;
        }
        *eq = 0;
        char* key = trim(s);
        char* value = trim(eq + 1);
        if (same(section, "keys") && same(key, "toggle")) {
            const int vk = vkFromName(value);
            const char* why = vk ? keyRefusal(vk) : "it is not a key name this plugin knows";
            if (why) warn(c, "line %d: toggle = %.40s is not used (%s): keeping the default", lineNo, value, why);
            else c.vkToggle = vk;
        } else if (same(section, "options") && (same(key, "apply_now") || same(key, "messages") || same(key, "save"))) {
            const int b = boolValue(value);
            if (b < 0) warn(c, "line %d: %s = %.40s is neither 1 nor 0: keeping the default", lineNo, key, value);
            else if (same(key, "apply_now")) c.applyNow = b == 1;
            else if (same(key, "messages")) c.messages = b == 1;
            else c.save = b == 1;
        } else if (same(section, "keys") || same(section, "options")) {
            warn(c, "line %d: unknown setting \"%.40s\" in [%s]: ignored", lineNo, key, section);
        } else if (!*section) {
            warn(c, "line %d: \"%.40s\" comes before any section: ignored", lineNo, key);
        }
    }
}

}  // namespace hk

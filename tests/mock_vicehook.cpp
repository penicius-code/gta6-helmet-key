// Offline tests: a stand-in ViceHook.dll. It has no behaviour of its own: every export forwards to the table the
// test program installs (mockInstall). Built three times: with every export HelmetKey looks up, without the two
// optional ones (MOCK_NO_OPTIONAL: an older ViceHook), and without a required one (MOCK_NO_REQUIRED).
#include "mock_api.h"

static MockTable g{};

#define EXPORT extern "C" __declspec(dllexport)

EXPORT void mockInstall(const MockTable* table) { g = *table; }

EXPORT void scriptRegister(HMODULE m, void (*f)()) { g.scriptRegister(m, f); }
EXPORT void scriptUnregister(HMODULE m) { g.scriptUnregister(m); }
EXPORT void scriptWait(DWORD ms) { g.scriptWait(ms); }
EXPORT void nativeInit(uint64_t id) { g.nativeInit(id); }
EXPORT void nativePush64(uint64_t cell) { g.nativePush64(cell); }
EXPORT uint64_t* nativeCall() { return g.nativeCall(); }
EXPORT BOOL nativeExists(uint64_t id) { return g.nativeExists(id); }
EXPORT void keyboardHandlerRegister(KeyboardHandler h) { g.keyboardHandlerRegister(h); }
EXPORT void keyboardHandlerUnregister(KeyboardHandler h) { g.keyboardHandlerUnregister(h); }
#ifndef MOCK_NO_REQUIRED
EXPORT void showNotification(const char* text) { g.showNotification(text); }
#endif
EXPORT uint32_t getGameVersion() { return g.getGameVersion(); }
EXPORT uint32_t getHookVersion() { return g.getHookVersion(); }
EXPORT void* getGameBase() { return g.getGameBase(); }
#ifndef MOCK_NO_OPTIONAL
EXPORT BOOL gameInView() { return g.gameInView(); }
EXPORT int autosaveRunning() { return g.autosaveRunning(); }
#endif

BOOL APIENTRY DllMain(HMODULE, DWORD, LPVOID) { return TRUE; }

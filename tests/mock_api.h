// Offline tests: the functions of ViceHook.dll that HelmetKey looks up, as a table the test program fills in.
// mock_vicehook.cpp builds a stand-in ViceHook.dll that forwards each export to this table.
#pragma once
#include <windows.h>

#include <cstdint>

using KeyboardHandler = void (*)(DWORD key, WORD repeats, BYTE scanCode, BOOL isExtended, BOOL isWithAlt, BOOL wasDownBefore,
                                 BOOL isUpNow);

struct MockTable {
    void (*scriptRegister)(HMODULE, void (*)());
    void (*scriptUnregister)(HMODULE);
    void (*scriptWait)(DWORD);
    void (*nativeInit)(uint64_t);
    void (*nativePush64)(uint64_t);
    uint64_t* (*nativeCall)();
    BOOL (*nativeExists)(uint64_t);
    void (*keyboardHandlerRegister)(KeyboardHandler);
    void (*keyboardHandlerUnregister)(KeyboardHandler);
    void (*showNotification)(const char*);
    uint32_t (*getGameVersion)();
    uint32_t (*getHookVersion)();
    void* (*getGameBase)();
    BOOL (*gameInView)();
    int (*autosaveRunning)();
};

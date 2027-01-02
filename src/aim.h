#pragma once
#include "settings.h"
#include <windows.h>
#include <xinput.h>
#include <atomic>
#include <bit>
#include <mutex>

namespace aim {
// The camera job consumes the most recent input without blocking on a pad.
inline std::atomic<bool> held{};
inline bool active() { return held.load(std::memory_order_relaxed); }

inline bool trigger() {
    using Read = DWORD (WINAPI*)(DWORD, XINPUT_STATE*);
    static Read read{};
    static ULONGLONG retry[XUSER_MAX_COUNT]{};
    const auto now = GetTickCount64();
    for (DWORD i = 0; i < XUSER_MAX_COUNT; ++i) {
        if (now < retry[i]) continue;
        if (!read) {
            // Use the game's loaded XInput implementation. Keep a reference
            // for the lifetime of the proxy so the function stays callable.
            for (auto dll : {L"xinput1_4.dll", L"xinput1_3.dll", L"xinput9_1_0.dll"}) {
                HMODULE module{};
                if (GetModuleHandleExW(0, dll, &module)) {
                    read = std::bit_cast<Read>(GetProcAddress(module, "XInputGetState"));
                    if (read) break;
                    FreeLibrary(module);
                }
            }
            if (!read) {
                for (auto& next : retry) next = now + 2000;
                break;
            }
        }
        XINPUT_STATE state{};
        if (read(i, &state) != ERROR_SUCCESS) retry[i] = now + 2000;
        else if (state.Gamepad.bLeftTrigger > XINPUT_GAMEPAD_TRIGGER_THRESHOLD) return true;
    }
    return false;
}

inline void poll(const settings::Settings& s) {
    static std::mutex lock;
    std::unique_lock guard(lock, std::try_to_lock);
    if (!guard) return;
    DWORD pid{};
    if (s.headTracking && s.enabled && s.independent && s.separation > 0 && s.holdAim)
        GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    held.store(pid == GetCurrentProcessId() &&
        ((GetAsyncKeyState(VK_RBUTTON) & 0x8000) || trigger()), std::memory_order_relaxed);
}
} // namespace aim

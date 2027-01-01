#pragma once
#include <string_view>

namespace flip {
// Quiver applies its launch-time VSync choice downstream of our DXGI
// wrapper. Mirror only an unambiguous Off choice, never force tearing.
constexpr bool syncOff(std::string_view dxvk, std::string_view vkd3d) {
    auto trim = [](std::string_view s) {
        const auto start = s.find_first_not_of(" \r\n\t");
        if (start == s.npos) return std::string_view{};
        return s.substr(start, s.find_last_not_of(" \r\n\t") - start + 1);
    };
    vkd3d = trim(vkd3d);
    if (!vkd3d.empty() && vkd3d != "IMMEDIATE") return false;
    bool disabled = vkd3d == "IMMEDIATE";
    while (!dxvk.empty()) {
        const auto end = dxvk.find(';');
        auto entry = trim(dxvk.substr(0, end));
        dxvk.remove_prefix(end == dxvk.npos ? dxvk.size() : end + 1);
        if (entry.empty()) continue;
        const auto eq = entry.find('=');
        if (eq == entry.npos || entry.find_first_of("\r\n[]") != entry.npos) return false;
        auto key = trim(entry.substr(0, eq));
        auto value = trim(entry.substr(eq + 1));
        if (key == "dxgi.syncInterval") {
            if (value != "0") return false;
            disabled = true;
        }
        if (key == "dxvk.tearFree" && value != "False") return false;
    }
    return disabled;
}

struct SyncPolicy {
    bool launchOff, prepared, virtualized, fullPresent, sdr, nativeGenerationOff;
    constexpr bool overrideInterval(unsigned interval, unsigned flags) const {
        return launchOff && prepared && virtualized && fullPresent && sdr &&
               nativeGenerationOff && interval == 1 && flags == 0;
    }
};
}

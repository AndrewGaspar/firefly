#pragma once
#include <algorithm>
#include <charconv>
#include <string_view>
#include <cmath>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>

namespace head {
struct Point {
    float x{}, y{}, z{};
    bool operator==(const Point&) const = default;
};

// hypxr-eyes v1, as used by Pharos. Coordinates are metres from the panel
// centre, +X right, +Y up and +Z towards the viewer. Never use the source
// label or compare the writer's Linux timestamp to a Windows clock.
struct Page {
    uint32_t magic, version, sequence, flags;
    int64_t target;
    Point left, right;
    char source[64];
};
static_assert(sizeof(Page) == 112 && offsetof(Page, left) == 24 && offsetof(Page, source) == 48);

struct Sample {
    uint32_t sequence;
    bool tracked;
    Point midpoint;
};
inline bool plausible(Point p) { return std::abs(p.x) <= 2 && std::abs(p.y) <= 2 && p.z >= .1f && p.z <= 5; }
inline std::optional<Sample> snapshot(const Page* page) {
    if (!page) return {};
    // A single writer publishes even versions. A busy writer must never
    // block camera setup or combine the two sides of different readings.
    for (int attempt = 0; attempt < 16; ++attempt) {
        const auto before = __atomic_load_n(&page->sequence, __ATOMIC_ACQUIRE);
        if (before & 1) continue;
        if (__atomic_load_n(&page->magic, __ATOMIC_ACQUIRE) != 0x53455948 ||
            __atomic_load_n(&page->version, __ATOMIC_RELAXED) != 1)
            return {};
        const auto tracked = (__atomic_load_n(&page->flags, __ATOMIC_RELAXED) & 1) != 0;
        const Point a = page->left, b = page->right;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (before != __atomic_load_n(&page->sequence, __ATOMIC_RELAXED)) continue;
        if (!plausible(a) || !plausible(b)) return {};
        // A sleeping panel can report two coincident placeholder eyes.
        // Keep the midpoint even on narrow readings. Never derive stereo
        // strength or the game's eye baseline from this measurement.
        const auto span = std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
        if (!(span > .001f && span <= .2f)) return {};
        return Sample{before, tracked, {(a.x + b.x) * .5f, (a.y + b.y) * .5f, (a.z + b.z) * .5f}};
    }
    return {};
}

// Linux /proc/self/status lists real, effective, saved and filesystem UIDs.
// Use only the effective UID of a complete, well-formed line.
inline std::string userRuntime(std::string_view status) {
    while (!status.empty()) {
        const auto end = status.find('\n');
        if (end == std::string_view::npos) break;
        auto line = status.substr(0, end);
        status.remove_prefix(end + 1);
        if (!line.starts_with("Uid:")) continue;
        line.remove_prefix(4);
        uint32_t ids[4]{};
        for (auto& id : ids) {
            const auto start = line.find_first_not_of(" \t");
            if (start == 0 || start == std::string_view::npos) return {};
            line.remove_prefix(start);
            auto result = std::from_chars(line.data(), line.data() + line.size(), id);
            if (result.ec != std::errc{} || id == UINT32_MAX) return {};
            line.remove_prefix(result.ptr - line.data());
        }
        if (line.find_first_not_of(" \t") != std::string_view::npos) return {};
        return "/run/user/" + std::to_string(ids[1]);
    }
    return {};
}

// A lab namespace must never fall through to the desktop sensor page.
// Accept only Quiver's own run path, not a user-supplied alternate file.
inline std::string pagePath(bool lab, bool runPage, std::string runDir, const std::string& runtime) {
    if (lab) {
        if (!runPage) return "/lab/hypxr-eyes";
        std::replace(runDir.begin(), runDir.end(), '\\', '/');
        if (runDir.starts_with("Z:") || runDir.starts_with("z:")) runDir.erase(0, 2);
        constexpr auto prefix = "/lab/runs/r";
        if (!runDir.starts_with(prefix)) return {};
        auto digits = runDir.substr(std::strlen(prefix));
        if (digits.empty() || digits.size() > 12 ||
            digits.find_first_not_of("0123456789") != std::string::npos)
            return {};
        return runDir + "/hypxr-eyes";
    }
    if (runPage || !runtime.starts_with('/') || runtime.size() <= 1 || runtime.ends_with('/') ||
        runtime.find_first_of("\\:") != std::string::npos || runtime.find("//") != std::string::npos ||
        runtime.find("/../") != std::string::npos || runtime.ends_with("/..") ||
        runtime.find("/./") != std::string::npos || runtime.ends_with("/."))
        return {};
    return runtime + "/hypxr-eyes";
}
} // namespace head

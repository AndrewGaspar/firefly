#include "audio.h"
#include "log.h"

#include <windows.h>
#include <MinHook.h>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>

namespace audio {
namespace {
constexpr bool first = std::string_view(MOD_ID) == "firefly";
struct Layout {
    DWORD timestamp, imageSize, api, signature, mixerCall;
};
constexpr Layout builds[] = {
    {0x685bebe1, 0x8451000, 0x0ee2c80, 0xdbbe8b64, 0x22fabc2},
    {0x685bf099, 0x844b000, 0x0ee3c40, 0xf9528e7f, 0x22f6a12},
    {0x687df976, 0x9a68000, 0x263bdc0, 0x73a469ba, 0x1a9b56c},
    {0x687dfaa4, 0x9aa0000, 0x2671660, 0x6a928a6c, 0x1abbe2c}
};

struct Applied {
    float scale, native;
};
static_assert(std::atomic<Applied>::is_always_lock_free);
struct Channel {
    const char* name;
    std::atomic<float> scale{1.f};
    std::atomic<Applied> used{Applied{-1.f, 0.f}};
    float reported = -1.f;
};
Channel master{"master"}, sfx{"sfx"}, music{"music"}, dialog{"dialog"}, movie{"movie"};
std::atomic<bool> installed;
void (*original)(unsigned, float);
const void* mixerReturn;

constexpr Channel* channel(unsigned slot) {
    switch (slot) {
        case 64: return &master;
        case 0: case 4: return &sfx;
        case 14: return first ? &sfx : nullptr;
        case 1: case 10: return &music;
        case 2: case 6: return &dialog;
        case 3: case 5: return &movie;
        default: return nullptr;
    }
}
static_assert(channel(64) == &master && channel(0) == channel(4) &&
              channel(1) == channel(10) && channel(2) == channel(6) &&
              channel(3) == channel(5) && channel(14) == (first ? &sfx : nullptr));
static_assert(!channel(7) && !channel(8) && !channel(9) && !channel(13) &&
              !channel(15) && !channel(16) && !channel(17) && !channel(63));

constexpr float adjusted(float native, float scale) {
    if (scale >= 0 && scale < 1 && native > 0 && std::isfinite(native)) return native * scale;
    return native;
}
static_assert(adjusted(.25f, .5f) == .125f && adjusted(.75f, 0) == 0 &&
              adjusted(0, .5f) == 0 && adjusted(.75f, 1) == .75f &&
              adjusted(.75f, 2) == .75f && adjusted(.75f, -1) == .75f);

// The other two calls to snd_SetMasterVolume are outside the mix loop.
// Avoid locks, file access and preference writes on this path.
void attenuate(unsigned slot, float value) {
    if (__builtin_return_address(0) == mixerReturn) {
        if (auto* c = channel(slot)) {
            const float scale = c->scale.load(std::memory_order_relaxed);
            // Only report primary channel gains. No access to audio samples.
            if (slot <= 3 || slot == 64)
                c->used.store({scale, value}, std::memory_order_relaxed);
            value = adjusted(value, scale);
        }
    }
    original(slot, value);
}

bool install(BYTE* base, const Layout& b) {
    const auto* call = base + b.mixerCall;
    int32_t offset;
    std::memcpy(&offset, call + 1, sizeof offset);
    if (*call != 0xe8 || int64_t(b.mixerCall) + 5 + offset != b.api) return false;
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < 162; ++i) hash = (hash ^ base[b.api + i]) * 16777619u;
    if (hash != b.signature) return false;
    mixerReturn = call + 5;
    auto status = MH_Initialize();
    if (status == MH_OK || status == MH_ERROR_ALREADY_INITIALIZED)
        status = MH_CreateHook(base + b.api, reinterpret_cast<void*>(&attenuate),
                               reinterpret_cast<void**>(&original));
    if (status == MH_OK) status = MH_EnableHook(base + b.api);
    if (status != MH_OK) modLog("Audio mixer hook: %s", MH_StatusToString(status));
    return status == MH_OK;
}
}

void setGains(float overall, float effects, float score, float speech, float cinematic) {
    master.scale = overall;
    sfx.scale = effects;
    music.scale = score;
    dialog.scale = speech;
    movie.scale = cinematic;
}

void report() {
    for (auto* c : {&master, &sfx, &music, &dialog, &movie}) {
        const auto [scale, native] = c->used.load(std::memory_order_relaxed);
        if (scale != c->reported) {
            c->reported = scale;
            modLog("Audio %s scale=%.3f native=%.5f effective=%.5f",
                   c->name, scale, native, adjusted(native, scale));
        }
    }
}

bool available() { return installed; }

void init() {
    auto* base = reinterpret_cast<BYTE*>(GetModuleHandleW(nullptr));
    auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
    auto* pe = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
    for (size_t i = 0; i < std::size(builds); ++i) {
        const auto& b = builds[i];
        if ((i < 2) != first || b.timestamp != pe->FileHeader.TimeDateStamp ||
            b.imageSize != pe->OptionalHeader.SizeOfImage) continue;
        installed = install(base, b);
        break;
    }
    modLog("Audio mixer hook: available=%d", int(available()));
}
}

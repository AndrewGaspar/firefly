#include "clock_pair.h"
#include "clock_step.h"
#include "log.h"
#include <windows.h>
#include <MinHook.h>
#include <cstring>
#include <mutex>

namespace gameclock {
namespace {
using Byte = unsigned char;
using Advance = void (*)(Byte*, float);
Byte* image;
Advance advance;
bool trace;
constexpr unsigned first = 0x60, stride = 0x78;
Layout layout;

template<class T>
T read(const Byte* p, size_t address) {
    T result;
    std::memcpy(&result, p + address, sizeof result);
    return result;
}

bool matches(unsigned rva, unsigned length, uint32_t signature) {
    uint32_t h = 2166136261u;
    for (unsigned i = 0; i < length; ++i)
        h = (h ^ image[rva + i]) * 16777619u;
    return h == signature;
}

std::mutex mutex;
PairClock state;

// A single engine job advances ten clocks, then publishes its scene record.
// Advancing by zero lets the original engine maintain its previous-time,
// pause, delta and fractional tick fields. Return the elapsed interval on
// the next left tick so a pair consumes both frames' wall time.
void onAdvance(Byte* clock, float delta) {
    if (__builtin_return_address(0) != image + layout.returnSite)
        return advance(clock, delta);
    const auto* ctx = read<const Byte*>(image, layout.ctxPointerRva);
    const auto offset = uintptr_t(clock) - uintptr_t(ctx) - first;
    if (!ctx || offset >= PairClock::slots * stride || offset % stride)
        return advance(clock, delta);
    const unsigned i = unsigned(offset / stride);
    const auto number = read<Tick>(ctx, 0x40);
    std::lock_guard lock(mutex);
    if (i == 0)
        state.begin(number, eyes::begin(number));
    advance(clock, state.step(number, i, delta));
    if (state.valid)
        state.advanced(i, read<Tick>(clock, 0x10), read<float>(clock, 0x20));
}
}

void prepared(const void* record) {
    if (!image || !record) return;
    const auto* frame = static_cast<const Byte*>(record);
    const auto number = read<Tick>(frame, 0);
    const auto* ctx = read<const Byte*>(image, layout.ctxPointerRva);
    if (!ctx) return;
    const Tick time = read<Tick>(frame, layout.gameTimeOffset), other = read<Tick>(frame, layout.otherTimeOffset);
    const float dt = read<float>(frame, layout.gameTimeOffset + 0x10), otherDt = read<float>(frame, layout.otherTimeOffset + 0x10);
    eyes::Frame f;
    bool valid;
    {
        std::lock_guard lock(mutex);
        f = state.current;
        if (!f.stereo) return;
        valid = state.prepared(number, time, dt, other, otherDt);
    }
    if (trace)
        modLog("pair-clock frame=%llu pair=%llu eye=%u time=%llu dt=%.9g other=%llu otherdt=%.9g sim=%llu valid=%u",
               number, f.pair, f.eye, time, dt, other, otherDt, read<Tick>(ctx, 0x48), unsigned(valid));
    if (!valid) eyes::cancel(number);
}

bool install() {
    return install({0x685bebe1, 0x8451000, 0x1f9f13d, 0x40, 0x52e64c77,
                    0x200d410, 0xd2, 0xe3c95c0f, 0x1f9f176, 0x6433108, 0x6910, 0x6988});
}

bool install(const Layout& profile) {
    layout = profile;
    image = reinterpret_cast<Byte*>(GetModuleHandleW(nullptr));
    const auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(image);
    const auto* pe = reinterpret_cast<IMAGE_NT_HEADERS64*>(image + dos->e_lfanew);
    if (pe->FileHeader.TimeDateStamp != layout.imageTime ||
        pe->OptionalHeader.SizeOfImage != layout.imageSize ||
        !matches(layout.loop, layout.loopLen, layout.loopHash) ||
        !matches(layout.tick, layout.tickLen, layout.tickHash)) {
        image = nullptr;
        return false;
    }
    char value[2]{};
    trace = GetEnvironmentVariableA("QUIVER_LAB", nullptr, 0) &&
            GetEnvironmentVariableA("QUIVER_PAIR_TRACE", value, 2) == 1 && value[0] == '1';
    auto status = MH_CreateHook(image + layout.tick, reinterpret_cast<void*>(&onAdvance),
                                reinterpret_cast<void**>(&advance));
    if (status == MH_OK) status = MH_EnableHook(image + layout.tick);
    modLog("Pair clock hook: %s", MH_StatusToString(status));
    if (status != MH_OK) image = nullptr;
    return status == MH_OK;
}
}

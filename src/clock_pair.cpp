#include "clock_pair.h"
#include "clock_step.h"
#include "renderer_pause.h"
#include "log.h"
#include <windows.h>
#include <MinHook.h>
#include <cstring>
#include <mutex>
#include <string_view>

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

constexpr bool partOne = std::string_view(MOD_ID) == "firefly";
RendererPause rendererPause;

// The sole caller in the layer mixer relies on a private calling convention.
// Replacing it with a C++ function would clobber live RCX, RDX, R8 and XMM
// registers. The original test only changes AL, XMM0 and condition flags.
// MinHook's trampoline includes the original CALL and resumes after it.
extern "C" {
alignas(8) uintptr_t fireflyResumeClock{};
void* fireflyPauseTrampoline{};
void* fireflyAfterPause{};
}
__attribute__((naked, noinline)) void previousPause() {
    __asm__ volatile (
        "cmpq %rcx, fireflyResumeClock(%rip)\n\t"
        "jne 1f\n\t"
        "cmpl $0, 0x20(%rcx)\n\t"
        "jle 1f\n\t"
        "cmpl $0, 0x24(%rcx)\n\t"
        "jne 1f\n\t"
        "vmovss 0x24(%rcx), %xmm0\n\t"
        "xor %al, %al\n\t"
        "jmp *fireflyAfterPause(%rip)\n\t"
        "1: jmp *fireflyPauseTrampoline(%rip)");
}

bool installRendererPause() {
    constexpr unsigned call = 0x1f0387b;
    if (layout.imageTime != 0x685bebe1 || layout.imageSize != 0x8451000 ||
        layout.ctxPointerRva != 0x6433108 ||
        !matches(0x1f03780, 0x171f, 0xf9ae4539) ||
        !matches(0x1f090fc, 0x17, 0x02bf472c))
        return false;
    fireflyAfterPause = image + call + 5;
    auto status = MH_CreateHook(image + call, reinterpret_cast<void*>(&previousPause),
                                &fireflyPauseTrampoline);
    if (status == MH_OK)
        status = MH_EnableHook(image + call);
    return status == MH_OK;
}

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
    if (i == 0) {
        if constexpr (partOne) {
            __atomic_store_n(&fireflyResumeClock, 0, __ATOMIC_RELEASE);
            if (!state.valid)
                rendererPause = {};
        }
        state.begin(number, eyes::begin(number));
    }
    advance(clock, state.step(number, i, delta));
    if (state.valid)
        state.advanced(i, read<Tick>(clock, 0x10), read<float>(clock, 0x20));
    if constexpr (partOne) {
        if (i + 1 == PairClock::slots) {
            const auto* game = ctx + first + stride;
            if (rendererPause.update(state, uintptr_t(game), read<Tick>(game, 0x10),
                                     read<float>(game, 0x20), read<float>(game, 0x24)))
                __atomic_store_n(&fireflyResumeClock, uintptr_t(game), __ATOMIC_RELEASE);
        }
    }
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
    if constexpr (partOne) {
        if (!installRendererPause()) {
            modLog("Renderer pause check unavailable, disabling independent views");
            image = nullptr;
            return false;
        }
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

#include "clock_pair.h"
#include "clock_step.h"
#include "renderer_pause.h"
#include "script_requests.h"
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

// Part I's pause test inside the mixer has a private calling convention.
// Replacing it with a C++ function would clobber live RCX, RDX, R8 and XMM
// registers. The original test only changes AL, XMM0 and condition flags.
// MinHook's trampoline includes the original CALL and resumes after it.
extern "C" {
alignas(8) uintptr_t rendererResumeClock{};
void* pauseTrampoline{};
}
__attribute__((naked, noinline)) void previousPause() {
    if constexpr (partOne)
        __asm__ volatile (
            "cmpq %rcx, rendererResumeClock(%rip)\n\t"
            "jne 1f\n\t"
            "cmpl $0, 0x20(%rcx)\n\t"
            "jle 1f\n\t"
            "cmpl $0, 0x24(%rcx)\n\t"
            "jne 1f\n\t"
            "vmovss 0x24(%rcx), %xmm0\n\t"
            "xor %al, %al\n\t"
            "jmp *fireflyAfterPause(%rip)\n\t"
            "1: jmp *pauseTrampoline(%rip)");
}

// Part II inlines the previous-delta test. Its two branches join with
// R8B set to the pause flag and RAX pointing to the clock context.
// The trampoline executes xor r14d,r14d and movabs r9,script_hash,
// overwriting the scratch register and flags on both paths.
__attribute__((naked, noinline)) void previousPauseJackson() {
    __asm__ volatile (
        "lea 0xd8(%rax), %r14\n\t"
        "cmpq %r14, rendererResumeClock(%rip)\n\t"
        "jne 1f\n\t"
        "cmpl $0, 0x20(%r14)\n\t"
        "jle 1f\n\t"
        "cmpl $0, 0x24(%r14)\n\t"
        "jne 1f\n\t"
        "xor %r8b, %r8b\n\t"
        "1: jmp *pauseTrampoline(%rip)");
}

constexpr unsigned fireflyMixerSite = 0x1f03780;
using Mixer = void (*)(Byte*);
Mixer mixLayers;
ScriptRequests requests;

RenderLayer* pendingRequest(Byte* view) {
    std::lock_guard lock(mutex);
    const auto& f = state.current;
    const auto* ctx = read<const Byte*>(image, layout.ctxPointerRva);
    const int count = read<int>(view, 0x4aa10);
    if (!ctx || !state.valid || !f.stereo || state.holding != (f.eye == 1) ||
        state.visited != (1u << PairClock::slots) - 1 || read<Tick>(ctx, 0x40) != f.number ||
        !image[0x36c32be] || image[0x36655f0] || count <= 0 || count > 48) {
        requests = {};
        return nullptr;
    }
    const auto* game = ctx + first + stride;
    const bool eligible = f.eye
        ? state.deferred[1] > 0 && state.deferred[1] < 1 &&
          read<float>(game, 0x20) == 0 && read<float>(game, 0x24) > 0
        : __atomic_load_n(&rendererResumeClock, __ATOMIC_ACQUIRE) == uintptr_t(game) &&
          read<float>(game, 0x20) > 0 && read<float>(game, 0x24) == 0;
    auto* layers = reinterpret_cast<RenderLayer*>(view + 0x4aa18);
    const auto tag = eyes::frame(f.number);
    return requests.observe(tag, {layers, size_t(count)}, eligible && tag.pair == f.pair && tag.eye == f.eye);
}

// Only the main view's regular mixer call. The engine can also invoke
// the same function while loading or for a secondary view.
void onMix(Byte* view) {
    if (!image || view != image + 0x64660c0 || __builtin_return_address(0) != image + 0x11e6a46)
        return mixLayers(view);
    ScopedRequest request(pendingRequest(view));
    mixLayers(view);
}

bool installRendererPause() {
    constexpr unsigned site = partOne ? 0x1f0387b : 0x1478cbe;
    if constexpr (partOne) {
        if (layout.imageTime != 0x685bebe1 || layout.imageSize != 0x8451000 ||
            layout.ctxPointerRva != 0x6433108 ||
            !matches(fireflyMixerSite, 0x179c, 0x3e33a36c) ||
            !matches(0x11e6a34, 0xa3, 0xc53d96fe) ||
            !matches(0x1f090fc, 0x17, 0x02bf472c))
            return false;
        [[maybe_unused]] static void *volatile fireflyAfterPause asm("fireflyAfterPause");
        fireflyAfterPause = image + site + 5;
    } else {
        if (layout.imageTime != 0x687df976 || layout.imageSize != 0x9a68000 ||
            layout.ctxPointerRva != 0x4250bb8 ||
            !matches(0x1478bb0, 0x210b, 0xf7891198) ||
            !matches(0x1270a80, 0x0e, 0x9fee4a9c))
            return false;
    }
    auto detour = partOne ? &previousPause : &previousPauseJackson;
    auto status = MH_CreateHook(image + site, reinterpret_cast<void*>(detour), &pauseTrampoline);
    if (status == MH_OK)
        status = MH_EnableHook(image + site);
    if constexpr (partOne) {
        if (status == MH_OK)
            status = MH_CreateHook(image + fireflyMixerSite, reinterpret_cast<void*>(&onMix),
                                   reinterpret_cast<void**>(&mixLayers));
        if (status == MH_OK)
            status = MH_EnableHook(image + fireflyMixerSite);
    }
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
        __atomic_store_n(&rendererResumeClock, 0, __ATOMIC_RELEASE);
        if (!state.valid)
            rendererPause = {};
        state.begin(number, eyes::begin(number));
    }
    advance(clock, state.step(number, i, delta));
    if (state.valid)
        state.advanced(i, read<Tick>(clock, 0x10), read<float>(clock, 0x20));
    if (i + 1 == PairClock::slots) {
        const auto* game = ctx + first + stride;
        if (rendererPause.update(state, uintptr_t(game), read<Tick>(game, 0x10),
                                 read<float>(game, 0x20), read<float>(game, 0x24)))
            __atomic_store_n(&rendererResumeClock, uintptr_t(game), __ATOMIC_RELEASE);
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
    if (!installRendererPause()) {
        modLog("Renderer pause check unavailable, disabling independent views");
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

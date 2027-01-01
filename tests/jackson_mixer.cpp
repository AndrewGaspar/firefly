// Exercise the real Part II adapter on a synthetic clock and register state.
#define MOD_ID "jackson"
#include "../src/clock_pair.cpp"
#include <cassert>
#include <cstdio>

namespace eyes {
Frame begin(uint64_t) { return {}; }
Frame frame(uint64_t) { return {}; }
void cancel(uint64_t) {}
}
void modLog(const char*, ...) {}

extern "C" void mixerSite();
__attribute__((naked, noinline)) unsigned mix(unsigned char*, int, unsigned) {
    // The trampoline must replay both instructions and restore the flags.
    asm("push %r14; mov %rcx,%rax; .globl mixerSite; mixerSite: "
        "xor %r14d,%r14d; movabs $0xddfe72214cfd44ac,%r9; jnz 1f; "
        "test %r14,%r14; jnz 1f; cmp %rax,%rcx; jne 1f; "
        "movabs $0xddfe72214cfd44ac,%r14; cmp %r9,%r14; jne 1f; "
        "mov %r8d,%eax; pop %r14; ret; 1: mov $99,%eax; pop %r14; ret");
}

int main() {
    using namespace gameclock;
    unsigned char context[512]{};
    auto* slot = context + first + stride;
    auto* site = reinterpret_cast<void*>(mixerSite);
    assert(MH_Initialize() == MH_OK);
    assert(MH_CreateHook(site, reinterpret_cast<void*>(&previousPauseJackson), &pauseTrampoline) == MH_OK);
    assert(MH_EnableHook(site) == MH_OK);
    const auto expected = uintptr_t(slot);
    for (auto armed : {uintptr_t(0), expected, expected + stride}) {
        __atomic_store_n(&rendererResumeClock, armed, __ATOMIC_RELEASE);
        for (float dt : {0.f, .03f, -.03f}) {
            for (float previous : {0.f, .03f}) {
                std::memcpy(slot + 0x20, &dt, sizeof dt);
                std::memcpy(slot + 0x24, &previous, sizeof previous);
                bool release = armed == expected && dt > 0 && previous == 0;
                assert(mix(context, 0, 0) == 0);
                assert(mix(context, 0, 0x4201) == (release ? 0x4200u : 0x4201u));
            }
        }
    }
    assert(MH_RemoveHook(site) == MH_OK);
    assert(MH_Uninitialize() == MH_OK);
    std::puts("Jackson mixer register and pause checks passed");
}

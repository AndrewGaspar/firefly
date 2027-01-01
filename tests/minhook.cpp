// Synthetic x64 assembly fixes instruction boundaries regardless of compiler.
// Keep AVX in the unexecuted tail if the test host lacks it.
#include <windows.h>
#include <MinHook.h>
#include <cassert>
#include <cstdio>

using Function = int (*)(int);
static Function original;
static int replacement(int input) { return original(input) + 42; }

__attribute__((naked, noinline)) int vexTail(int) {
    asm("mov %ecx,%eax; add $1,%eax; nop; vzeroupper; ret");
}
__attribute__((naked, noinline)) int vexInside(int) {
    asm("mov %ecx,%eax; vzeroupper; ret");
}
__attribute__((naked, noinline)) int earlyReturn(int) {
    asm("mov %ecx,%eax; ret; nop; nop");
}
__attribute__((naked, noinline)) int shortBranch(int) {
    asm("test %ecx,%ecx; jz 1f; mov %ecx,%eax; ret; 1: mov $7,%eax; ret");
}

static void verify(Function fn, int zero, int one, bool run = true) {
    auto* target = reinterpret_cast<void*>(fn);
    assert(MH_CreateHook(target, reinterpret_cast<void*>(replacement),
                         reinterpret_cast<void**>(&original)) == MH_OK);
    assert(MH_EnableHook(target) == MH_OK);
    if (run) {
        assert(fn(0) == zero + 42 && fn(1) == one + 42);
        assert(original(0) == zero && original(1) == one);
    }
    assert(MH_RemoveHook(target) == MH_OK);
    if (run) assert(fn(0) == zero && fn(1) == one);
}

int main() {
    assert(MH_Initialize() == MH_OK);
    verify(vexTail, 1, 2, __builtin_cpu_supports("avx"));
    assert(MH_CreateHook(reinterpret_cast<void*>(vexInside), reinterpret_cast<void*>(replacement),
                         nullptr) == MH_ERROR_UNSUPPORTED_FUNCTION);
    verify(shortBranch, 7, 1);
    verify(earlyReturn, 0, 1);
    assert(MH_Uninitialize() == MH_OK);
    std::puts("MinHook boundary tests passed");
}

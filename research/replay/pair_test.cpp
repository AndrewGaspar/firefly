// Descriptor propagation needs only the D3D12 declarations. No GPU or game.
#include "pair.h"
#include <cassert>

using replay::Eye;
using replay::Pair;
namespace {
std::map<UINT64, UINT64> assigned;
unsigned copies;
void STDMETHODCALLTYPE cbv(Pair::Device *, const Pair::Cbv *view, Pair::Cpu dst) {
    assigned[dst.ptr] = view->BufferLocation;
}
void STDMETHODCALLTYPE copy(Pair::Device *, UINT n, Pair::Cpu to, Pair::Cpu,
                            D3D12_DESCRIPTOR_HEAP_TYPE type) {
    assert(type == Pair::type);
    copies += n;
    for (UINT k = 0; k < n; k++)
        assigned.erase(to.ptr + 32 * k);
}
} // namespace
int main() {
    Pair p;
    p.makeCbv = cbv;
    p.copyRange = copy;
    p.step = 32;
    p.span = 256;
    p.ready = true;
    std::array<unsigned char, Pair::bytes * 4> other{};
    p.mapped = other.data();
    p.uploadGpu = 0x200000;
    std::array<unsigned char, Pair::bytes> original{};
    Eye eye{};
    eye.source.matrices[1] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    eye.target = eye.source;
    eye.target.matrices[1][12] -= .032f;
    std::memcpy(original.data(), eye.source.matrices[1].data(), 64);
    for (unsigned i = 0; i < 3; ++i) {
        auto &bank = p.banks[i];
        bank.cpuBase = 0x1000 + i * 0x1000;
        bank.cpuCopy = bank.cpuBase + 0x400;
        assert(p.visible({bank.cpuBase}));
        assert(!p.visible({bank.cpuBase + p.span}));
        Pair::Cbv desc{0x600000 + i * Pair::bytes, Pair::bytes};
        p.descriptor(&desc, {0x8000});
        if (i == 0)
            assert(p.write(desc.BufferLocation, original.data(), eye, Pair::bytes));
        p.copy({bank.cpuBase}, {0x8000}, 1);
        if (i != 0)
            assert(p.write(desc.BufferLocation, original.data(), eye, Pair::bytes));
        auto expected = p.uploadGpu + i * Pair::bytes;
        assert(assigned.at(bank.cpuCopy) == expected);
        assert(!std::memcmp(p.mapped + i * Pair::bytes, eye.target.matrices[1].data(), 64));
        p.report(nullptr, i + 1, 32);
        assert(p.active);
    }
    // Overwriting a descriptor cancels an unfilled camera association.
    Pair::Cbv delayed{0x700000, Pair::bytes};
    p.descriptor(&delayed, {0x8100});
    p.copy({0x1000}, {0x8100}, 1);
    p.copy({0x1000}, {0x9100}, 1);
    assert(p.write(delayed.BufferLocation, original.data(), eye, Pair::bytes));
    assert(!assigned.contains(0x1400));
    assert(copies == 5 && p.slots.size() == 4);
    p.report(nullptr, 4, 32);
    assert(!p.active);
}

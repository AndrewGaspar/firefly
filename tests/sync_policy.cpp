#include "../src/sync_policy.h"
#include <cassert>

int main() {
    using flip::syncOff;
    // Quiver's sync.vsync=off plan on an unknown or DXVK-backed D3D12 API.
    static_assert(syncOff("d3d9.presentInterval = 0; dxgi.syncInterval = 0", ""));
    static_assert(syncOff("dxgi.syncInterval=0; dxgi.maxFrameRate = 165", "IMMEDIATE"));
    static_assert(syncOff("dxgi.maxFrameRate=165", "IMMEDIATE"));
    static_assert(!syncOff("", ""));
    static_assert(!syncOff("d3d9.presentInterval=0", ""));
    static_assert(!syncOff("dxgi.syncInterval=1", "IMMEDIATE"));
    static_assert(!syncOff("dxgi.syncInterval=0; dxgi.syncInterval=1", ""));
    static_assert(!syncOff("dxgi.syncInterval=0; dxvk.tearFree = True", ""));
    static_assert(!syncOff("dxgi.syncInterval=0", "FIFO"));
    static_assert(!syncOff("", "MAILBOX"));
    static_assert(!syncOff("dxgi.syncInterval=00", ""));
    static_assert(!syncOff("dummy.dxgi.syncInterval=0", ""));
    static_assert(!syncOff("dxgi.syncInterval=0 #disabled", ""));

    for (unsigned i = 0; i < 64; ++i) {
        const flip::SyncPolicy p{bool(i & 1), bool(i & 2), bool(i & 4), bool(i & 8),
                                 bool(i & 16), bool(i & 32)};
        assert(p.overrideInterval(1, 0) == (i == 63));
        assert(!p.overrideInterval(0, 0));
        assert(!p.overrideInterval(2, 0));
        assert(!p.overrideInterval(1, 1));     // DXGI_PRESENT_TEST
        assert(!p.overrideInterval(1, 0x200)); // DXGI_PRESENT_ALLOW_TEARING
    }
}

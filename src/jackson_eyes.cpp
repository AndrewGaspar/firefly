// Part II uses the same ten-clock scheduler and render snapshots as Part I.
// Slot one of the engine context table owns both the frame number consumed
// by frame preparation and the clock array starting at context + 0x60.
#include "jackson_eyes.h"
#include "clock_pair.h"
#include <windows.h>
#include <cstring>

namespace jackson {
namespace {
constexpr unsigned contextRva = 0x4250bb8;
const BYTE *image;
}

uint64_t frameNumber() {
    const BYTE *context{};
    std::memcpy(&context, image + contextRva, sizeof context);
    uint64_t number{};
    if (context)
        std::memcpy(&number, context + 0x40, sizeof number);
    return number;
}

void prepared(const void *record) {
    gameclock::prepared(record);
}

bool installEyes() {
    // The shared camera installer has already validated this executable.
    // Verify the context getter before referencing the table directly.
    image = reinterpret_cast<const BYTE *>(GetModuleHandleW(nullptr));
    uint32_t hash = 2166136261u;
    for (unsigned i = 0; i < 0xe; ++i)
        hash = (hash ^ image[0x1270a80 + i]) * 16777619u;
    if (hash != 0x9fee4a9c)
        return false;
    return gameclock::install({
        0x687df976, 0x9a68000,
        0x139bcb1, 0x79, 0x7b3e1403,
        0x156fa00, 0x115, 0x28d85fca,
        0x139bd0c, contextRva, 0x6910, 0x6988
    });
}
} // namespace jackson

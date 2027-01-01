#pragma once

namespace gameclock {
struct Layout {
    unsigned imageTime, imageSize;
    unsigned loop, loopLen, loopHash;
    unsigned tick, tickLen, tickHash;
    unsigned returnSite, ctxPointerRva;
    unsigned gameTimeOffset, otherTimeOffset;
};
bool install();
bool install(const Layout& layout);
void prepared(const void* record);
}

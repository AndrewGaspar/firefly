#pragma once
#include <unknwn.h>

namespace replay {
void observe(IUnknown *factory);
void frame(unsigned long long id, const void *camera, float x, float y, float z);
} // namespace replay

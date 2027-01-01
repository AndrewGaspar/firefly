#pragma once
#include <unknwn.h>

namespace replay {
void observe(IUnknown *factory);
void enableEye(bool pair);
void mirror(void *heap);
void placeEye(unsigned long long frame, const void *camera, const void *shifted, const void *other,
              int mm);
void written(unsigned long long gpu, void *cpu, unsigned caller);
void frame(unsigned long long id, const void *camera, float x, float y, float z);
} // namespace replay

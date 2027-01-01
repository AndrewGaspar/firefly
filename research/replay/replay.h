#pragma once
#include <unknwn.h>

namespace replay {
void observe(IUnknown *factory);
void enableEye();
void placeEye(unsigned long long frame, const void *camera, const void *shifted, int mm);
void written(unsigned long long gpu, void *cpu, unsigned caller);
void frame(unsigned long long id, const void *camera, float x, float y, float z);
} // namespace replay

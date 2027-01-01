#pragma once
#include <cstdint>

namespace jackson {
bool installEyes();
uint64_t frameNumber();
void prepared(const void* record);
}

#pragma once
#include <dxgi1_4.h>

namespace hooks {
// Called once at process attach, before Part I looks up its Streamline exports.
void attach();
void initialize();
void factory(IUnknown* object);
}

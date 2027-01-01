// Run independently with a C++20 host compiler.
#include "eyes.h"
#include <cassert>
#include <array>
using namespace replay;
int main() {
    Eye eye{};
    auto &m = eye.source.matrices[1];
    m = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 3, 4, 5, 1};
    eye.target = eye.source;
    eye.target.matrices[1][12] += 0.032f;
    std::array<float, 64> v{};
    v.fill(1234.0f);
    auto write = [&](unsigned index, const auto &m) { std::memcpy(v.data() + index, m.data(), 64); };
    write(4, m);
    write(24, Transforms::transpose(m));
    write(44, m);
    auto expected = v;
    auto unchanged = Eye{eye.source, eye.source}.patch(v.data(), sizeof(v));
    assert(!unchanged.count && v == expected);
    auto matches = eye.patch(v.data(), sizeof(v) - 17);
    assert(matches.count == 2 && matches.mask == 2);
    expected[4 + 12] += 0.032f;
    expected[24 + 3] += 0.032f;
    assert(v == expected);
    v[45] = 0.0001f;
    assert(!eye.patch(v.data(), sizeof(v)).count);
}

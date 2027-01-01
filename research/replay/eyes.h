#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace replay {
struct Transforms {
    using Matrix = std::array<float, 16>;
    std::array<Matrix, 9> matrices;
    static Transforms read(const void *camera) {
        Transforms result;
        std::memcpy(&result, camera, sizeof(result));
        return result;
    }
    static Matrix transpose(const Matrix &m) {
        Matrix result;
        for (unsigned k = 0; k < 16; k++)
            result[k] = m[(k % 4) * 4 + k / 4];
        return result;
    }
};
static_assert(sizeof(Transforms) == 0x240);

struct Eye {
    Transforms source, target;
    struct Match {
        unsigned count{};
        unsigned mask{};
    };
    // Only touch complete, exactly matching 4x4 matrices copied by a
    // constant writer. Never infer a matrix from its translation alone.
    Match patch(void *data, std::size_t size) const {
        Match result;
        auto *bytes = static_cast<std::uint8_t *>(data);
        for (std::size_t i = 0; i + 64 <= size; i += 16) {
            Transforms::Matrix block;
            std::memcpy(block.data(), bytes + i, sizeof(block));
            for (unsigned k : {0u, 1u, 3u, 7u}) {
                auto &before = source.matrices[k];
                auto &after = target.matrices[k];
                if (before[0] != block[0] || before == after)
                    continue;
                bool transpose = before != block;
                if (transpose && Transforms::transpose(before) != block)
                    continue;
                auto replacement = transpose ? Transforms::transpose(after) : after;
                std::memcpy(bytes + i, replacement.data(), sizeof(replacement));
                ++result.count;
                result.mask |= 1u << k;
                i += 48;
                break;
            }
        }
        return result;
    }
};
} // namespace replay

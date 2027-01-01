#pragma once
#include "ngx.h"
#include "gpu_timer.h"
#include "settings.h"
#include <algorithm>
#include <string>

// Optional NGX neural rendering with a local library. Parameter names follow
// NVIDIA RTX Remix and the Pharos feature-18 experiment. Supply only images
// and game camera data. No application IDs or NGX initialization here.
namespace neural {
constexpr UINT feature = 18;

struct Look {
    float tone, structure, skin, blend;
    UINT style;
    int index;
    bool operator==(const Look&) const = default;
};

// B kept warm lighting in Pharos. Keep the automatic character mask
// active, and give masked skin a separate, conservative structure control.
inline Look look(const settings::Settings& s) {
    constexpr Look presets[] = {{0.f, 1.2f, 0.f, .68f, 1, 0},
                                {.1f, 1.6f, .15f, .85f, 1, 1},
                                {.5f, 2.f, .5f, 1.f, 1, 2}};
    auto result = presets[std::clamp(s.neuralLook, 0, 2)];
    result.style = UINT(std::clamp(s.neuralStyle, 0, 2));
    result.blend *= std::clamp(s.neuralStrength(), 0.f, 1.f);
    if (s.neuralTone >= 0) result.tone = std::min(s.neuralTone, 1.f);
    if (s.neuralStructure >= 0) result.structure = std::min(s.neuralStructure, 2.f);
    if (s.neuralSkin >= 0) result.skin = std::min(s.neuralSkin, 1.f);
    return result;
}

inline void configure(const ngx::Params& p, UINT width, UINT height, int preset) {
    p.number("DLSSNR.Width", width);
    p.number("DLSSNR.Height", height);
    p.integer("DLSSNR.Hint.Render.Preset", preset);
    p.integer("DLSSNR.Enabled", 1);
    p.integer("FreeMemOnReleaseFeature", 1);
}

inline void image(const ngx::Params& p, const char* name, ID3D12Resource* resource, UINT width, UINT height) {
    const std::string key(name);
    p.resource(name, resource);
    p.number((key + "SubrectBaseX").c_str(), 0);
    p.number((key + "SubrectBaseY").c_str(), 0);
    p.number((key + "SubrectWidth").c_str(), width);
    p.number((key + "SubrectHeight").c_str(), height);
}

inline void parameters(const ngx::Params& p, UINT width, UINT height, UINT rw, UINT rh,
                       ID3D12Resource* color, ID3D12Resource* output, ID3D12Resource* depth,
                       ID3D12Resource* motion, const float* scale, const float* jitter, bool inverted, bool reset,
                       const Look& settings) {
    image(p, "DLSSNR.Color", color, width, height);
    image(p, "DLSSNR.Output", output, width, height);
    image(p, "DLSSNR.Depth", depth, rw, rh);
    image(p, "DLSSNR.MVec", motion, rw, rh);
    p.resource("DLSSNR.ControlMask", nullptr);
    p.number("DLSSNR.Width", width);
    p.number("DLSSNR.Height", height);
    p.real("DLSSNR.MVecScaleX", rw * scale[0]);
    p.real("DLSSNR.MVecScaleY", rh * scale[1]);
    p.real("Jitter.Offset.X", jitter[0]);
    p.real("Jitter.Offset.Y", jitter[1]);
    p.integer("DLSSNR.DepthInverted", inverted);
    p.integer("DLSSNR.Reset", reset);
    p.integer("DLSSNR.Enabled", 1);
    p.integer("DLSSNR.UICorrection", 0);
    p.real("DLSSNR.Intensity", 1.0f);
    p.real("DLSSNR.LocalToneStrength", settings.tone);
    p.real("DLSSNR.LocalStructureStrength", settings.structure);
    p.number("DLSSNR.Style", settings.style);
    p.integer("DLSSNR.UseAutoMask", 1);
    p.integer("DLSSNR.MaskBlendMode", 2);
    p.real("DLSSNR.SkinStructureStrength", settings.skin);
}

using Timer = GpuTimer;
}

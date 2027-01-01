#pragma once
#include "ngx.h"
#include "gpu_timer.h"
#include <string>

// Optional NGX neural rendering with a local library. Parameter names follow
// NVIDIA RTX Remix and the Pharos feature-18 experiment. Supply only images
// and game camera data. No application IDs or NGX initialization here.
namespace neural {
constexpr UINT feature = 18;

inline void configure(const ngx::Params& p, UINT width, UINT height) {
    p.number("DLSSNR.Width", width);
    p.number("DLSSNR.Height", height);
    p.integer("DLSSNR.Hint.Render.Preset", 2);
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
                       ID3D12Resource* motion, const float* scale, const float* jitter, bool inverted, bool reset) {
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
    p.real("DLSSNR.LocalToneStrength", 0.3f);
    p.real("DLSSNR.LocalStructureStrength", 0.7f);
    p.number("DLSSNR.Style", 0);
    p.integer("DLSSNR.UseAutoMask", 1);
    p.integer("DLSSNR.MaskBlendMode", 2);
    p.real("DLSSNR.SkinStructureStrength", 0.5f);
}

using Timer = GpuTimer;
}

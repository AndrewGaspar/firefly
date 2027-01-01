// Half side-by-side. In camera mode t0 and t2 are complete game renders,
// including the original HUD on each. Depth mode uses a single centre view.
Texture2D<float4> colour : register(t0);
Texture2D<float> depth : register(t1);
Texture2D<float4> scene : register(t2);
ByteAddressBuffer fresh : register(t3);
SamplerState linearClamp : register(s0);

cbuffer Projection : register(b0) {
    float2 invDisplay;
    int2 renderSize; // valid top-left region, before upscaling
    float depthScale; // 1/z = raw * depthScale + depthBias
    float depthBias;
    float convergence;
    float halfSeparation; // signed for eye swap, zero without fresh depth
    float halfCrossed; // per-eye near limit in fractions of eye width
    uint useScene;
};

float4 vs(uint id : SV_VertexID) : SV_Position {
    return float4(id == 2 ? 3 : -1, id == 1 ? 3 : -1, 0, 1);
}

float sampleDepth(int x, int y) {
    return depth.Load(int3(clamp(int2(x, y), int2(0, 0), renderSize - 1), 0));
}

#define renderWidth renderSize.x
#include "reproject.hlsli"

float4 displaced(Texture2D<float4> image, float2 uv, float neighbour) {
    float4 sampleValue = image.SampleLevel(linearClamp, uv, 0);
    [branch] if (neighbour >= 0) {
        float4 edge = image.SampleLevel(linearClamp, float2(neighbour, uv.y), 0);
        float3 delta = abs(sampleValue.rgb - edge.rgb);
        float weight = edgeWeight(max(delta.r, max(delta.g, delta.b)));
        sampleValue = lerp(sampleValue, edge, weight);
    }
    return sampleValue;
}

float4 ps(float4 position : SV_Position) : SV_Target {
    // For mono neural rendering, preserve the game's actual final image
    // even when the physical swapchain rotates out of sync.
    [branch] if (useScene == 4) return colour.Load(int3(position.xy, 0));
    // Pass clean, tone-mapped SDR to neural rendering. The game does not
    // draw a UI pass on every frame. Never reuse the other eye's scene.
    [branch] if (useScene == 5) {
        int3 pixel = int3(position.xy, 0);
        if (fresh.Load(4) == 1) return scene.Load(pixel);
        return colour.Load(pixel);
    }
    // The game can rotate its buffers independently of DXGI. Preserve
    // this render at full resolution before consuming either pair.
    [branch] if (useScene == 3) {
        int3 pixel = int3(position.xy, 0);
        if (fresh.Load(24) == 1) return scene.Load(pixel);
        return colour.Load(pixel);
    }
    float2 uv = position.xy * invDisplay;
    int eye = uv.x < 0.5 ? 1 : -1;
    uv.x = frac(uv.x * 2);
    [branch] if (useScene == 2) {
        if (eye > 0) return colour.SampleLevel(linearClamp, uv, 0);
        return scene.SampleLevel(linearClamp, uv, 0);
    }
    [branch] if (halfSeparation != 0 && fresh.Load(0) == 1) {
        float2 center = uv;
        SamplePair pair = reproject(uv.x, int(uv.y * renderSize.y), halfSeparation < 0 ? -eye : eye);
        uv.x = pair.u;
        [branch] if (useScene && fresh.Load(4) == 1) {
            float4 base = colour.SampleLevel(linearClamp, center, 0);
            float3 clean = scene.SampleLevel(linearClamp, center, 0).rgb;
            float3 warped = displaced(scene, uv, pair.neighbour).rgb;
            float alpha = max(opacityBound(base.r, clean.r),
                              max(opacityBound(base.g, clean.g), opacityBound(base.b, clean.b)));
            return float4(saturate(base.rgb + (warped - clean) * (1 - alpha)), base.a);
        }
        return displaced(colour, uv, pair.neighbour);
    }
    // The copy, SRV, and RTV have identical formats, preserving HDR10 or scRGB.
    return colour.SampleLevel(linearClamp, uv, 0);
}

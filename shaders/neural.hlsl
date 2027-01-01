#include "neural_blend.hlsli"

Texture2D<float4> nativeImage : register(t0);
Texture2D<float4> rendered : register(t1);
Texture2D<float4> beforeHud : register(t2);
ByteAddressBuffer flags : register(t3);
RWTexture2D<unorm float4> outputImage : register(u0);

cbuffer Blend : register(b0) {
    float amount;
    uint look;
    uint hasScene;
};

float maximum(float3 v) {
    return max(v.x, max(v.y, v.z));
}

[numthreads(16, 8, 1)]
void cs(uint3 pixel : SV_DispatchThreadID) {
    uint w, h;
    nativeImage.GetDimensions(w, h);
    if (pixel.x >= w || pixel.y >= h) return;
    float4 base = nativeImage.Load(int3(pixel));
    float mix = amount;
    if (hasScene && flags.Load(0) == 1) {
        float3 scene = beforeHud.Load(int3(pixel)).rgb;
        mix *= backgroundWeight(maximum(abs(base.rgb - scene)));
    }
    if (mix <= 0) {
        outputImage[pixel.xy] = base;
        return;
    }
    float3 value = rendered.Load(int3(pixel)).rgb;
    float3 delta = value - base.rgb;
    mix *= correctionWeight(maximum(abs(delta)), look);
    if (look < 2) {
        // Preserve the game's hue in softly lit faces and coloured shadows.
        float luminance = dot(delta, float3(0.2126, 0.7152, 0.0722));
        delta = lerp(delta, luminance.xxx, look == 0 ? 0.20 : 0.08);
    }
    outputImage[pixel.xy] = float4(saturate(base.rgb + mix * delta), base.a);
}

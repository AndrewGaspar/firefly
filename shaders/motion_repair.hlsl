#include "motion_repair.hlsli"

// The second render can see an object's current transform as its previous
// one. Only reconsider vectors consistent with a stationary world point.
Texture2D<float> leftDepth : register(t0);
Texture2D<float> rightDepth : register(t1);
Texture2D<float2> leftMotion : register(t2);
Texture2D<float2> rightMotion : register(t3);
RWTexture2D<float2> result : register(u0);

cbuffer Repair : register(b0) {
    uint2 extent;
    float depthA, depthB;
    float separation, convergence;
    float2 jitter;
    row_major float4x4 clipToPrevious;
};

bool validMotion(float2 v) {
    return all(isfinite(v)) && all(abs(v) < 1.0);
}

float2 repair(uint2 p, float2 native) {
    float raw = rightDepth.Load(int3(p, 0));
    float invZ = (raw - depthA) / depthB;
    if (!(raw > 0 && raw < 1 && invZ > 0) || !validMotion(native)) return native;

    float2 size = float2(extent);
    float2 uv = (float2(p) + 0.5 - jitter) / size;
    float4 clip = float4(uv * float2(2, -2) + float2(-1, 1), raw, 1);
    float4 prev = mul(clip, clipToPrevious);
    if (!(prev.w > 0) || !all(isfinite(prev))) return native;
    float2 camera = (prev.xy / prev.w - clip.xy) * float2(0.5, -0.5);
    float2 error = (native - camera) * size;
    if (!cameraOnly(dot(error, error))) return native;

    // Current left-minus-right disparity in UV. Both eyes use one jitter.
    float disparity = disparityUV(separation, convergence, invZ);
    float x = float(p.x) + disparity * size.x;
    if (!(x >= 0 && x <= size.x - 1)) return native;
    int2 q = int2(floor(x + 0.5), p.y);
    float other = leftDepth.Load(int3(q, 0));
    float invLeft = (other - depthA) / depthB;
    float back = q.x - disparityUV(separation, convergence, invLeft) * size.x;
    if (!(other > 0 && other < 1 && sameSurface(invZ, invLeft, back - p.x))) return native;

    float2 motion = leftMotion.Load(int3(q, 0));
    if (!validMotion(motion)) return native;
    // The matched left texel is a rounded sample. On a slanted surface
    // even a small difference in depth can change static motion by several
    // pixels. Reproject that exact sample using its right-eye coordinates.
    float4 sampleClip = float4(clip.x + 2 * (back - p.x) / size.x, clip.y, other, 1);
    float4 samplePrev = mul(sampleClip, clipToPrevious);
    if (!(samplePrev.w > 0) || !all(isfinite(samplePrev))) return native;
    float2 atSample = (samplePrev.xy / samplePrev.w - sampleClip.xy) * float2(0.5, -0.5);
    atSample.x -= motionDeltaUV(separation, convergence, invLeft, samplePrev.w);
    float2 residual = motion - atSample;
    float2 pixels = residual * size;
    float2 repaired = camera + residual;
    if (!validMotion(repaired) || !objectMoved(dot(pixels, pixels))) return native;
    return repaired;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= extent)) return;
    float2 native = rightMotion.Load(int3(id.xy, 0));
    result[id.xy] = repair(id.xy, native);
}

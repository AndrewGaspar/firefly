#include "motion_repair.hlsli"

// The second render can see an object's current transform as its previous
// one. Only reconsider vectors consistent with a stationary world point.
Texture2D<float> leftDepth : register(t0);
Texture2D<float> rightDepth : register(t1);
Texture2D<float2> leftMotion : register(t2);
Texture2D<float2> rightMotion : register(t3);
Texture2D<float> previousLeft : register(t4);
Texture2D<float> previousRight : register(t5);
RWTexture2D<float2> result : register(u0);

cbuffer Repair : register(b0) {
    uint2 extent;
    float depthA, depthB;
    float separation, convergence;
    float2 jitter;
    row_major float4x4 clipToPrevious;
    float4 previousLens; // jitter XY, depth A,B. B=0 when previous pair unavailable.
};

bool validMotion(float2 v) {
    return all(isfinite(v)) && all(abs(v) < 1.0);
}

// Interpolate inverse depth, which is affine on a projected plane.
// Reject clipped points and 2x2 footprints crossing a depth discontinuity.
float historyZ(Texture2D<float> field, float2 at) {
    if (!(all(at >= 0) && all(at < float2(extent) - 1))) return 0;
    int2 q = int2(floor(at));
    float4 d = float4(field.Load(int3(q, 0)), field.Load(int3(q + int2(1,0), 0)),
                      field.Load(int3(q + int2(0,1), 0)), field.Load(int3(q + int2(1,1), 0)));
    if (!(all(d > 0) && all(d < 1))) return 0;
    float4 iz = (d - previousLens.z) / previousLens.w;
    if (!smoothHistory(min(min(iz.x, iz.y), min(iz.z, iz.w)),
                       max(max(iz.x, iz.y), max(iz.z, iz.w)))) return 0;
    float2 f = frac(at);
    float2 row = lerp(iz.xz, iz.yw, f.x);
    return lerp(row.x, row.y, f.y);
}

float axial(int2 q, float2 motion, float staticPrevious) {
    float2 at = float2(previousCoord(q.x, motion.x, extent.x, jitter.x, previousLens.x),
                       previousCoord(q.y, motion.y, extent.y, jitter.y, previousLens.y));
    float l = historyZ(previousLeft, at);
    if (l <= 0) return 0;
    at.x -= disparityUV(separation, convergence, l) * extent.x;
    float r = historyZ(previousRight, at);
    return axialDeltaUV(separation * convergence, extent.x, staticPrevious, l, r);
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
    // Replace the inferred previous disparity with the actual one only
    // after the ordinary motion repair has accepted this pixel.
    if (previousLens.w != 0) {
        float2 candidate = repaired;
        candidate.x += axial(q, motion, invLeft / samplePrev.w);
        if (validMotion(candidate)) return candidate;
    }
    return repaired;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) {
    if (any(id.xy >= extent)) return;
    float2 native = rightMotion.Load(int3(id.xy, 0));
    result[id.xy] = repair(id.xy, native);
}

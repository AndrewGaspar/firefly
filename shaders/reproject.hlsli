// Shared by the pixel shader and the native geometry regression tests.
// For scene colour C and UI opacity a, a channel of the blended pixel must
// be between (1-a)C and (1-a)C+a. Solve both inequalities for a, allowing
// a small quantization error. The strongest bound across RGB wins.
float opacityBound(float finalColour, float background) {
    float delta = finalColour - background;
    return saturate(max((delta - 0.002f) / max(1.0f - background, 0.003f),
                        (-delta - 0.002f) / max(background, 0.003f)));
}

// Limit crossed disparity to the selected comfort range. Compress close-ups
// smoothly so the actor's face keeps some shape even very near the camera.
float offset(int x, int y, float farOffset, float limit) {
    float raw = sampleDepth(x, y);
    float parallax = max(0.0f, (raw * depthScale + depthBias) * convergence) - 1;
    float shift = parallax * farOffset;
    return shift <= 0 ? shift : limit * shift / (limit + shift);
}

// In each eye scan along the epipolar line, nearest surface first. All
// coordinates here are in render pixels. The extra distance projected by a
// near texel can leave a hole on its far side. Continue looking for real
// coverage before using a strip of the adjoining background for this hole.
float reproject(float u, int y, int eye) {
    float target = u * renderWidth - 0.5f;
    // Fade the displacement at both eye boundaries. Extending a single
    // source column with a clamp sampler otherwise makes horizontal streaks,
    // especially along the inner seam. Keep the centre field of view intact.
    float edgeDistance = min(u, 1.0f - u);
    float t = saturate(edgeDistance / (3.0f * max(abs(halfSeparation), halfCrossed)));
    float scale = t * t * (3.0f - 2.0f * t) * renderWidth;
    if (scale <= 0) return u;
    float farOffset = abs(halfSeparation) * scale;
    float limit = halfCrossed * scale;
    // Include a guard texel for rounding at exact integer disparities.
    int start = int(floor(target * eye - limit)) - 1;
    int end = int(ceil(target * eye + farOffset)) + 1;
    float prev = offset(start * eye, y, farOffset, limit);
    float fallback = target;
    bool inHole = false;

    for (int i = start + 1; i <= end; ++i) {
        float current = offset(i * eye, y, farOffset, limit);
        float right = i - target * eye + current;
        float left = i - 1 - target * eye + prev;
        if (left <= 0 && right >= 0) {
            if (current - prev < 1.5f) {
                float w = saturate(-left / max(right - left, 0.0001f));
                return ((i - 1 + w) * eye + 0.5f) / renderWidth;
            }
            // A jump in inverse depth. Keep pixels covered by the edges
            // themselves; interpolating depth across the jump smears faces.
            if (right <= 0.5f || left >= -0.5f)
                return (target - eye * (right <= 0.5f ? current : prev) + 0.5f) / renderWidth;
            if (!inHole) {
                inHole = true;
                int edge = (i - 1) * eye;
                // Sample farther inside the background as the gap grows.
                // Keep a subpixel coordinate so a moving silhouette doesn't
                // cause the fill to jump by a whole render texel at a time.
                float margin = min(8.0f, 0.5f + 0.5f * -left);
                float candidate = offset(edge - eye * int(ceil(margin)), y, farOffset, limit);
                fallback = abs(candidate - prev) < 1.0f ? edge - eye * margin : edge;
            }
        }
        prev = current;
    }
    return (fallback + 0.5f) / renderWidth;
}

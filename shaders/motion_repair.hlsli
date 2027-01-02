// Shared scalar geometry and guards for the GPU and synthetic camera tests.
// Signs refer to logical eyes. Display swapping occurs after reconstruction.
float disparityUV(float separation, float convergence, float inverseZ) {
    return separation * (convergence * inverseZ - 1.0f);
}

bool sameSurface(float inverseZ, float otherInverseZ, float backErrorPixels) {
    // Reject disocclusions by both inverse depth (2%) and a one-pixel
    // round trip. A subpixel correspondence can round to a neighbor.
    return abs(otherInverseZ - inverseZ) <= 0.02f * inverseZ && abs(backErrorPixels) <= 1.0f;
}

bool cameraOnly(float errorSquaredPixels) {
    // Allow half a render pixel for rounding and depth reconstruction.
    return errorSquaredPixels <= 0.25f;
}

bool objectMoved(float residualSquaredPixels) {
    // Leave ambiguous subpixel motion untouched, even after rounding.
    return residualSquaredPixels > 1.0f;
}

float motionDeltaUV(float separation, float convergence, float inverseZ, float previousW) {
    // vR = vL + disparity(now) - disparity(previous). Homogeneous W is
    // previous Z / current Z at a stationary point. Without previous object
    // depth we can account for the camera component of the depth change.
    return separation * convergence * inverseZ * (1.0f - 1.0f / previousW);
}

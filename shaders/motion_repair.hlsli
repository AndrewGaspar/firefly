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
    // Smaller adjustments require stricter historical and local checks.
    return residualSquaredPixels > 1.0f;
}

float motionDeltaUV(float separation, float convergence, float inverseZ, float previousW,
                    float previousScaleRatio = 1.0f) {
    // vR = vL + disparity(now) - disparity(previous). Homogeneous W is
    // previous Z / current Z at a stationary point. The two eyes share
    // X and Y offsets, so only the previous/current lens ratio remains.
    return separation * convergence * inverseZ * (1.0f - previousScaleRatio / previousW);
}

// Row q has already been rasterized with the current jitter. The game's
// unjittered UV offset alone does not locate the historical depth texel.
float previousCoord(float q, float motion, float extent, float jitter, float previousJitter) {
    return q + motion * extent + previousJitter - jitter;
}

bool smoothHistory(float least, float greatest) {
    // The 2x2 inverse-depth interpolation must not span a silhouette.
    return least > 0.0f && greatest - least <= .02f * least;
}

bool axialValid(float scale, float width, float staticPrevious, float priorL, float priorR) {
    // Both previous views must see the same surface. Also limit the
    // magnitude in case the object was occluded in both views last frame.
    float delta = scale * (staticPrevious - priorL);
    float mismatch = abs(priorL - priorR);
    return staticPrevious > 0.0f && priorL > 0.0f && priorR > 0.0f &&
          mismatch <= .01f * priorL && scale * mismatch * width <= .5f &&
          abs(staticPrevious - priorL) <= .125f * staticPrevious &&
          abs(delta) * width <= 2.0f;
}

float axialDeltaUV(float scale, float width, float staticPrevious, float priorL, float priorR) {
    return axialValid(scale, width, staticPrevious, priorL, priorR) ?
           scale * (staticPrevious - priorL) : 0.0f;
}

// SR only. At low speed look for disagreement well beyond motion texture
// precision and demand near-exact camera flow in the held view.
bool slowCandidate(float cameraError2, float residual2, float disagreement2, float speed2) {
    return cameraError2 <= .03f * .03f && residual2 > .08f * .08f &&
           disagreement2 > .08f * .08f && speed2 <= 9.0f;
}

bool coherentNeighbor(float change2, float disagreement2) {
    return change2 <= .04f * .04f && disagreement2 > .06f * .06f;
}

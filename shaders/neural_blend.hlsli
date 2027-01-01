// Work in the SDR domain of the input and DLSS NR result. A soft knee
// attenuates large changes while retaining small texture corrections.
float correctionWeight(float difference, uint look) {
    if (look >= 2) return 1.0f;
    float extra = max(0.0f, difference - (look == 0 ? 0.065f : 0.12f));
    return 1.0f / (1.0f + extra * (look == 0 ? 5.0f : 2.0f));
}

// At a game HUD pixel keep the original composite, including glyph AA.
// Tolerate one unit of conversion noise in the 8-bit target.
float backgroundWeight(float difference) {
    float t = saturate((difference - 0.004f) * 80.0f);
    return 1.0f - t * t * (3.0f - 2.0f * t);
}

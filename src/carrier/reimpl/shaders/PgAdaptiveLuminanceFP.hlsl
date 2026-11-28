// PgAdaptiveLuminanceFP (shader3.bin@0x2ae0; docs/reverse_engineering/hdr_adaptation.md,
// docs/bloom.md) — reimplementation. The eye adaptation's 1x1 step: the
// measured luminance, clamped to the authored range and scaled by a key that
// runs (log-linearly over that range) from the min key to the max key, eased
// in from last frame's value at the rate adaptiveParams.w.
// The original saturates the result, so the adapted luminance can't pass 1
// although environments author a range up to 1.4; the Xbox 360 shader doesn't
// clamp it (Mercenaries2Remastered's comparison). This one doesn't either: the
// targets are 1x1 fp16. Otherwise, including the interface and the original's
// constants, it is the original's.

sampler2D currentLuminanceMap : register(s0);   // .x linear, .y the other measure (weight 0.1)
sampler2D previousLuminanceMap : register(s1);
float4 adaptiveParams : register(c0);            // w: this frame's retained share of the old value
float4 minmaxAdaptiveParams : register(c1);      // x, y: luminance range; z, w: the key at its ends

float measure(sampler2D map)
{
    const float4 v = tex2D(map, 0.5);
    return lerp(v.x, v.y, 0.1);
}

float4 main() : COLOR
{
    const float lum = min(minmaxAdaptiveParams.y, max(measure(currentLuminanceMap), minmaxAdaptiveParams.x));
    // ln via log2 * ln 2, as the original (ln 2 to the last float bit); abs(): SM3's log takes |x|.
    const float lo = log2(abs(minmaxAdaptiveParams.x)) * 0.6931471806;
    const float t = (log2(abs(lum)) * 0.6931471806 - lo) / (log2(abs(minmaxAdaptiveParams.y)) * 0.6931471806 - lo);
    const float key = lerp(minmaxAdaptiveParams.z, minmaxAdaptiveParams.w, t);
    const float previous = measure(previousLuminanceMap);
    return (lum * key - previous) * (1 - adaptiveParams.w) + previous;
}

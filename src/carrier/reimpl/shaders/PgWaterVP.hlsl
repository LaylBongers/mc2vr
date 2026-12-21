// The water surface's vertex shaders — reimplementations, one source, by the
// number of wave blocks (MC2VR_WATER_WAVE_BLOCKS, 4 waves each):
//   PgWaterVP0_NVT (shader3.bin@0x261bc0; also VP2_NVT, VPnvt_0, VPnvt_2): 2;
//   PgWaterVP3_NVT (@0x265650; also VPnvt_3): 3;
//   PgWaterVP5_NVT (@0x267c40; also VPnvt_5): 5.
// A grid vertex (TEXCOORD0 = its (u, v)) on the projective patch SubDivParams
// spans, displaced by Gerstner waves that fade out with the vertex's footprint
// (the distance to the next grid vertex, SubDivParams[4].xy away); the
// tangent frame, the atmosphere (as PgSkyVP's) and the ambient cube for
// PgWaterFP* (its Input struct names the outputs).
//
// The one change, reversed-Z (docs/depth_precision.md): TEXCOORD3.z, which
// scales the PS's refraction offset, is w² · 0.1 over the stock-sense depth.
// The original divides by clip z, ≈ w with the stock projection; reversed,
// z' ≈ n, which grew the offset by ~w/n. Ours divides by w - z', the stock z
// exactly. COLOR0.w (z/w) stays: the PS linearises it with the
// view's own terms. Otherwise, including the interface, the originals.

#ifndef MC2VR_WATER_WAVE_BLOCKS
#define MC2VR_WATER_WAVE_BLOCKS 2
#endif
#define BLOCKS MC2VR_WATER_WAVE_BLOCKS

// Per block k, Waves[6k + i]: 0 direction x, 1 direction z, 2 steepness,
// 3 fade per footprint unit, 4 amplitude, 5 phase; one wave per component.
// The rest follow the waves, packed (c = 6 · BLOCKS onwards).
#if BLOCKS == 2
#define REG_LIGHT c12
#define REG_ATMOSPHERE c22
#define REG_VIEW c29
#define REG_SUBDIV c35
#elif BLOCKS == 3
#define REG_LIGHT c18
#define REG_ATMOSPHERE c28
#define REG_VIEW c35
#define REG_SUBDIV c41
#elif BLOCKS == 5
#define REG_LIGHT c30
#define REG_ATMOSPHERE c40
#define REG_VIEW c47
#define REG_SUBDIV c53
#endif
float4 Waves[6 * BLOCKS] : register(c0);
float4 globalLightData[10] : register(REG_LIGHT);
float4 atmosphereData[7] : register(REG_ATMOSPHERE);
float4 viewContextData[6] : register(REG_VIEW);  // VP rows 0-3, camera position, view-depth row
float4 SubDivParams[5] : register(REG_SUBDIV);

struct Out {
    float4 pos : POSITION;
    float4 ambient : COLOR0;       // w = the projected depth z/w
    float3 normal0 : NORMAL0;      // the tangent along x
    float4 normal1 : NORMAL1;      // the tangent along z; w = the footprint
    float4 worldPos : TEXCOORD2;
    float4 refraction : TEXCOORD3;
    float4 extinction : TEXCOORD4; // w = u
    float4 inscatter : TEXCOORD5;  // w = v
    float2 depthFade : TEXCOORD6;  // view depth, its fade
};

// The patch point at grid (u, v), homogeneous.
float4 patch_point(float2 uv, float4 d23)
{
    return uv.y * (uv.x * d23 + SubDivParams[3]) + (uv.x * SubDivParams[1] + SubDivParams[0]);
}

float sum4(float4 a)
{
    return ((a.x + a.y) + a.z) + a.w;
}

Out main(float4 grid : TEXCOORD0)
{
    Out o;
    const float4 d23 = SubDivParams[2] - SubDivParams[3];
    const float4 p = patch_point(grid.xy, d23);
    const float rw = 1 / p.w;
    float4 pos = p * rw;
    const float4 next = patch_point(SubDivParams[4].xy + grid.xy, d23);
    const float4 step = pos - next * (1 / next.w);
    const float footprint = 1 / rsqrt(dot(step, step));

    // The waves: displacement and the two tangents' sums.
    float4 dx = 0, height = 0, dz = 0;
    float4 t1x = 0, t1y = 0, t1z = 0, t2x = 0, t2y = 0, t2z = 0;
    [unroll] for (int k = 0; k < BLOCKS; k++) {
        const int b = 6 * k;
        float4 fade = saturate(2 - footprint * Waves[b + 3]);
        [branch] if (dot(fade, fade) > 0) {
            const float4 phase = pos.x * Waves[b] + pos.z * Waves[b + 1] - Waves[b + 5];
            fade *= Waves[b + 4];
            const float4 q = sin(phase) * fade * Waves[b + 2];
            const float4 h = cos(phase) * fade;
            const float4 qx = -q * Waves[b], qz = -q * Waves[b + 1];
            dx += qx;
            height += h;
            dz += qz;
            t1x += qx * Waves[b];
            t1y += h * Waves[b];
            t1z += qz * Waves[b];
            t2x += qx * Waves[b + 1];
            t2y += h * Waves[b + 1];
            t2z += qz * Waves[b + 1];
        }
    }
    pos.x = p.x * rw - sum4(dx);
    pos.z = p.z * rw - sum4(dz);
    pos.y = -36 - sum4(height);
    const float3 tangent = float3(sum4(t1x) + 1, sum4(t1y), sum4(t1z));
    const float4 binormal = float4(sum4(t2x), sum4(t2y), sum4(t2z) + 1, footprint);

    const float4 clip = float4(dot(pos, viewContextData[0]), dot(pos, viewContextData[1]),
                               dot(pos, viewContextData[2]), dot(pos, viewContextData[3]));
    o.pos = clip;
    o.refraction.xy = float2(clip.x * 0.5, clip.y * -0.5) + clip.w * 0.5;
    // VR: reversed-Z, the stock-sense depth w - z' (the original: z).
    o.refraction.z = clip.w * clip.w * 0.1 * (1 / (clip.w - clip.z));
    o.refraction.w = clip.w;
    const float viewDepth = dot(pos, viewContextData[5]);
    o.depthFade = float2(viewDepth, viewDepth * globalLightData[9].z + globalLightData[9].w);

    // The atmosphere between the vertex and the camera.
    const float4 a0 = atmosphereData[0];
    const float2 hm = float2(max(pos.y, viewContextData[4].y), min(pos.y, viewContextData[4].y));
    const float4 e = hm.xyxy * a0.yyww;
    const float4 ec = min(e, 1);
    float4 r;
    r.xy = hm.x * a0.yw - e.yw;
    r.zw = ec.xz - ec.yw;
    r = max(r, a0.y);
    const float2 depth = r.zw * (1 / r.xy) * ((ec.xz + ec.yw) * -0.5 + 1) * a0.xz;
    const float optical = depth.y + depth.x;
    float3 toCamera = viewContextData[4].xyz - pos.xyz;
    const float inv = rsqrt(dot(toCamera, toCamera));
    const float dist = 1 / inv;
    toCamera *= inv;
    const float mu = min(dot(toCamera, -globalLightData[0].xyz), 0);
    const float3 transmittance = exp2(optical * -atmosphereData[2].xyz * dist * 1.442695);
    float mie = atmosphereData[5].z * mu + atmosphereData[5].y;
    mie = rsqrt(mie) * (1 / mie) * atmosphereData[5].x;
    const float3 scatter = (atmosphereData[3].xyz * (mu * mu + 1) + mie * atmosphereData[4].xyz) *
                           (1 - transmittance) * atmosphereData[1].xyz;
    o.extinction = float4(transmittance * (globalLightData[1].xyz * atmosphereData[6].x), grid.x);
    o.inscatter = float4(scatter * (globalLightData[1].xyz * atmosphereData[6].y), grid.y);

    // The ambient cube by the surface normal.
    const float3 n = normalize(cross(binormal.xyz, tangent));
    const float3 n2 = n * n;
    const float3 side = n >= 0;
    const float3 ax = lerp(globalLightData[4].xyz, globalLightData[3].xyz, side.x);
    const float3 ay = lerp(globalLightData[6].xyz, globalLightData[5].xyz, side.y);
    const float3 az = lerp(globalLightData[8].xyz, globalLightData[7].xyz, side.z);
    o.ambient.xyz = az * n2.z + (ax * n2.x + n2.y * ay);
    o.ambient.w = clip.z * (1 / clip.w);

    o.normal0 = tangent;
    o.normal1 = binormal;
    o.worldPos = pos;
    return o;
}

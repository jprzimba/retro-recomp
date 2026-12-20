// Enhanced profile compute path (no ray tracing) plus shared scene
// reconstruction outputs for DLSS: shaded color, linear depth and per-pixel
// motion vectors derived from SceneMetadata.
//
// Root signature bindings match the DXR pass:
//   b0 SceneCB, t0 color, t1 SceneMetadata, t2 vertices (unused), s0 sampler,
//   u0/u1/u2 color/depth/motion outputs.

struct SceneCB {
    float4 activeRect;
    float4 destRect;
    float4 renderParams;
    float4 effectParams;
    float4 mvScale;
};

ConstantBuffer<SceneCB> cb : register(b0);
Texture2D<float4> gColorTex : register(t0);
StructuredBuffer<uint2> gScene : register(t1);
StructuredBuffer<float3> gVertices : register(t2);
SamplerState gColorSampler : register(s0);
RWTexture2D<float4> gOutColor : register(u0);
RWTexture2D<float> gOutDepth : register(u1);
RWTexture2D<float2> gOutMotion : register(u2);

static const float kDepthRange = 0.75;

uint2 sceneAt(int2 stagePixel) {
    int2 p = clamp(stagePixel, int2(0, 0), int2(319, 223));
    return gScene[p.y * 320 + p.x];
}

float heightAt(int2 stagePixel) {
    uint2 packed = sceneAt(stagePixel);
    uint depth = (packed.x >> 8) & 0xFF;
    return 1.0 - float(depth) / 255.0;
}

float2 decodeMotion(uint2 packed) {
    int mx = int(packed.y & 0xFFFFu);
    int my = int((packed.y >> 16) & 0xFFFFu);
    if (mx >= 32768) mx -= 65536;
    if (my >= 32768) my -= 65536;
    // SceneMetadata stores content motion (previous -> current); DLSS expects
    // current -> previous in render pixels, so negate here.
    return -float2(float(mx), float(my)) * cb.mvScale.xy;
}

[numthreads(8, 8, 1)]
void EnhancedCS(uint3 id : SV_DispatchThreadID) {
    uint2 dims = uint2(cb.renderParams.x, cb.renderParams.y);
    if (id.x >= dims.x || id.y >= dims.y) {
        return;
    }
    uint2 pixel = id.xy;
    float2 uv = (float2(pixel) + 0.5) / float2(dims);

    float4 outColor = float4(0.02, 0.02, 0.03, 1.0);
    float outDepth = 1.0;
    float2 outMotion = float2(0.0, 0.0);

    if (uv.x >= cb.destRect.x && uv.x < cb.destRect.z &&
        uv.y >= cb.destRect.y && uv.y < cb.destRect.w) {
        // Match DLSS jitter convention (projection +jitter shifts the image
        // right, so pixel p samples at p-jitter).
        float2 jitteredUv = uv - float2(cb.effectParams.x, cb.effectParams.y) / float2(dims);
        float2 t = (jitteredUv - cb.destRect.xy) / (cb.destRect.zw - cb.destRect.xy);
        float2 stage = cb.activeRect.xy + t * cb.activeRect.zw;
        int2 sp = clamp(int2(floor(stage)), int2(0, 0), int2(319, 223));
        float2 texelUv = (float2(sp) + 0.5) / float2(320.0, 224.0);
        float3 albedo = gColorTex.SampleLevel(gColorSampler, texelUv, 0).rgb;
        uint2 meta = sceneAt(sp);
        uint layer = meta.x & 0xFFu;
        uint depth = (meta.x >> 8) & 0xFFu;
        uint flags = (meta.x >> 24) & 0xFFu;
        float2 unjitteredUv = uv;
        float2 motionStage = cb.activeRect.xy + ((unjitteredUv - cb.destRect.xy) / (cb.destRect.zw - cb.destRect.xy)) * cb.activeRect.zw;
        int2 motionSp = clamp(int2(floor(motionStage)), int2(0, 0), int2(319, 223));
        outMotion = decodeMotion(sceneAt(motionSp));

        // Analytic relief lighting from the depth buffer (no DXR). The
        // RTX Remastered profile replaces this with ray-traced shadows, AO and
        // reflections over the same reconstructed height field.
        float hL = heightAt(sp + int2(-2, 0));
        float hR = heightAt(sp + int2(2, 0));
        float hU = heightAt(sp + int2(0, -2));
        float hD = heightAt(sp + int2(0, 2));
        float3 n = normalize(float3((hL - hR) * 1.2, (hD - hU) * 1.2, -0.55));
        float3 L = normalize(float3(-0.45, 0.60, -0.65));
        float ndotl = saturate(dot(n, L));
        float rim = saturate(1.0 - n.z) * 0.04;
        float3 lit = albedo * (0.95 + 0.10 * ndotl);
        lit += albedo * rim;
        lit = lerp(albedo, lit, 0.65);
        if ((flags & 0x08u) != 0) {
            lit *= 0.72; // shadowed pixels stay subdued
        }
        if ((flags & 0x10u) != 0) {
            lit = saturate(lit * 1.12); // highlight pixels
        }
        outColor = float4(saturate(lit), 1.0);
        outDepth = 0.05 + 0.90 * float(depth) / 255.0;
    }

    gOutColor[pixel] = outColor;
    gOutDepth[pixel] = outDepth;
    gOutMotion[pixel] = outMotion;
}

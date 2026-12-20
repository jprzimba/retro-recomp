// DXR ray-tracing library for the RTX Remastered profile.
//
// The scene is reconstructed as a height-field mesh from the shared
// SceneMetadata depth buffer (raised layers occlude lower layers). The ray
// generation shader traces one primary ray per internal-resolution pixel and
// then traces real secondary rays for directional shadows, hemisphere ambient
// occlusion and specular reflections against the per-frame BLAS/TLAS.
//
// Root signature bindings shared with the Enhanced compute pass:
//   b0            SceneCB
//   t0            source color texture (320x224 presentation staging texture)
//   t1            packed per-pixel SceneMetadata (320x224 StructuredBuffer<uint2>)
//   t2            height-field vertex positions (StructuredBuffer<float3>)
//   t3            scene top-level acceleration structure (DXR)
//   s0            point/clamp sampler
//   u0, u1, u2    color, depth, motion-vector outputs

struct SceneCB {
    float4 activeRect;    // x,y = top-left in 320x224 stage; z,w = active width,height
    float4 destRect;      // left, top, right, bottom of active picture in target UV
    float4 renderParams;  // renderWidth, renderHeight, gridWidth, gridHeight
    float4 effectParams;  // jitterX, jitterY, mode (0 enhanced, 1 ray traced), frameIndex
    float4 mvScale;       // render pixels per source pixel X,Y; active aspect; runtime strength
};

ConstantBuffer<SceneCB> cb : register(b0);
Texture2D<float4> gColorTex : register(t0);
StructuredBuffer<uint2> gScene : register(t1);
StructuredBuffer<float3> gVertices : register(t2);
RaytracingAccelerationStructure gSceneBVH : register(t3);
SamplerState gColorSampler : register(s0);
RWTexture2D<float4> gOutColor : register(u0);
RWTexture2D<float> gOutDepth : register(u1);
RWTexture2D<float2> gOutMotion : register(u2);

static const float kStageWidth = 320.0;
static const float kStageHeight = 224.0;
static const float kNearPlane = 0.08;
static const float kHeightRange = 0.50;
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

// Maps a target-space UV inside destRect onto the source active rectangle.
float2 sourceStageFromUv(float2 uv) {
    float2 t = (uv - cb.destRect.xy) / (cb.destRect.zw - cb.destRect.xy);
    return cb.activeRect.xy + t * cb.activeRect.zw;
}

float sourcePixelOffsetFromWorld(float3 pos) {
    return pos.z;
}

float3 worldFromUv(float2 uv) {
    float2 t = (uv - cb.destRect.xy) / (cb.destRect.zw - cb.destRect.xy);
    float aspect = cb.mvScale.z;
    return float3((t.x * 2.0 - 1.0) * aspect, 1.0 - t.y * 2.0, -1.0);
}

float linearDepthFromZ(float z) {
    return saturate((kDepthRange - z) / kDepthRange);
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

struct HitPayload {
    float3 color;
    float hitT;
    float3 worldPos;
    float roughness;
    float3 normal;
    uint layer;
    uint flags;
};

[shader("raygeneration")]
void RayGen() {
    uint2 pixel = DispatchRaysIndex().xy;
    uint2 dims = DispatchRaysDimensions().xy;
    float2 uv = (float2(pixel) + 0.5) / float2(dims);

    float4 outColor = float4(0.02, 0.02, 0.03, 1.0);
    float outDepth = 1.0;
    float2 outMotion = float2(0.0, 0.0);

    if (uv.x >= cb.destRect.x && uv.x < cb.destRect.z &&
        uv.y >= cb.destRect.y && uv.y < cb.destRect.w) {
        // Motion vectors use the unjittered source sample so temporal
        // reconstruction is not contaminated by the current jitter.
        float2 unjitteredStage = sourceStageFromUv(uv);
        int2 metap = clamp(int2(floor(unjitteredStage)), int2(0, 0), int2(319, 223));
        uint2 meta = sceneAt(metap);
        outMotion = decodeMotion(meta);

        // Match the DLSS sample convention: jitterOffset shifts the projected
        // image by +jitter pixels, so a pixel at p samples the scene at p-jitter.
        float2 jitteredUv = uv - float2(cb.effectParams.x, cb.effectParams.y) / float2(dims);
        float3 origin = worldFromUv(jitteredUv);

        RayDesc ray;
        ray.Origin = origin;
        ray.Direction = float3(0.0, 0.0, 1.0);
        ray.TMin = 0.0;
        ray.TMax = 10.0;

        HitPayload hit;
        hit.color = float3(0.0, 0.0, 0.0);
        hit.hitT = -1.0;
        hit.worldPos = float3(0.0, 0.0, 0.0);
        hit.roughness = 0.8;
        hit.normal = float3(0.0, 0.0, -1.0);
        hit.layer = 5;
        hit.flags = 0;
        TraceRay(gSceneBVH, RAY_FLAG_NONE, 0xFF, 0, 0, 0, ray, hit);

        if (hit.hitT >= 0.0) {
            // Depth comes from the layer depth metadata (near = 0, far = 1)
            // rather than the smoothed DXR height field so DLSS sees stable
            // disocclusion edges.
            uint metaDepth = (meta.x >> 8) & 0xFFu;
            outDepth = 0.05 + 0.90 * float(metaDepth) / 255.0;
            float3 N = normalize(hit.normal);
            const float3 L = normalize(float3(-0.45, 0.60, -0.65));
            float ndotl = saturate(dot(N, L));

            // Ray-traced ambient occlusion: two short hemisphere probes.
            float ao = 1.0;
            for (int i = 0; i < 2; ++i) {
                float3 dir = normalize(N + (i == 0 ? float3(0.75, 0.35, 0.0)
                                                   : float3(-0.35, 0.75, 0.0)));
                RayDesc aoRay;
                aoRay.Origin = hit.worldPos + N * 0.015;
                aoRay.Direction = dir;
                aoRay.TMin = 0.0;
                aoRay.TMax = 0.32;
                HitPayload aoHit;
                aoHit.hitT = -1.0;
                aoHit.color = float3(0.0, 0.0, 0.0);
                aoHit.worldPos = float3(0.0, 0.0, 0.0);
                aoHit.roughness = 1.0;
                aoHit.normal = float3(0.0, 0.0, -1.0);
                aoHit.layer = 5;
                aoHit.flags = 0;
                TraceRay(gSceneBVH, RAY_FLAG_NONE, 0xFF, 0, 0, 0, aoRay, aoHit);
                if (aoHit.hitT >= 0.0) {
                    ao *= 0.78;
                }
            }
            ao = saturate(ao);

            // Ray-traced directional shadow toward the scene key light.
            RayDesc shadowRay;
            shadowRay.Origin = hit.worldPos + N * 0.02;
            shadowRay.Direction = L;
            shadowRay.TMin = 0.0;
            shadowRay.TMax = 3.0;
            HitPayload shadowHit;
            shadowHit.hitT = -1.0;
            shadowHit.color = float3(0.0, 0.0, 0.0);
            shadowHit.worldPos = float3(0.0, 0.0, 0.0);
            shadowHit.roughness = 1.0;
            shadowHit.normal = float3(0.0, 0.0, -1.0);
            shadowHit.layer = 5;
            shadowHit.flags = 0;
            TraceRay(gSceneBVH, RAY_FLAG_NONE, 0xFF, 0, 0, 0, shadowRay, shadowHit);
            float shadowFactor = shadowHit.hitT >= 0.0 ? 0.88 : 1.0;

            // Ray-traced reflection for the glossier object / front layers.
            float3 reflected = float3(0.0, 0.0, 0.0);
            if (hit.roughness < 0.80) {
                float3 R = reflect(float3(0.0, 0.0, 1.0), N);
                RayDesc reflRay;
                reflRay.Origin = hit.worldPos + N * 0.02;
                reflRay.Direction = R;
                reflRay.TMin = 0.0;
                reflRay.TMax = 6.0;
                HitPayload reflHit;
                reflHit.color = float3(0.0, 0.0, 0.0);
                reflHit.hitT = -1.0;
                reflHit.worldPos = float3(0.0, 0.0, 0.0);
                reflHit.roughness = 1.0;
                reflHit.normal = float3(0.0, 0.0, -1.0);
                reflHit.layer = 5;
                reflHit.flags = 0;
                TraceRay(gSceneBVH, RAY_FLAG_NONE, 0xFF, 0, 0, 0, reflRay, reflHit);
                if (reflHit.hitT >= 0.0) {
                    float rndl = saturate(dot(normalize(reflHit.normal), L));
                    reflected = reflHit.color * (0.55 + 0.45 * rndl);
                }
            }
            float facing = saturate(-N.z);
            float fresnel = 0.03 + 0.28 * pow(1.0 - facing, 3.0);
            float gloss = 1.0 - hit.roughness;
            // Keep the original pixel-art palette dominant; ray-traced light,
            // shadow, AO and reflections are subtle depth cues rather than a
            // darkening pass.
            float aoFactor = 0.93 + 0.07 * ao;
            float shadowTerm = lerp(1.0, shadowFactor, 0.55);
            float3 lit = hit.color * (0.96 + 0.10 * ndotl) * shadowTerm * aoFactor;
            lit += reflected * (fresnel * 0.35 + gloss * 0.025) * (hit.layer == 4 ? 1.0 : 0.5);
            outColor = float4(saturate(lit), 1.0);
        }
    }

    gOutColor[pixel] = outColor;
    gOutDepth[pixel] = outDepth;
    gOutMotion[pixel] = outMotion;
}

[shader("closesthit")]
void ClosestHit(inout HitPayload payload, in BuiltInTriangleIntersectionAttributes attr) {
    uint gw = max(1u, uint(cb.renderParams.z));
    uint gh = max(1u, uint(cb.renderParams.w));
    uint stride = gw + 1;
    uint primitive = PrimitiveIndex();
    uint cell = primitive >> 1;
    uint tri = primitive & 1;
    uint cx = cell % gw;
    uint cy = cell / gw;
    uint i00 = cy * stride + cx;
    uint i10 = i00 + 1;
    uint i01 = i00 + stride;
    uint i11 = i01 + 1;
    float3 p0;
    float3 p1;
    float3 p2;
    if (tri == 0) {
        p0 = gVertices[i00];
        p1 = gVertices[i10];
        p2 = gVertices[i01];
    } else {
        p0 = gVertices[i10];
        p1 = gVertices[i11];
        p2 = gVertices[i01];
    }
    float3 bary = float3(1.0 - attr.barycentrics.x - attr.barycentrics.y,
                         attr.barycentrics.x, attr.barycentrics.y);
    float3 pos = p0 * bary.x + p1 * bary.y + p2 * bary.z;
    float3 n = normalize(cross(p1 - p0, p2 - p0));
    if (dot(n, WorldRayDirection()) > 0.0) {
        n = -n;
    }

    float aspect = cb.mvScale.z;
    float2 t = float2((pos.x / aspect) * 0.5 + 0.5, 0.5 - pos.y * 0.5);
    float2 stage = cb.activeRect.xy + t * cb.activeRect.zw;
    int2 sp = clamp(int2(floor(stage)), int2(0, 0), int2(319, 223));
    float2 uv = (float2(sp) + 0.5) / float2(kStageWidth, kStageHeight);
    float3 color = gColorTex.SampleLevel(gColorSampler, uv, 0).rgb;
    uint2 packed = sceneAt(sp);
    uint layer = packed.x & 0xFFu;
    uint flags = (packed.x >> 24) & 0xFFu;

    payload.color = color;
    payload.worldPos = pos;
    payload.normal = n;
    payload.hitT = RayTCurrent();
    payload.layer = layer;
    payload.flags = flags;
    payload.roughness = layer == 4 ? 0.35 : (layer == 5 ? 0.92 : 0.68);
}

[shader("miss")]
void Miss(inout HitPayload payload) {
    payload.color = float3(0.0, 0.0, 0.0);
    payload.worldPos = float3(0.0, 0.0, 0.0);
    payload.normal = float3(0.0, 0.0, -1.0);
    payload.hitT = -1.0;
    payload.roughness = 1.0;
    payload.layer = 5;
    payload.flags = 0;
}


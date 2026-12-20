// Full-screen triangle blit used by the D3D12 renderer to copy the final
// upscaled (DLSS) or non-DLSS RTX/Enhanced frame into the BGRA8 swap chain.
// A light 5-tap unsharp mask (enabled only for DLSS output) restores the
// pixel-art edge crispness that DLSS temporal upscaling softens.

cbuffer BlitParams : register(b0) {
    float2 texelSize;
    float sharpness;
    float pad;
};

struct BlitVSOut {
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};

BlitVSOut VSMain(uint id : SV_VertexID) {
    BlitVSOut o;
    float2 uv = float2((id == 1) ? 2.0 : 0.0, (id == 2) ? 2.0 : 0.0);
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.uv = uv;
    return o;
}

Texture2D<float4> gSource : register(t0);
SamplerState gSourceSampler : register(s0);

float4 PSMain(BlitVSOut i) : SV_TARGET {
    float3 color = gSource.SampleLevel(gSourceSampler, i.uv, 0).rgb;
    if (sharpness > 0.0001) {
        float2 uv = i.uv;
        float3 north = gSource.SampleLevel(gSourceSampler, uv + float2(0.0, -texelSize.y), 0).rgb;
        float3 south = gSource.SampleLevel(gSourceSampler, uv + float2(0.0, texelSize.y), 0).rgb;
        float3 west = gSource.SampleLevel(gSourceSampler, uv + float2(-texelSize.x, 0.0), 0).rgb;
        float3 east = gSource.SampleLevel(gSourceSampler, uv + float2(texelSize.x, 0.0), 0).rgb;
        float3 blur = (north + south + west + east) * 0.25;
        color = saturate(color + (color - blur) * sharpness);
    }
    return float4(color, 1.0);
}

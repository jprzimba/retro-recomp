#include "renderer/d3d11_renderer.h"
#include "common/log.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace md {

namespace {
const char* kShaderSource = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};
VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id == 1) ? 2.0 : 0.0, (id == 2) ? 2.0 : 0.0);
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    o.uv = uv;
    return o;
}
Texture2D tex : register(t0);
SamplerState smp : register(s0);
float4 PSMain(VSOut i) : SV_TARGET {
    return tex.Sample(smp, i.uv);
}
)";

// Compact FXAA 3.11-style console filter. It runs as a full-screen pass on the
// already-scaled scene target, so the edge search operates at window
// resolution. Luma is computed in gamma space, matching the 8-bit swap chain.
const char* kFxaaShaderSource = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Texture2D sceneTex : register(t0);
SamplerState sceneSmp : register(s0);
cbuffer FxaaParams : register(b0) {
    float2 rcpFrame;
    float2 padding;
};
float luma(float3 c) {
    return dot(c, float3(0.299, 0.587, 0.114));
}
float4 FxaaPS(VSOut i) : SV_TARGET {
    float3 rgbM  = sceneTex.Sample(sceneSmp, i.uv).rgb;
    float3 rgbNW = sceneTex.Sample(sceneSmp, i.uv + float2(-0.5, -0.5) * rcpFrame).rgb;
    float3 rgbNE = sceneTex.Sample(sceneSmp, i.uv + float2( 0.5, -0.5) * rcpFrame).rgb;
    float3 rgbSW = sceneTex.Sample(sceneSmp, i.uv + float2(-0.5,  0.5) * rcpFrame).rgb;
    float3 rgbSE = sceneTex.Sample(sceneSmp, i.uv + float2( 0.5,  0.5) * rcpFrame).rgb;
    float lM  = luma(rgbM);
    float lNW = luma(rgbNW);
    float lNE = luma(rgbNE);
    float lSW = luma(rgbSW);
    float lSE = luma(rgbSE);
    float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
    float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
    // Skip flat areas so text and flat pixels stay untouched.
    if ((lMax - lMin) < max(0.0312, lMax * 0.125)) return float4(rgbM, 1.0);
    float2 dir = float2(-((lNW + lNE) - (lSW + lSE)),
                         ((lNW + lSW) - (lNE + lSE)));
    float dirReduce = max((lNW + lNE + lSW + lSE) * (0.25 * 0.125), 1.0 / 128.0);
    float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
    dir = clamp(dir * rcpDirMin, float2(-8.0, -8.0), float2(8.0, 8.0)) * rcpFrame;
    float3 rgbA = 0.5 * (sceneTex.Sample(sceneSmp, i.uv + dir * (1.0 / 3.0 - 0.5)).rgb +
                         sceneTex.Sample(sceneSmp, i.uv + dir * (2.0 / 3.0 - 0.5)).rgb);
    float3 rgbB = rgbA * 0.5 + 0.25 * (sceneTex.Sample(sceneSmp, i.uv - dir * 0.5).rgb +
                                       sceneTex.Sample(sceneSmp, i.uv + dir * 0.5).rgb);
    float lB = luma(rgbB);
    return float4((lB < lMin || lB > lMax) ? rgbA : rgbB, 1.0);
}
)";
}

bool D3D11Renderer::init(HWND hwnd, int width, int height, bool vsync) {
    hwnd_ = hwnd;
    width_ = width;
    height_ = height;
    vsync_ = vsync;

    DXGI_SWAP_CHAIN_DESC sc{};
    sc.BufferCount = 2;
    sc.BufferDesc.Width = static_cast<UINT>(width);
    sc.BufferDesc.Height = static_cast<UINT>(height);
    sc.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sc.BufferDesc.RefreshRate.Numerator = 60;
    sc.BufferDesc.RefreshRate.Denominator = 1;
    sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sc.OutputWindow = hwnd;
    sc.SampleDesc.Count = 1;
    sc.Windowed = TRUE;
    sc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    UINT flags = 0;
#ifdef _DEBUG
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
    D3D_FEATURE_LEVEL level{};
    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 2,
        D3D11_SDK_VERSION, &sc, &swapChain_, &device_, &level, &context_);
    logDebug("Renderer: device hr=0x%08lX", static_cast<unsigned long>(hr));
    if (FAILED(hr)) {
        // Retry without 11.1, then with WARP.
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
                                           &levels[1], 1, D3D11_SDK_VERSION, &sc,
                                           &swapChain_, &device_, &level, &context_);
    }
    if (FAILED(hr)) {
        logError("D3D11 device creation failed (0x%08lX)", static_cast<unsigned long>(hr));
        return false;
    }
    if (!createShaders()) return false;
    logDebug("Renderer: shaders ready");
    if (!resize(width, height)) return false;
    logDebug("Renderer: size dependent resources ready");
    return true;
}

bool D3D11Renderer::createShaders() {
    ComPtr<ID3DBlob> vsBlob, psBlob, err;
    logDebug("Renderer: compiling shaders");
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), nullptr, nullptr, nullptr,
                            "VSMain", "vs_4_0", flags, 0, &vsBlob, &err);
    if (FAILED(hr)) {
        logError("VS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return false;
    }
    logDebug("Renderer: VS compiled");
    hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), nullptr, nullptr, nullptr,
                    "PSMain", "ps_4_0", flags, 0, &psBlob, &err);
    if (FAILED(hr)) {
        logError("PS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return false;
    }
    logDebug("Renderer: PS compiled");
    ComPtr<ID3DBlob> fxaaBlob;
    err.Reset();
    hr = D3DCompile(kFxaaShaderSource, std::strlen(kFxaaShaderSource), nullptr, nullptr, nullptr,
                    "FxaaPS", "ps_4_0", flags, 0, &fxaaBlob, &err);
    if (FAILED(hr)) {
        logError("FXAA PS compile failed: %s",
                 err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
        return false;
    }
    logDebug("Renderer: FXAA PS compiled");
    if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_))) return false;
    if (FAILED(device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_))) return false;
    if (FAILED(device_->CreatePixelShader(fxaaBlob->GetBufferPointer(), fxaaBlob->GetBufferSize(), nullptr, &fxaaPs_))) return false;
    logDebug("Renderer: shader objects created");

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MinLOD = 0;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    sd.MaxAnisotropy = 1;
    HRESULT samplerHr = device_->CreateSamplerState(&sd, &sampler_);
    logDebug("Renderer: sampler hr=0x%08lX", static_cast<unsigned long>(samplerHr));
    if (FAILED(samplerHr)) return false;
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    if (FAILED(device_->CreateSamplerState(&sd, &linearSampler_))) return false;

    D3D11_BUFFER_DESC fb{};
    fb.ByteWidth = 16;
    fb.Usage = D3D11_USAGE_DYNAMIC;
    fb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    fb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateBuffer(&fb, nullptr, &fxaaCb_))) return false;
    logDebug("Renderer: FXAA resources created");

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    HRESULT rasterHr = device_->CreateRasterizerState(&rd, &raster_);
    logDebug("Renderer: rasterizer hr=0x%08lX", static_cast<unsigned long>(rasterHr));
    if (FAILED(rasterHr)) return false;
    logDebug("Renderer: rasterizer created");

    D3D11_DEPTH_STENCIL_DESC dd{};
    dd.DepthEnable = FALSE;
    dd.StencilEnable = FALSE;
    HRESULT depthHr = device_->CreateDepthStencilState(&dd, &depth_);
    logDebug("Renderer: depth hr=0x%08lX", static_cast<unsigned long>(depthHr));
    if (FAILED(depthHr)) return false;
    logDebug("Renderer: depth state created");

    D3D11_TEXTURE2D_DESC td{};
    td.Width = 320;
    td.Height = 224;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DYNAMIC;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    if (FAILED(device_->CreateTexture2D(&td, nullptr, &texture_))) return false;
    logDebug("Renderer: texture created");
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};
    sv.Format = td.Format;
    sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    sv.Texture2D.MipLevels = 1;
    if (FAILED(device_->CreateShaderResourceView(texture_.Get(), &sv, &textureView_))) return false;
    logDebug("Renderer: texture view created");
    return true;
}

bool D3D11Renderer::resize(int width, int height) {
    if (!swapChain_) return false;
    if (width <= 0 || height <= 0) return true;
    releaseSizeDependent();
    if (width == 0 || height == 0) return true;
    if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                                         DXGI_FORMAT_UNKNOWN, 0))) {
        logError("ResizeBuffers failed");
        return false;
    }
    width_ = width;
    height_ = height;
    ComPtr<ID3D11Texture2D> back;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&back)))) return false;
    if (FAILED(device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_))) return false;

    // Off-screen target used by the FXAA path. Keeping it at back-buffer
    // resolution lets the filter work on final-scale pixels.
    D3D11_TEXTURE2D_DESC st{};
    st.Width = static_cast<UINT>(width);
    st.Height = static_cast<UINT>(height);
    st.MipLevels = 1;
    st.ArraySize = 1;
    st.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    st.SampleDesc.Count = 1;
    st.Usage = D3D11_USAGE_DEFAULT;
    st.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    if (FAILED(device_->CreateTexture2D(&st, nullptr, &sceneTexture_))) return false;
    if (FAILED(device_->CreateRenderTargetView(sceneTexture_.Get(), nullptr, &sceneRtv_))) return false;
    if (FAILED(device_->CreateShaderResourceView(sceneTexture_.Get(), nullptr, &sceneView_))) return false;
    return true;
}

void D3D11Renderer::releaseSizeDependent() {
    rtv_.Reset();
    sceneRtv_.Reset();
    sceneView_.Reset();
    sceneTexture_.Reset();
}

void D3D11Renderer::shutdown() {
    if (context_) context_->ClearState();
    releaseSizeDependent();
    textureView_.Reset(); texture_.Reset(); sampler_.Reset();
    linearSampler_.Reset(); fxaaCb_.Reset();
    vs_.Reset(); ps_.Reset(); fxaaPs_.Reset(); raster_.Reset(); depth_.Reset();
    swapChain_.Reset(); context_.Reset(); device_.Reset();
}

bool D3D11Renderer::upload(const u32* pixels, int width, int height) {
    if (!texture_ || !context_) return false;
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context_->Map(texture_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) return false;
    for (int y = 0; y < height; ++y) {
        std::memcpy(static_cast<u8*>(mapped.pData) + y * mapped.RowPitch,
                    pixels + static_cast<size_t>(y) * width, static_cast<size_t>(width) * 4);
    }
    context_->Unmap(texture_.Get(), 0);
    return true;
}

void D3D11Renderer::present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow,
                            int windowWidth, int windowHeight, int antiAliasing) {
    if (!rtv_ || !swapChain_) return;

    // Always size the viewport from the actual back buffer, which WM_SIZE keeps
    // in sync with the client area, so maximizing/resizing scales the picture.
    int w = width_ > 0 ? width_ : windowWidth;
    int h = height_ > 0 ? height_ : windowHeight;
    DXGI_SWAP_CHAIN_DESC scd{};
    if (SUCCEEDED(swapChain_->GetDesc(&scd)) &&
        scd.BufferDesc.Width > 0 && scd.BufferDesc.Height > 0) {
        w = static_cast<int>(scd.BufferDesc.Width);
        h = static_cast<int>(scd.BufferDesc.Height);
    }
    if (w <= 0 || h <= 0) return;

    const bool fxaa = antiAliasing > 0 && fxaaPs_ && sceneRtv_ && sceneView_ && fxaaCb_;
    const bool smoothPrefilter = antiAliasing == 2;

    const float clear[4] = {0.02f, 0.02f, 0.03f, 1.0f};
    ID3D11RenderTargetView* target = fxaa ? sceneRtv_.Get() : rtv_.Get();
    context_->ClearRenderTargetView(target, clear);
    context_->OMSetRenderTargets(1, &target, nullptr);
    context_->RSSetState(raster_.Get());
    context_->OMSetDepthStencilState(depth_.Get(), 0);
    context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    context_->IASetInputLayout(nullptr);
    context_->VSSetShader(vs_.Get(), nullptr, 0);
    context_->PSSetShader(ps_.Get(), nullptr, 0);
    context_->PSSetShaderResources(0, 1, textureView_.GetAddressOf());
    context_->PSSetSamplers(0, 1,
                            (fxaa && smoothPrefilter ? linearSampler_ : sampler_).GetAddressOf());

    float vpWidth = 0.0f, vpHeight = 0.0f;
    // Wide screen fills a 16:9 (or wider) window completely; on a narrower
    // window it letterboxes the 16:9 image. Fill window always fills.
    const bool wideFill = wideScreen &&
        (static_cast<float>(w) / static_cast<float>(h) >= (16.0f / 9.0f) - 0.001f);
    if (fillWindow || wideFill) {
        vpWidth = static_cast<float>(w);
        vpHeight = static_cast<float>(h);
    } else {
        // 320x224 (10:7) is the native pixel grid; Wide screen presents it at
        // 16:9 so it fills a 16:9 window instead of leaving side bars.
        const float targetAspect = wideScreen ? (16.0f / 9.0f) : (320.0f / 224.0f);
        const float baseWidth = 320.0f;
        const float baseHeight = baseWidth / targetAspect; // 224 native, 180 wide
        if (integerScale) {
            int scale = std::max(1, std::min(static_cast<int>(w / baseWidth),
                                             static_cast<int>(h / baseHeight)));
            vpWidth = baseWidth * static_cast<float>(scale);
            vpHeight = baseHeight * static_cast<float>(scale);
        } else if (static_cast<float>(w) / static_cast<float>(h) > targetAspect) {
            vpHeight = static_cast<float>(h);
            vpWidth = vpHeight * targetAspect;
        } else {
            vpWidth = static_cast<float>(w);
            vpHeight = vpWidth / targetAspect;
        }
    }
    D3D11_VIEWPORT vp{};
    vp.Width = vpWidth;
    vp.Height = vpHeight;
    vp.TopLeftX = std::max(0.0f, (static_cast<float>(w) - vp.Width) * 0.5f);
    vp.TopLeftY = std::max(0.0f, (static_cast<float>(h) - vp.Height) * 0.5f);
    vp.MaxDepth = 1.0f;
    context_->RSSetViewports(1, &vp);
    context_->Draw(3, 0);

    if (fxaa) {
        // Second pass: filter the scaled scene at window resolution into the
        // real back buffer. The full-screen triangle covers the letterbox too.
        struct FxaaParams { float rcpX, rcpY, pad0, pad1; };
        ID3D11RenderTargetView* back = rtv_.Get();
        context_->OMSetRenderTargets(1, &back, nullptr);
        context_->ClearRenderTargetView(back, clear);
        D3D11_VIEWPORT full{};
        full.Width = static_cast<float>(w);
        full.Height = static_cast<float>(h);
        full.MaxDepth = 1.0f;
        context_->RSSetViewports(1, &full);

        FxaaParams params{1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h), 0.0f, 0.0f};
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (SUCCEEDED(context_->Map(fxaaCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
            std::memcpy(mapped.pData, &params, sizeof(params));
            context_->Unmap(fxaaCb_.Get(), 0);
        }
        context_->PSSetShader(fxaaPs_.Get(), nullptr, 0);
        context_->PSSetConstantBuffers(0, 1, fxaaCb_.GetAddressOf());
        ID3D11ShaderResourceView* srv = sceneView_.Get();
        context_->PSSetShaderResources(0, 1, &srv);
        context_->PSSetSamplers(0, 1, linearSampler_.GetAddressOf());
        context_->Draw(3, 0);

        // Unbind the scene SRV so the next frame can bind it as a render target.
        ID3D11ShaderResourceView* nullSrv = nullptr;
        context_->PSSetShaderResources(0, 1, &nullSrv);
    }
    swapChain_->Present(vsync ? 1 : 0, 0);
}

bool D3D11Renderer::fullscreen(bool enabled) {
    if (!swapChain_) return false;
    fullscreen_ = enabled;
    if (FAILED(swapChain_->SetFullscreenState(enabled ? TRUE : FALSE, nullptr))) return false;
    return true;
}

} // namespace md



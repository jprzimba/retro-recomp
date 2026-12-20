#include "renderer/d3d11_renderer.h"
#include "common/log.h"
#include "common/presentation.h"
#include <d3d11.h>
#include <dxgi1_6.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cstring>

using Microsoft::WRL::ComPtr;

namespace RetroRecomp {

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

		// Catmull-Rom bicubic upscaling of the 320x224 source, used by the Smooth
		// presentation mode. Taps are exact texel centers sampled with the point
		// sampler; the weights do the interpolation. Unlike bilinear upscaling this
		// keeps edges defined (with slight ringing), and the CAS pass afterwards
		// restores the remaining bite.
		const char* kBicubicShaderSource = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Texture2D sceneTex : register(t0);
SamplerState sceneSmp : register(s0);
cbuffer BicubicParams : register(b0) {
    float2 srcSize;
    float2 padding;
};
float4 BicubicPS(VSOut i) : SV_TARGET {
    float2 p = i.uv * srcSize - 0.5;
    float2 base = floor(p);
    float2 f = p - base;
    float2 f2 = f * f;
    float2 f3 = f2 * f;
    float wx[4];
    float wy[4];
    wx[0] = -0.5 * f.x + f2.x - 0.5 * f3.x;
    wx[1] = 1.0 - 2.5 * f2.x + 1.5 * f3.x;
    wx[2] = 0.5 * f.x + 2.0 * f2.x - 1.5 * f3.x;
    wx[3] = -0.5 * f2.x + 0.5 * f3.x;
    wy[0] = -0.5 * f.y + f2.y - 0.5 * f3.y;
    wy[1] = 1.0 - 2.5 * f2.y + 1.5 * f3.y;
    wy[2] = 0.5 * f.y + 2.0 * f2.y - 1.5 * f3.y;
    wy[3] = -0.5 * f2.y + 0.5 * f3.y;
    float3 c = float3(0.0, 0.0, 0.0);
    for (int dy = 0; dy < 4; ++dy) {
        for (int dx = 0; dx < 4; ++dx) {
            float2 tapUv = (base + float2(dx - 1.0, dy - 1.0) + 0.5) / srcSize;
            c += sceneTex.Sample(sceneSmp, tapUv).rgb * (wx[dx] * wy[dy]);
        }
    }
    return float4(saturate(c), 1.0);
}
)";

		// Bloom, FidelityFX CAS sharpening and a CRT/LCD presentation filter. All three
		// share one constant buffer and run at back-buffer resolution; bloom uses a
		// half-resolution float target so highlights can exceed 1.0 without clipping.
		const char* kPostShaderSource = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv : TEXCOORD0;
};
Texture2D mainTex : register(t0);
Texture2D bloomTex : register(t1);
SamplerState smp : register(s0);
cbuffer PostParams : register(b0) {
    float2 rcpFrame;        // 1 / back-buffer size
    float2 bloomTexel;      // 1 / bloom target size
    float bloomThreshold;
    float bloomIntensity;
    float sharpenAmount;
    float crtAmount;
    float bloomEnabled;
    float sharpenEnabled;
    float crtEnabled;
    float pad0;
    float2 screenSize;
    float2 pad1;
};
float luma(float3 c) {
    return dot(c, float3(0.299, 0.587, 0.114));
}
float4 BrightPS(VSOut i) : SV_TARGET {
    float3 c = mainTex.Sample(smp, i.uv).rgb;
    float l = luma(c);
    float k = max(l - bloomThreshold, 0.0);
    return float4(c * (k / max(l, 1e-4)), 1.0);
}
float3 blur9(float2 uv, float2 dir) {
    float3 s = mainTex.Sample(smp, uv).rgb * 0.2270270270;
    s += (mainTex.Sample(smp, uv + dir * 1.0).rgb +
          mainTex.Sample(smp, uv - dir * 1.0).rgb) * 0.1945945946;
    s += (mainTex.Sample(smp, uv + dir * 2.0).rgb +
          mainTex.Sample(smp, uv - dir * 2.0).rgb) * 0.1216216216;
    s += (mainTex.Sample(smp, uv + dir * 3.0).rgb +
          mainTex.Sample(smp, uv - dir * 3.0).rgb) * 0.0540540541;
    s += (mainTex.Sample(smp, uv + dir * 4.0).rgb +
          mainTex.Sample(smp, uv - dir * 4.0).rgb) * 0.0162162162;
    return s;
}
float4 BlurHPS(VSOut i) : SV_TARGET {
    return float4(blur9(i.uv, float2(bloomTexel.x, 0.0)), 1.0);
}
float4 BlurVPS(VSOut i) : SV_TARGET {
    return float4(blur9(i.uv, float2(0.0, bloomTexel.y)), 1.0);
}
// FidelityFX CAS (default 5-tap kernel, per-channel weights). Sharpening is
// reduced where local contrast is already high, so flat pixel-art areas and
// text stay clean while scaled edges regain definition.
float3 casSharpen(float2 uv) {
    float2 px = rcpFrame;
    float3 b = mainTex.Sample(smp, uv + float2(0.0, -1.0) * px).rgb;
    float3 d = mainTex.Sample(smp, uv + float2(-1.0, 0.0) * px).rgb;
    float3 e = mainTex.Sample(smp, uv).rgb;
    float3 f = mainTex.Sample(smp, uv + float2(1.0, 0.0) * px).rgb;
    float3 h = mainTex.Sample(smp, uv + float2(0.0, 1.0) * px).rgb;
    float3 mn = min(min(min(d, e), min(f, b)), h);
    float3 mx = max(max(max(d, e), max(f, b)), h);
    float3 amp = saturate(min(mn, 1.0 - mx) / max(mx, 1e-5));
    amp = sqrt(amp);
    float3 w = amp * (-1.0 / 8.0);
    float3 rcpWeight = 1.0 / (1.0 + 4.0 * w);
    float3 sharp = ((b + d + f + h) * w + e) * rcpWeight;
    return saturate(sharp);
}
float4 CompositePS(VSOut i) : SV_TARGET {
    float2 screenUV = i.uv;
    float2 cc = screenUV * 2.0 - 1.0;
    float2 srcUV = screenUV;
    if (crtEnabled > 0.5) {
        // Barrel distortion. Coordinates outside the image are intentionally
        // left to the sampler's CLAMP address mode: this fills the edges with
        // the border pixels instead of black bars and keeps all content visible.
        float2 warped = cc * (1.0 + 0.020 * dot(cc, cc));
        srcUV = warped * 0.5 + 0.5;
    }
    float3 color = (sharpenEnabled > 0.5) ? casSharpen(srcUV)
                                          : mainTex.Sample(smp, srcUV).rgb;
    if (bloomEnabled > 0.5)
        color += bloomTex.Sample(smp, srcUV).rgb * bloomIntensity;
    color = saturate(color);
    if (crtEnabled > 0.5) {
        // Subtle scanlines, RGB phosphor mask and vignette.
        float scan = 0.96 + 0.04 * cos(screenUV.y * screenSize.y * 2.0943951);
        float m = fmod(floor(screenUV.x * screenSize.x), 3.0);
        float3 mask = (m < 1.0) ? float3(1.0, 0.93, 0.93)
                    : ((m < 2.0) ? float3(0.93, 1.0, 0.93)
                                 : float3(0.93, 0.93, 1.0));
        float vig = 1.0 - 0.10 * dot(cc, cc);
        color *= scan * mask * vig;
    }
    return float4(color, 1.0);
}
)";
	}

	bool D3D11Renderer::init(HWND hwnd, int width, int height, bool vsync) {
		hwnd_ = hwnd;
		width_ = width;
		height_ = height;
		vsync_ = vsync;

		UINT flags = 0;
#ifdef _DEBUG
		flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif
		D3D_FEATURE_LEVEL level {};
		const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0 };
		auto createDevice = [&](UINT createFlags, const D3D_FEATURE_LEVEL* tryLevels, UINT levelCount) -> HRESULT {
			return D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createFlags, tryLevels, levelCount, D3D11_SDK_VERSION, &device_, &level, &context_);
		};
		HRESULT hr = createDevice(flags, levels, 2);
		logDebug("Renderer: device hr=0x%08lX", static_cast<unsigned long>(hr));
		if (FAILED(hr)) {
			// Retry without debug/11.1 flags, then on WARP as a last resort.
			hr = createDevice(0, &levels[1], 1);
		}
		if (FAILED(hr)) {
			hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &levels[1], 1, D3D11_SDK_VERSION, &device_, &level, &context_);
		}
		if (FAILED(hr)) {
			logError("D3D11 device creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		// Use the modern flip-model swap chain. Re-creating a legacy blt-model
		// D3D11 swap chain on a window previously owned by a D3D12 flip-model
		// swap chain left the visible window stuck on the old frame even though
		// D3D11 Present returned S_OK; matching flip-discard avoids that DWM
		// transition issue.
		{
			ComPtr<IDXGIFactory2> factory;
			hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory));
			if (FAILED(hr)) {
				logError("DXGI factory creation failed (0x%08lX)", static_cast<unsigned long>(hr));
				return false;
			}
			DXGI_SWAP_CHAIN_DESC1 sc {};
			sc.Width = static_cast<UINT>(width);
			sc.Height = static_cast<UINT>(height);
			sc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			sc.Stereo = FALSE;
			sc.SampleDesc.Count = 1;
			sc.SampleDesc.Quality = 0;
			sc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			sc.BufferCount = 2;
			sc.Scaling = DXGI_SCALING_STRETCH;
			sc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
			sc.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
			sc.Flags = 0;
			ComPtr<IDXGISwapChain1> swapChain1;
			hr = factory->CreateSwapChainForHwnd(device_.Get(), hwnd, &sc, nullptr, nullptr, &swapChain1);
			if (FAILED(hr)) {
				logError("D3D11 flip swap chain creation failed (0x%08lX)", static_cast<unsigned long>(hr));
				return false;
			}
			swapChain_ = swapChain1;
		}
		if (!createShaders()) {
			return false;
		}
		logDebug("Renderer: shaders ready");
		if (!resize(width, height)) {
			return false;
		}
		logDebug("Renderer: size dependent resources ready");
		logDebug("D3D11: init %dx%d valid=%d", width, height, valid() ? 1 : 0);
		return true;
	}

	bool D3D11Renderer::createShaders() {
		ComPtr<ID3DBlob> vsBlob, psBlob, err;
		logDebug("Renderer: compiling shaders");
		UINT flags = D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3;
		HRESULT hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), nullptr, nullptr, nullptr, "VSMain", "vs_4_0", flags, 0, &vsBlob, &err);
		if (FAILED(hr)) {
			logError("VS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
			return false;
		}
		logDebug("Renderer: VS compiled");
		hr = D3DCompile(kShaderSource, std::strlen(kShaderSource), nullptr, nullptr, nullptr, "PSMain", "ps_4_0", flags, 0, &psBlob, &err);
		if (FAILED(hr)) {
			logError("PS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
			return false;
		}
		logDebug("Renderer: PS compiled");
		ComPtr<ID3DBlob> fxaaBlob;
		err.Reset();
		hr = D3DCompile(kFxaaShaderSource, std::strlen(kFxaaShaderSource), nullptr, nullptr, nullptr, "FxaaPS", "ps_4_0", flags, 0, &fxaaBlob, &err);
		if (FAILED(hr)) {
			logError("FXAA PS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
			return false;
		}
		logDebug("Renderer: FXAA PS compiled");
		auto compilePostPs = [&](const char* entry, ComPtr<ID3D11PixelShader> &out) -> bool {
			ComPtr<ID3DBlob> blob;
			ComPtr<ID3DBlob> compileErr;
			HRESULT r = D3DCompile(kPostShaderSource, std::strlen(kPostShaderSource), nullptr, nullptr, nullptr, entry, "ps_4_0", flags, 0, &blob, &compileErr);
			if (FAILED(r)) {
				logError("%s compile failed: %s", entry, compileErr ? static_cast<const char*>(compileErr->GetBufferPointer()) : "?");
				return false;
			}
			return SUCCEEDED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &out));
		};
		if (!compilePostPs("BrightPS", brightPs_)) {
			return false;
		}
		if (!compilePostPs("BlurHPS", blurHPs_)) {
			return false;
		}
		if (!compilePostPs("BlurVPS", blurVPs_)) {
			return false;
		}
		if (!compilePostPs("CompositePS", compositePs_)) {
			return false;
		}
		logDebug("Renderer: post-processing shaders compiled");
		if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, &vs_))) {
			return false;
		}
		if (FAILED(device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, &ps_))) {
			return false;
		}
		if (FAILED(device_->CreatePixelShader(fxaaBlob->GetBufferPointer(), fxaaBlob->GetBufferSize(), nullptr, &fxaaPs_))) {
			return false;
		}
		logDebug("Renderer: shader objects created");
		// Bicubic upscaling is optional (Smooth mode falls back to nearest).
		{
			ComPtr<ID3DBlob> bicubicBlob;
			err.Reset();
			HRESULT br = D3DCompile(kBicubicShaderSource, std::strlen(kBicubicShaderSource), nullptr, nullptr, nullptr, "BicubicPS", "ps_4_0", flags, 0, &bicubicBlob, &err);
			if (FAILED(br)) {
				logError("Bicubic PS compile failed: %s", err ? static_cast<const char*>(err->GetBufferPointer()) : "?");
			} else if (FAILED(device_->CreatePixelShader(bicubicBlob->GetBufferPointer(), bicubicBlob->GetBufferSize(), nullptr, &bicubicPs_))) {
				logError("Bicubic PS object creation failed");
				bicubicPs_.Reset();
			}
		}

		D3D11_SAMPLER_DESC sd {};
		sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
		sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
		sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
		sd.MinLOD = 0;
		sd.MaxLOD = D3D11_FLOAT32_MAX;
		sd.MaxAnisotropy = 1;
		HRESULT samplerHr = device_->CreateSamplerState(&sd, &sampler_);
		logDebug("Renderer: sampler hr=0x%08lX", static_cast<unsigned long>(samplerHr));
		if (FAILED(samplerHr)) {
			return false;
		}
		sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
		if (FAILED(device_->CreateSamplerState(&sd, &linearSampler_))) {
			return false;
		}

		D3D11_BUFFER_DESC fb {};
		fb.ByteWidth = 16;
		fb.Usage = D3D11_USAGE_DYNAMIC;
		fb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		fb.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(device_->CreateBuffer(&fb, nullptr, &fxaaCb_))) {
			return false;
		}
		if (FAILED(device_->CreateBuffer(&fb, nullptr, &bicubicCb_))) {
			return false;
		}
		fb.ByteWidth = 64;
		if (FAILED(device_->CreateBuffer(&fb, nullptr, &postCb_))) {
			return false;
		}
		logDebug("Renderer: FXAA/post-processing resources created");

		D3D11_RASTERIZER_DESC rd {};
		rd.FillMode = D3D11_FILL_SOLID;
		rd.CullMode = D3D11_CULL_NONE;
		rd.DepthClipEnable = TRUE;
		HRESULT rasterHr = device_->CreateRasterizerState(&rd, &raster_);
		logDebug("Renderer: rasterizer hr=0x%08lX", static_cast<unsigned long>(rasterHr));
		if (FAILED(rasterHr)) {
			return false;
		}
		logDebug("Renderer: rasterizer created");

		D3D11_DEPTH_STENCIL_DESC dd {};
		dd.DepthEnable = FALSE;
		dd.StencilEnable = FALSE;
		HRESULT depthHr = device_->CreateDepthStencilState(&dd, &depth_);
		logDebug("Renderer: depth hr=0x%08lX", static_cast<unsigned long>(depthHr));
		if (FAILED(depthHr)) {
			return false;
		}
		logDebug("Renderer: depth state created");

		if (!ensureSourceTexture(320, 224)) {
			return false;
		}
		textureWidth_ = 320;
		textureHeight_ = 224;
		logDebug("Renderer: texture view created");
		return true;
	}

	bool D3D11Renderer::ensureSourceTexture(int width, int height) {
		if (!device_ || width <= 0 || height <= 0) {
			return false;
		}
		if (texture_ && width == textureWidth_ && height == textureHeight_) {
			return true;
		}
		textureView_.Reset();
		texture_.Reset();
		D3D11_TEXTURE2D_DESC td {};
		td.Width = static_cast<UINT>(width);
		td.Height = static_cast<UINT>(height);
		td.MipLevels = 1;
		td.ArraySize = 1;
		td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_DYNAMIC;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(device_->CreateTexture2D(&td, nullptr, &texture_))) {
			texture_.Reset();
			return false;
		}
		D3D11_SHADER_RESOURCE_VIEW_DESC sv {};
		sv.Format = td.Format;
		sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		sv.Texture2D.MipLevels = 1;
		if (FAILED(device_->CreateShaderResourceView(texture_.Get(), &sv, &textureView_))) {
			textureView_.Reset();
			texture_.Reset();
			return false;
		}
		textureWidth_ = width;
		textureHeight_ = height;
		return true;
	}

	bool D3D11Renderer::resize(int width, int height) {
		if (!swapChain_) {
			return false;
		}
		if (width <= 0 || height <= 0) {
			return true;
		}
		releaseSizeDependent();
		if (width == 0 || height == 0) {
			return true;
		}
		if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
			logError("ResizeBuffers failed");
			return false;
		}
		width_ = width;
		height_ = height;
		ComPtr<ID3D11Texture2D> back;
		if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
			return false;
		}
		if (FAILED(device_->CreateRenderTargetView(back.Get(), nullptr, &rtv_))) {
			return false;
		}

		// Size-dependent targets: the scaled game image, the optional FXAA output,
		// and two half-resolution float targets for the separable bloom blur.
		auto makeTarget = [&](UINT tw, UINT th, DXGI_FORMAT format,
		                      ComPtr<ID3D11Texture2D> &tex,
		                      ComPtr<ID3D11RenderTargetView> &rtv,
		                      ComPtr<ID3D11ShaderResourceView> &srv) -> bool {
			D3D11_TEXTURE2D_DESC d {};
			d.Width = tw;
			d.Height = th;
			d.MipLevels = 1;
			d.ArraySize = 1;
			d.Format = format;
			d.SampleDesc.Count = 1;
			d.Usage = D3D11_USAGE_DEFAULT;
			d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
			if (FAILED(device_->CreateTexture2D(&d, nullptr, &tex))) {
				return false;
			}
			if (FAILED(device_->CreateRenderTargetView(tex.Get(), nullptr, &rtv))) {
				return false;
			}
			if (FAILED(device_->CreateShaderResourceView(tex.Get(), nullptr, &srv))) {
				return false;
			}
			return true;
		};

		if (!makeTarget(static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_B8G8R8A8_UNORM, sceneTexture_, sceneRtv_, sceneView_)) {
			return false;
		}
		if (!makeTarget(static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_B8G8R8A8_UNORM, aaTexture_, aaRtv_, aaView_)) {
			return false;
		}
		const UINT bloomW = std::max(1u, static_cast<UINT>(width) / 2);
		const UINT bloomH = std::max(1u, static_cast<UINT>(height) / 2);
		if (!makeTarget(bloomW, bloomH, DXGI_FORMAT_R16G16B16A16_FLOAT, bloomTextureA_, bloomRtvA_, bloomViewA_)) {
			return false;
		}
		if (!makeTarget(bloomW, bloomH, DXGI_FORMAT_R16G16B16A16_FLOAT, bloomTextureB_, bloomRtvB_, bloomViewB_)) {
			return false;
		}
		return true;
	}

	void D3D11Renderer::releaseSizeDependent() {
		rtv_.Reset();
		sceneRtv_.Reset();
		sceneView_.Reset();
		sceneTexture_.Reset();
		aaRtv_.Reset();
		aaView_.Reset();
		aaTexture_.Reset();
		bloomRtvA_.Reset();
		bloomRtvB_.Reset();
		bloomViewA_.Reset();
		bloomViewB_.Reset();
		bloomTextureA_.Reset();
		bloomTextureB_.Reset();
	}

	void D3D11Renderer::shutdown() {
		if (context_) {
			context_->ClearState();
		}
		releaseSizeDependent();
		textureView_.Reset();
		texture_.Reset();
		sampler_.Reset();
		linearSampler_.Reset();
		fxaaCb_.Reset();
		bicubicCb_.Reset();
		postCb_.Reset();
		vs_.Reset();
		ps_.Reset();
		fxaaPs_.Reset();
		bicubicPs_.Reset();
		brightPs_.Reset();
		blurHPs_.Reset();
		blurVPs_.Reset();
		compositePs_.Reset();
		raster_.Reset();
		depth_.Reset();
		swapChain_.Reset();
		context_.Reset();
		device_.Reset();
	}

	bool D3D11Renderer::upload(const u32* pixels, int width, int height) {
		if (!device_ || !context_ || !pixels || width <= 0 || height <= 0) {
			logWarn("D3D11: upload skipped (texture=%d context=%d)", texture_ ? 1 : 0, context_ ? 1 : 0);
			return false;
		}
		if (!ensureSourceTexture(width, height)) {
			logWarn("D3D11: source texture resize failed (%dx%d)", width, height);
			return false;
		}
		D3D11_MAPPED_SUBRESOURCE mapped {};
		if (FAILED(context_->Map(texture_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			logWarn("D3D11: upload map failed");
			return false;
		}
		for (int y = 0; y < height; ++y) {
			std::memcpy(static_cast<u8*>(mapped.pData) + y * mapped.RowPitch, pixels + static_cast<size_t>(y) * width, static_cast<size_t>(width) * 4);
		}
		context_->Unmap(texture_.Get(), 0);
		return true;
	}

	void D3D11Renderer::present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, bool bloomOn, bool crtOn, bool sharpenOn, int srcWidth, int srcTop, int srcHeight) {
		static int presentLogBudget = 8;
		if (!rtv_ || !swapChain_) {
			if (presentLogBudget-- > 0) {
				logDebug("D3D11: present early return rtv=%d swap=%d", rtv_ ? 1 : 0, swapChain_ ? 1 : 0);
			}
			return;
		}

		// Always size the viewport from the actual back buffer, which WM_SIZE keeps
		// in sync with the client area, so maximizing/resizing scales the picture.
		int w = width_ > 0 ? width_ : windowWidth;
		int h = height_ > 0 ? height_ : windowHeight;
		DXGI_SWAP_CHAIN_DESC scd {};
		if (SUCCEEDED(swapChain_->GetDesc(&scd)) && scd.BufferDesc.Width > 0 && scd.BufferDesc.Height > 0) {
			w = static_cast<int>(scd.BufferDesc.Width);
			h = static_cast<int>(scd.BufferDesc.Height);
		}
		if (w <= 0 || h <= 0 || !sceneRtv_ || !sceneView_) {
			if (presentLogBudget-- > 0) {
				logDebug("D3D11: present early return size w=%d h=%d sceneRtv=%d sceneView=%d", w, h, sceneRtv_ ? 1 : 0, sceneView_ ? 1 : 0);
			}
			return;
		}

		const bool fxaa = antiAliasing == 1 && fxaaPs_ && aaRtv_ && aaView_ && fxaaCb_;
		const bool smooth = antiAliasing == 2 && bicubicPs_ && bicubicCb_;
		const bool bloom = bloomOn && brightPs_ && blurHPs_ && blurVPs_ && bloomRtvA_ && bloomRtvB_ && bloomViewA_ && bloomViewB_;
		const bool sharpen = (sharpenOn || smooth) && compositePs_;
		const bool crt = crtOn && compositePs_;
		const float clear[4] = { 0.02f, 0.02f, 0.03f, 1.0f };
		context_->RSSetState(raster_.Get());
		context_->OMSetDepthStencilState(depth_.Get(), 0);
		context_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context_->IASetInputLayout(nullptr);
		context_->VSSetShader(vs_.Get(), nullptr, 0);

		// Pass 1: scale the active source rectangle of the 320x224 staging
		// texture into the window-sized scene target. Source rows/columns
		// outside that rectangle (H32 side borders or SNES forced-blank
		// overscan rows) are cropped instead of being stretched as bars.
		ID3D11RenderTargetView* scene = sceneRtv_.Get();
		context_->ClearRenderTargetView(scene, clear);
		context_->OMSetRenderTargets(1, &scene, nullptr);
		context_->PSSetShaderResources(0, 1, textureView_.GetAddressOf());
		if (smooth) {
			// Bicubic upscale pass (the source texture is always 320x224);
			// CAS sharpening in the composite pass restores definition.
			struct BicubicParams {
				float srcW, srcH, pad0, pad1;
			};
			BicubicParams bp { static_cast<float>(textureWidth_), static_cast<float>(textureHeight_), 0.0f, 0.0f };
			D3D11_MAPPED_SUBRESOURCE bicubicMapped {};
			if (SUCCEEDED(context_->Map(bicubicCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &bicubicMapped))) {
				std::memcpy(bicubicMapped.pData, &bp, sizeof(bp));
				context_->Unmap(bicubicCb_.Get(), 0);
			}
			context_->PSSetShader(bicubicPs_.Get(), nullptr, 0);
			context_->PSSetConstantBuffers(0, 1, bicubicCb_.GetAddressOf());
			context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
		} else {
			// Nearest upscaling: a linear pre-filter blurred the pixel art
			// (the removed FxaaSmooth mode), including at integer scales
			// where texel centers do not align under bilinear sampling.
			context_->PSSetShader(ps_.Get(), nullptr, 0);
			context_->PSSetSamplers(0, 1, sampler_.GetAddressOf());
		}

		// The active picture is centred horizontally in the staging texture
		// (256-wide H32/SNES pictures carry 32-pixel side borders); vertically
		// SNES supplies the active display band inside the 224-row texture.
		const int activeW = std::clamp(srcWidth, 1, textureWidth_);
		const int activeTop = std::clamp(srcTop, 0, textureHeight_ - 1);
		const int activeH = std::clamp(srcHeight, 1, textureHeight_ - activeTop);
		const PresentSourceRect source {
			(textureWidth_ - activeW) / 2,
			activeTop,
			activeW,
			activeH
		};
		const PresentViewport viewport = computePresentViewport(
			w, h, source, integerScale, wideScreen, fillWindow, textureWidth_, textureHeight_
		);
		D3D11_VIEWPORT vp {};
		vp.TopLeftX = viewport.x;
		vp.TopLeftY = viewport.y;
		vp.Width = viewport.width;
		vp.Height = viewport.height;
		vp.MaxDepth = 1.0f;
		context_->RSSetViewports(1, &vp);
		context_->Draw(3, 0);

		ID3D11ShaderResourceView* mainView = sceneView_.Get();

		// Pass 2: optional FXAA into a separate target so later passes can read it.
		if (fxaa) {
			struct FxaaParams {
				float rcpX, rcpY, pad0, pad1;
			};
			ID3D11RenderTargetView* aa = aaRtv_.Get();
			context_->OMSetRenderTargets(1, &aa, nullptr);
			context_->ClearRenderTargetView(aa, clear);
			D3D11_VIEWPORT full {};
			full.Width = static_cast<float>(w);
			full.Height = static_cast<float>(h);
			full.MaxDepth = 1.0f;
			context_->RSSetViewports(1, &full);

			FxaaParams params { 1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h), 0.0f, 0.0f };
			D3D11_MAPPED_SUBRESOURCE mapped {};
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
			mainView = aaView_.Get();
		}

		const UINT bloomW = std::max(1u, static_cast<UINT>(w) / 2);
		const UINT bloomH = std::max(1u, static_cast<UINT>(h) / 2);
		struct PostConstants {
			float rcpFrameX, rcpFrameY;
			float bloomTexelX, bloomTexelY;
			float bloomThreshold;
			float bloomIntensity;
			float sharpenAmount;
			float crtAmount;
			float bloomEnabled;
			float sharpenEnabled;
			float crtEnabled;
			float pad0;
			float screenWidth, screenHeight;
			float pad1, pad2;
		} pc {
			1.0f / static_cast<float>(w), 1.0f / static_cast<float>(h),
			1.0f / static_cast<float>(bloomW), 1.0f / static_cast<float>(bloomH),
			0.65f, 0.60f, 1.0f, crt ? 1.0f : 0.0f,
			bloom ? 1.0f : 0.0f, sharpen ? 1.0f : 0.0f, crt ? 1.0f : 0.0f, 0.0f,
			static_cast<float>(w), static_cast<float>(h), 0.0f, 0.0f
		};
		D3D11_MAPPED_SUBRESOURCE postMapped {};
		if (SUCCEEDED(context_->Map(postCb_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &postMapped))) {
			std::memcpy(postMapped.pData, &pc, sizeof(pc));
			context_->Unmap(postCb_.Get(), 0);
		}

		// Pass 3: bloom bright-pass and separable Gaussian blur (half resolution).
		if (bloom) {
			D3D11_VIEWPORT bvp {};
			bvp.Width = static_cast<float>(bloomW);
			bvp.Height = static_cast<float>(bloomH);
			bvp.MaxDepth = 1.0f;
			context_->RSSetViewports(1, &bvp);
			context_->PSSetConstantBuffers(0, 1, postCb_.GetAddressOf());
			context_->PSSetSamplers(0, 1, linearSampler_.GetAddressOf());

			ID3D11RenderTargetView* bA = bloomRtvA_.Get();
			context_->OMSetRenderTargets(1, &bA, nullptr);
			context_->PSSetShader(brightPs_.Get(), nullptr, 0);
			ID3D11ShaderResourceView* srv = mainView;
			context_->PSSetShaderResources(0, 1, &srv);
			context_->Draw(3, 0);

			ID3D11RenderTargetView* bB = bloomRtvB_.Get();
			context_->OMSetRenderTargets(1, &bB, nullptr);
			context_->PSSetShader(blurHPs_.Get(), nullptr, 0);
			srv = bloomViewA_.Get();
			context_->PSSetShaderResources(0, 1, &srv);
			context_->Draw(3, 0);

			context_->OMSetRenderTargets(1, &bA, nullptr);
			context_->PSSetShader(blurVPs_.Get(), nullptr, 0);
			srv = bloomViewB_.Get();
			context_->PSSetShaderResources(0, 1, &srv);
			context_->Draw(3, 0);
		}

		// Pass 4: composite bloom + CAS + CRT into the real back buffer.
		ID3D11RenderTargetView* back = rtv_.Get();
		context_->OMSetRenderTargets(1, &back, nullptr);
		context_->ClearRenderTargetView(back, clear);
		D3D11_VIEWPORT full {};
		full.Width = static_cast<float>(w);
		full.Height = static_cast<float>(h);
		full.MaxDepth = 1.0f;
		context_->RSSetViewports(1, &full);
		context_->PSSetShader(compositePs_.Get(), nullptr, 0);
		context_->PSSetConstantBuffers(0, 1, postCb_.GetAddressOf());
		ID3D11ShaderResourceView* srvs[2] = {
			mainView,
			bloom ? bloomViewA_.Get() : sceneView_.Get()
		};
		context_->PSSetShaderResources(0, 2, srvs);
		context_->PSSetSamplers(0, 1, linearSampler_.GetAddressOf());
		context_->Draw(3, 0);

		// Unbind the SRVs so the next frame can bind them as render targets.
		ID3D11ShaderResourceView* nullSrvs[2] = { nullptr, nullptr };
		context_->PSSetShaderResources(0, 2, nullSrvs);
		HRESULT presentHr = swapChain_->Present(vsync ? 1 : 0, 0);
		if (presentLogBudget > 0) {
			--presentLogBudget;
			logDebug("D3D11: present %dx%d hr=0x%08lX src=%dx%d top=%d height=%d", w, h, static_cast<unsigned long>(presentHr), srcWidth, srcHeight, srcTop, srcHeight);
		}
		if (FAILED(presentHr)) {
			logError("D3D11: Present failed (0x%08lX)", static_cast<unsigned long>(presentHr));
		}
	}

	bool D3D11Renderer::fullscreen(bool enabled) {
		if (!swapChain_) {
			return false;
		}
		fullscreen_ = enabled;
		if (FAILED(swapChain_->SetFullscreenState(enabled ? TRUE : FALSE, nullptr))) {
			return false;
		}
		return true;
	}

} // namespace RetroRecomp

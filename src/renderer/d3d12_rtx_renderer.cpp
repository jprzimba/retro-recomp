#include "renderer/d3d12_rtx_renderer.h"
#include "rtx_shaders.h"
#include "common/log.h"
#include "common/paths.h"
#include "common/presentation.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <vector>

#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers.h>
#endif

using Microsoft::WRL::ComPtr;

namespace RetroRecomp {
	namespace {

		constexpr int kStageWidth = 320;
		constexpr int kStageHeight = 224;
		constexpr int kMaxGridWidth = (kStageWidth + 1) / 2; // 160 cells
		constexpr int kMaxGridHeight = (kStageHeight + 1) / 2; // 112 cells
		constexpr u32 kMaxVertices = static_cast<u32>((kMaxGridWidth + 1) * (kMaxGridHeight + 1));
		constexpr u32 kMaxIndices = static_cast<u32>(kMaxGridWidth * kMaxGridHeight * 6);
		constexpr u64 kSourceRowPitch = static_cast<u64>(kStageWidth) * 4;
		constexpr u64 kSourceUploadSize = kSourceRowPitch * kStageHeight;
		constexpr u64 kSceneUploadSize = static_cast<u64>(kStageWidth) * kStageHeight * 8;
		constexpr u64 kVertexUploadSize = static_cast<u64>(kMaxVertices) * sizeof(float) * 3;
		constexpr u64 kIndexUploadSize = static_cast<u64>(kMaxIndices) * sizeof(u32);
		constexpr u64 kSbtRecordSize = D3D12_RAYTRACING_SHADER_TABLE_BYTE_ALIGNMENT; // 64
		constexpr u64 kSbtSize = kSbtRecordSize * 3;
		constexpr u64 kConstantUploadSize = 256;
		constexpr u64 kInstanceUploadSize = 64;

		enum DescriptorSlot : UINT {
			kSrvColor = 0,
			kSrvScene = 1,
			kSrvVertices = 2,
			kSrvTlas = 3,
			kUavColor = 4,
			kUavDepth = 5,
			kUavMotion = 6,
			kSrvColorBlit = 7,
			kSrvDlssBlit = 8,
			kDescriptorCount = 16
		};

		struct SceneConstants {
			float activeRect[4];
			float destRect[4];
			float renderParams[4];
			float effectParams[4];
			float mvScale[4];
		};
		static_assert(sizeof(SceneConstants) == 80, "SceneCB layout must match HLSL");

		u64 alignUp(u64 value, u64 alignment) {
			return (value + alignment - 1) & ~(alignment - 1);
		}

#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		NVSDK_NGX_PerfQuality_Value mapDlssQuality(int mode) {
			switch (static_cast<DlssMode>(mode)) {
				case DlssMode::Balanced:
					return NVSDK_NGX_PerfQuality_Value_Balanced;
				case DlssMode::Performance:
					return NVSDK_NGX_PerfQuality_Value_MaxPerf;
				case DlssMode::UltraPerformance:
					return NVSDK_NGX_PerfQuality_Value_UltraPerformance;
				case DlssMode::Dlaa:
					return NVSDK_NGX_PerfQuality_Value_DLAA;
				case DlssMode::Auto:
				case DlssMode::Quality:
				default:
					return NVSDK_NGX_PerfQuality_Value_MaxQuality;
			}
		}
#endif

#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		float fallbackDlssRatio(int mode) {
			switch (static_cast<DlssMode>(mode)) {
				case DlssMode::Performance:
					return 0.50f;
				case DlssMode::UltraPerformance:
					return 0.333f;
				case DlssMode::Balanced:
					return 0.58f;
				case DlssMode::Dlaa:
					return 1.0f;
				case DlssMode::Auto:
				case DlssMode::Quality:
				default:
					return 0.6666667f;
			}
		}
#endif

		float halton(u32 index, u32 base) {
			float f = 1.0f;
			float r = 0.0f;
			while (index > 0) {
				f /= static_cast<float>(base);
				r += f * static_cast<float>(index % base);
				index /= base;
			}
			return r;
		}

		D3D12_HEAP_PROPERTIES heapProps(D3D12_HEAP_TYPE type) {
			D3D12_HEAP_PROPERTIES p {};
			p.Type = type;
			p.CPUPageProperty = D3D12_CPU_PAGE_PROPERTY_UNKNOWN;
			p.MemoryPoolPreference = D3D12_MEMORY_POOL_UNKNOWN;
			p.CreationNodeMask = 1;
			p.VisibleNodeMask = 1;
			return p;
		}

		D3D12_RESOURCE_DESC bufferDesc(u64 size, D3D12_RESOURCE_FLAGS flags = D3D12_RESOURCE_FLAG_NONE) {
			D3D12_RESOURCE_DESC d {};
			d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
			d.Alignment = 0;
			d.Width = size;
			d.Height = 1;
			d.DepthOrArraySize = 1;
			d.MipLevels = 1;
			d.Format = DXGI_FORMAT_UNKNOWN;
			d.SampleDesc.Count = 1;
			d.SampleDesc.Quality = 0;
			d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
			d.Flags = flags;
			return d;
		}

		D3D12_RESOURCE_DESC textureDesc(int width, int height, DXGI_FORMAT format, D3D12_RESOURCE_FLAGS flags) {
			D3D12_RESOURCE_DESC d {};
			d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D;
			d.Alignment = 0;
			d.Width = static_cast<UINT64>(width);
			d.Height = static_cast<UINT>(height);
			d.DepthOrArraySize = 1;
			d.MipLevels = 1;
			d.Format = format;
			d.SampleDesc.Count = 1;
			d.SampleDesc.Quality = 0;
			d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
			d.Flags = flags;
			return d;
		}

		D3D12_RESOURCE_BARRIER transitionBarrier(ID3D12Resource *resource, D3D12_RESOURCE_STATES before, D3D12_RESOURCE_STATES after) {
			D3D12_RESOURCE_BARRIER b {};
			b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
			b.Transition.pResource = resource;
			b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
			b.Transition.StateBefore = before;
			b.Transition.StateAfter = after;
			return b;
		}

		D3D12_RESOURCE_BARRIER uavBarrier(ID3D12Resource *resource) {
			D3D12_RESOURCE_BARRIER b {};
			b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			b.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
			b.UAV.pResource = resource;
			return b;
		}

		bool buildRootSignature(ID3D12Device *device, const D3D12_ROOT_SIGNATURE_DESC &desc, ComPtr<ID3D12RootSignature> &out, const char *name) {
			ComPtr<ID3DBlob> blob;
			ComPtr<ID3DBlob> error;
			HRESULT hr = D3D12SerializeRootSignature(&desc, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &error);
			if (FAILED(hr)) {
				logError("D3D12: %s root signature serialization failed: %s", name,
					error ? static_cast<const char *>(error->GetBufferPointer()) : "?");
				return false;
			}
			hr = device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&out));
			if (FAILED(hr)) {
				logError("D3D12: %s root signature creation failed (0x%08lX)", name, static_cast<unsigned long>(hr));
				return false;
			}
			return true;
		}

	} // namespace

	bool D3D12RtxRenderer::init(HWND hwnd, int width, int height, bool vsync, bool enableRayTracing, int dlssMode) {
		hwnd_ = hwnd;
		outputWidth_ = std::max(1, width);
		outputHeight_ = std::max(1, height);
		vsync_ = vsync;
		rayTracingRequested_ = enableRayTracing;
		rayTracingActive_ = false;
		dlssMode_ = std::clamp(dlssMode, 0, static_cast<int>(DlssMode::Dlaa));
		uploadedPixels_.assign(static_cast<size_t>(kStageWidth) * kStageHeight, 0xFF050508u);
		uploadedScene_.assign(static_cast<size_t>(kStageWidth) * kStageHeight, ScenePixel {});
		hasUpload_ = false;

		if (!createDeviceAndQueue()) {
			shutdown();
			return false;
		}
		if (!createCommandObjects()) {
			shutdown();
			return false;
		}
		if (!createSwapChain(hwnd, outputWidth_, outputHeight_)) {
			shutdown();
			return false;
		}
		if (!createDescriptorHeaps()) {
			shutdown();
			return false;
		}
		if (!createRootSignatures()) {
			shutdown();
			return false;
		}
		if (!createStaticResources()) {
			shutdown();
			return false;
		}

		D3D12_FEATURE_DATA_D3D12_OPTIONS5 options5 {};
		if (SUCCEEDED(device_->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &options5, sizeof(options5)))) {
			logInfo("D3D12: raytracing tier %d", static_cast<int>(options5.RaytracingTier));
			rayTracingActive_ = rayTracingRequested_ && options5.RaytracingTier >= D3D12_RAYTRACING_TIER_1_0;
		} else {
			logWarn("D3D12: D3D12_OPTIONS5 feature query failed; DXR disabled");
			rayTracingActive_ = false;
		}
		if (rayTracingRequested_ && !rayTracingActive_) {
			logWarn("D3D12: DXR is not available on this adapter; RTX Remastered falls back to the Enhanced path");
		}
		if (rayTracingActive_ && !createAccelerationStructureResources()) {
			logWarn("D3D12: acceleration-structure setup failed; falling back to Enhanced path");
			rayTracingActive_ = false;
		}
		if (!createPipelines()) {
			shutdown();
			return false;
		}
		if (dlssMode_ != static_cast<int>(DlssMode::Off)) {
			initNgx();
		}
		if (!createSizeDependentTargets()) {
			shutdown();
			return false;
		}
		updateStatus();
		logInfo("D3D12: %s", statusText_.c_str());
		return true;
	}

	void D3D12RtxRenderer::shutdown() {
		waitForGpu();
		releaseDlssFeature();
		shutdownNgx();
		releaseSizeDependentTargets();
		readbackBuffer_.Reset();
		dlssOutput_.Reset();
		sourceColor_.Reset();
		sourceColorUpload_.Reset();
		sceneUpload_.Reset();
		vertexUpload_.Reset();
		indexUpload_.Reset();
		constantUpload_.Reset();
		blitConstantUpload_.Reset();
		instanceUpload_.Reset();
		sbtBuffer_.Reset();
		blasResult_.Reset();
		blasScratch_.Reset();
		tlasResult_.Reset();
		tlasScratch_.Reset();
		for (auto &back : backBuffers_) {
			back.Reset();
		}
		rtStateObject_.Reset();
		enhancedPipeline_.Reset();
		blitPipeline_.Reset();
		blitRootSignature_.Reset();
		sceneRootSignature_.Reset();
		srvUavHeap_.Reset();
		rtvHeap_.Reset();
		swapChain_.Reset();
		if (commandListOpen_ && commandList_) {
			commandList_->Close();
		}
		commandListOpen_ = false;
		commandList_.Reset();
		allocator_.Reset();
		queue_.Reset();
		device_.Reset();
		factory_.Reset();
		if (fenceEvent_) {
			CloseHandle(fenceEvent_);
			fenceEvent_ = nullptr;
		}
		fence_.Reset();
		hwnd_ = nullptr;
		outputWidth_ = outputHeight_ = 0;
		renderWidth_ = renderHeight_ = 0;
		frameIndex_ = 0;
		fenceValue_ = 0;
		sourceInShaderState_ = false;
		targetsInShaderState_ = false;
		dlssOutputInShaderState_ = false;
		meshValid_ = false;
		hasUpload_ = false;
		statusText_.clear();
	}

	bool D3D12RtxRenderer::valid() const {
		return device_ && queue_ && swapChain_ && commandList_ && sceneRootSignature_ && blitRootSignature_ && enhancedPipeline_ && blitPipeline_ && colorTarget_;
	}

	bool D3D12RtxRenderer::createDeviceAndQueue() {
		HRESULT hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&factory_));
		if (FAILED(hr)) {
			logError("D3D12: CreateDXGIFactory2 failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}

		ComPtr<IDXGIFactory6> factory6;
		const bool hasFactory6 = SUCCEEDED(factory_.As(&factory6));
		ComPtr<IDXGIAdapter1> chosen;
		for (UINT index = 0;; ++index) {
			ComPtr<IDXGIAdapter1> adapter;
			if (hasFactory6) {
				if (FAILED(factory6->EnumAdapterByGpuPreference(index, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)))) {
					break;
				}
			} else if (FAILED(factory_->EnumAdapters1(index, &adapter))) {
				break;
			}
			DXGI_ADAPTER_DESC1 desc {};
			adapter->GetDesc1(&desc);
			if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
				continue;
			}
			ComPtr<ID3D12Device> base;
			if (SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(&base))) ||
				SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&base)))) {
				if (SUCCEEDED(base.As(&device_))) {
					chosen = adapter;
					logInfo("D3D12: adapter %ls (VRAM %llu MB)", desc.Description, static_cast<unsigned long long>(desc.DedicatedVideoMemory / (1024 * 1024)));
					break;
				}
			}
		}
		if (!device_) {
			logError("D3D12: no hardware device with ID3D12Device5 support found");
			return false;
		}

		D3D12_COMMAND_QUEUE_DESC qd {};
		qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		qd.Priority = D3D12_COMMAND_QUEUE_PRIORITY_NORMAL;
		qd.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
		qd.NodeMask = 0;
		hr = device_->CreateCommandQueue(&qd, IID_PPV_ARGS(&queue_));
		if (FAILED(hr)) {
			logError("D3D12: command queue creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		return true;
	}

	bool D3D12RtxRenderer::createCommandObjects() {
		HRESULT hr = device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator_));
		if (FAILED(hr)) {
			logError("D3D12: command allocator creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		hr = device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, allocator_.Get(), nullptr, IID_PPV_ARGS(&commandList_));
		if (FAILED(hr)) {
			logError("D3D12: command list creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		commandList_->Close();
		commandListOpen_ = false;
		hr = device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_));
		if (FAILED(hr)) {
			logError("D3D12: fence creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		fenceEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		return fenceEvent_ != nullptr;
	}

	bool D3D12RtxRenderer::createSwapChain(HWND hwnd, int width, int height) {
		DXGI_SWAP_CHAIN_DESC1 sd {};
		sd.Width = static_cast<UINT>(std::max(1, width));
		sd.Height = static_cast<UINT>(std::max(1, height));
		sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		sd.Stereo = FALSE;
		sd.SampleDesc.Count = 1;
		sd.SampleDesc.Quality = 0;
		sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		sd.BufferCount = 2;
		sd.Scaling = DXGI_SCALING_STRETCH;
		sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
		sd.Flags = 0;
		ComPtr<IDXGISwapChain1> swapChain1;
		HRESULT hr = factory_->CreateSwapChainForHwnd(queue_.Get(), hwnd, &sd, nullptr, nullptr, &swapChain1);
		if (FAILED(hr)) {
			logError("D3D12: swap chain creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		hr = swapChain1.As(&swapChain_);
		if (FAILED(hr)) {
			logError("D3D12: IDXGISwapChain3 query failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		outputWidth_ = std::max(1, width);
		outputHeight_ = std::max(1, height);
		return true;
	}

	bool D3D12RtxRenderer::createBackBufferRtvs() {
		if (!rtvHeap_) {
			return false;
		}
		D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
		for (UINT i = 0; i < 2; ++i) {
			if (!backBuffers_[i]) {
				if (FAILED(swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffers_[i])))) {
					logError("D3D12: GetBuffer(%u) failed", i);
					return false;
				}
			}
			device_->CreateRenderTargetView(backBuffers_[i].Get(), nullptr, handle);
			handle.ptr += rtvDescriptorSize_;
		}
		return true;
	}

	bool D3D12RtxRenderer::createDescriptorHeaps() {
		D3D12_DESCRIPTOR_HEAP_DESC rtvDesc {};
		rtvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
		rtvDesc.NumDescriptors = 2;
		rtvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
		HRESULT hr = device_->CreateDescriptorHeap(&rtvDesc, IID_PPV_ARGS(&rtvHeap_));
		if (FAILED(hr)) {
			logError("D3D12: RTV descriptor heap creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		rtvDescriptorSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);

		D3D12_DESCRIPTOR_HEAP_DESC srvDesc {};
		srvDesc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
		srvDesc.NumDescriptors = kDescriptorCount;
		srvDesc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		hr = device_->CreateDescriptorHeap(&srvDesc, IID_PPV_ARGS(&srvUavHeap_));
		if (FAILED(hr)) {
			logError("D3D12: SRV/UAV descriptor heap creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		srvUavDescriptorSize_ = device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		return createBackBufferRtvs();
	}

	bool D3D12RtxRenderer::createRootSignatures() {
		D3D12_DESCRIPTOR_RANGE srvRange {};
		srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		srvRange.NumDescriptors = 4;
		srvRange.BaseShaderRegister = 0;
		srvRange.RegisterSpace = 0;
		srvRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

		D3D12_DESCRIPTOR_RANGE uavRange {};
		uavRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
		uavRange.NumDescriptors = 3;
		uavRange.BaseShaderRegister = 0;
		uavRange.RegisterSpace = 0;
		uavRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

		D3D12_ROOT_PARAMETER params[3] {};
		params[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		params[0].Descriptor.ShaderRegister = 0;
		params[0].Descriptor.RegisterSpace = 0;
		params[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		params[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		params[1].DescriptorTable.NumDescriptorRanges = 1;
		params[1].DescriptorTable.pDescriptorRanges = &srvRange;
		params[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;
		params[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		params[2].DescriptorTable.NumDescriptorRanges = 1;
		params[2].DescriptorTable.pDescriptorRanges = &uavRange;
		params[2].ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		D3D12_STATIC_SAMPLER_DESC sampler {};
		sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
		sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
		sampler.MipLODBias = 0.0f;
		sampler.MaxAnisotropy = 1;
		sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
		sampler.BorderColor = D3D12_STATIC_BORDER_COLOR_TRANSPARENT_BLACK;
		sampler.MinLOD = 0.0f;
		sampler.MaxLOD = D3D12_FLOAT32_MAX;
		sampler.ShaderRegister = 0;
		sampler.RegisterSpace = 0;
		sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_ALL;

		D3D12_ROOT_SIGNATURE_DESC sceneDesc {};
		sceneDesc.NumParameters = 3;
		sceneDesc.pParameters = params;
		sceneDesc.NumStaticSamplers = 1;
		sceneDesc.pStaticSamplers = &sampler;
		sceneDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_NONE;
		if (!buildRootSignature(device_.Get(), sceneDesc, sceneRootSignature_, "scene")) {
			return false;
		}

		D3D12_DESCRIPTOR_RANGE blitRange {};
		blitRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
		blitRange.NumDescriptors = 1;
		blitRange.BaseShaderRegister = 0;
		blitRange.RegisterSpace = 0;
		blitRange.OffsetInDescriptorsFromTableStart = D3D12_DESCRIPTOR_RANGE_OFFSET_APPEND;

		D3D12_ROOT_PARAMETER blitParams[2] {};
		blitParams[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
		blitParams[0].DescriptorTable.NumDescriptorRanges = 1;
		blitParams[0].DescriptorTable.pDescriptorRanges = &blitRange;
		blitParams[0].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
		blitParams[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		blitParams[1].Descriptor.ShaderRegister = 0;
		blitParams[1].Descriptor.RegisterSpace = 0;
		blitParams[1].ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

		D3D12_ROOT_SIGNATURE_DESC blitDesc {};
		blitDesc.NumParameters = 2;
		blitDesc.pParameters = blitParams;
		blitDesc.NumStaticSamplers = 1;
		blitDesc.pStaticSamplers = &sampler;
		blitDesc.Flags = D3D12_ROOT_SIGNATURE_FLAG_ALLOW_INPUT_ASSEMBLER_INPUT_LAYOUT;
		return buildRootSignature(device_.Get(), blitDesc, blitRootSignature_, "blit");
	}

	bool D3D12RtxRenderer::createStaticResources() {
		D3D12_RESOURCE_DESC sourceDesc = textureDesc(kStageWidth, kStageHeight, DXGI_FORMAT_B8G8R8A8_UNORM, D3D12_RESOURCE_FLAG_NONE);
		D3D12_HEAP_PROPERTIES defaultHeap = heapProps(D3D12_HEAP_TYPE_DEFAULT);
		HRESULT hr = device_->CreateCommittedResource(
			&defaultHeap, D3D12_HEAP_FLAG_NONE,
			&sourceDesc,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&sourceColor_));
		if (FAILED(hr)) {
			logError("D3D12: source color texture creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		sourceInShaderState_ = false;

		auto createUpload = [&](u64 size, ComPtr<ID3D12Resource> &resource, u8 *&mapped) -> bool {
			D3D12_RESOURCE_DESC desc = bufferDesc(size);
			D3D12_HEAP_PROPERTIES uploadHeap = heapProps(D3D12_HEAP_TYPE_UPLOAD);
			hr = device_->CreateCommittedResource(&uploadHeap, D3D12_HEAP_FLAG_NONE, &desc,
				D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&resource));
			if (FAILED(hr)) {
				logError("D3D12: upload buffer creation failed (%llu bytes, 0x%08lX)", static_cast<unsigned long long>(size), static_cast<unsigned long>(hr));
				return false;
			}
			void *ptr = nullptr;
			hr = resource->Map(0, nullptr, &ptr);
			if (FAILED(hr)) {
				logError("D3D12: upload buffer map failed (0x%08lX)", static_cast<unsigned long>(hr));
				return false;
			}
			mapped = static_cast<u8 *>(ptr);
			return true;
		};

		return createUpload(kSourceUploadSize, sourceColorUpload_, sourceColorUploadMapped_) &&
		       createUpload(kSceneUploadSize, sceneUpload_, sceneUploadMapped_) &&
		       createUpload(kVertexUploadSize, vertexUpload_, vertexUploadMapped_) &&
		       createUpload(kIndexUploadSize, indexUpload_, indexUploadMapped_) &&
		       createUpload(kConstantUploadSize, constantUpload_, constantUploadMapped_) &&
		       createUpload(kConstantUploadSize, blitConstantUpload_, blitConstantUploadMapped_) &&
		       createUpload(kInstanceUploadSize, instanceUpload_, instanceUploadMapped_) &&
		       createUpload(kSbtSize, sbtBuffer_, sbtMapped_);
	}

	bool D3D12RtxRenderer::createPipelines() {
		D3D12_COMPUTE_PIPELINE_STATE_DESC computeDesc {};
		computeDesc.pRootSignature = sceneRootSignature_.Get();
		computeDesc.CS.pShaderBytecode = kEnhancedComputeShader;
		computeDesc.CS.BytecodeLength = static_cast<SIZE_T>(kEnhancedComputeShaderSize);
		HRESULT hr = device_->CreateComputePipelineState(&computeDesc, IID_PPV_ARGS(&enhancedPipeline_));
		if (FAILED(hr)) {
			logError("D3D12: Enhanced compute pipeline creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}

		D3D12_GRAPHICS_PIPELINE_STATE_DESC blitDesc {};
		blitDesc.pRootSignature = blitRootSignature_.Get();
		blitDesc.VS.pShaderBytecode = kBlitVertexShader;
		blitDesc.VS.BytecodeLength = static_cast<SIZE_T>(kBlitVertexShaderSize);
		blitDesc.PS.pShaderBytecode = kBlitPixelShader;
		blitDesc.PS.BytecodeLength = static_cast<SIZE_T>(kBlitPixelShaderSize);
		blitDesc.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
		blitDesc.SampleMask = UINT_MAX;
		blitDesc.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
		blitDesc.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
		blitDesc.RasterizerState.FrontCounterClockwise = FALSE;
		blitDesc.RasterizerState.DepthClipEnable = TRUE;
		blitDesc.DepthStencilState.DepthEnable = FALSE;
		blitDesc.DepthStencilState.StencilEnable = FALSE;
		blitDesc.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
		blitDesc.NumRenderTargets = 1;
		blitDesc.RTVFormats[0] = DXGI_FORMAT_B8G8R8A8_UNORM;
		blitDesc.SampleDesc.Count = 1;
		hr = device_->CreateGraphicsPipelineState(&blitDesc, IID_PPV_ARGS(&blitPipeline_));
		if (FAILED(hr)) {
			logError("D3D12: blit pipeline creation failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}

		if (rayTracingActive_) {
			D3D12_EXPORT_DESC exports[3] {};
			exports[0].Name = L"RayGen";
			exports[1].Name = L"ClosestHit";
			exports[2].Name = L"Miss";
			D3D12_DXIL_LIBRARY_DESC library {};
			library.DXILLibrary.pShaderBytecode = kRtxShaderLib;
			library.DXILLibrary.BytecodeLength = static_cast<SIZE_T>(kRtxShaderLibSize);
			library.NumExports = 3;
			library.pExports = exports;

			D3D12_HIT_GROUP_DESC hitGroup {};
			hitGroup.HitGroupExport = L"HitGroup";
			hitGroup.Type = D3D12_HIT_GROUP_TYPE_TRIANGLES;
			hitGroup.ClosestHitShaderImport = L"ClosestHit";
			hitGroup.AnyHitShaderImport = nullptr;
			hitGroup.IntersectionShaderImport = nullptr;

			D3D12_RAYTRACING_SHADER_CONFIG shaderConfig {};
			shaderConfig.MaxPayloadSizeInBytes = 64;
			shaderConfig.MaxAttributeSizeInBytes = sizeof(float) * 2;

			D3D12_RAYTRACING_PIPELINE_CONFIG pipelineConfig {};
			pipelineConfig.MaxTraceRecursionDepth = 1;

			D3D12_GLOBAL_ROOT_SIGNATURE globalRoot {};
			globalRoot.pGlobalRootSignature = sceneRootSignature_.Get();

			D3D12_STATE_SUBOBJECT subobjects[5] {};
			subobjects[0].Type = D3D12_STATE_SUBOBJECT_TYPE_DXIL_LIBRARY;
			subobjects[0].pDesc = &library;
			subobjects[1].Type = D3D12_STATE_SUBOBJECT_TYPE_HIT_GROUP;
			subobjects[1].pDesc = &hitGroup;
			subobjects[2].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_SHADER_CONFIG;
			subobjects[2].pDesc = &shaderConfig;
			subobjects[3].Type = D3D12_STATE_SUBOBJECT_TYPE_RAYTRACING_PIPELINE_CONFIG;
			subobjects[3].pDesc = &pipelineConfig;
			subobjects[4].Type = D3D12_STATE_SUBOBJECT_TYPE_GLOBAL_ROOT_SIGNATURE;
			subobjects[4].pDesc = &globalRoot;

			D3D12_STATE_OBJECT_DESC stateDesc {};
			stateDesc.Type = D3D12_STATE_OBJECT_TYPE_RAYTRACING_PIPELINE;
			stateDesc.NumSubobjects = 5;
			stateDesc.pSubobjects = subobjects;
			hr = device_->CreateStateObject(&stateDesc, IID_PPV_ARGS(&rtStateObject_));
			if (FAILED(hr)) {
				logError("D3D12: DXR state object creation failed (0x%08lX)", static_cast<unsigned long>(hr));
				return false;
			}
			ComPtr<ID3D12StateObjectProperties> properties;
			hr = rtStateObject_.As(&properties);
			if (FAILED(hr)) {
				logError("D3D12: state object properties query failed");
				return false;
			}
			const void *rayGenId = properties->GetShaderIdentifier(L"RayGen");
			const void *closestHitId = properties->GetShaderIdentifier(L"HitGroup");
			const void *missId = properties->GetShaderIdentifier(L"Miss");
			if (!rayGenId || !closestHitId || !missId) {
				logError("D3D12: missing DXR shader identifier");
				return false;
			}
			std::memset(sbtMapped_, 0, kSbtSize);
			std::memcpy(sbtMapped_ + 0 * kSbtRecordSize, rayGenId, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
			std::memcpy(sbtMapped_ + 1 * kSbtRecordSize, missId, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
			std::memcpy(sbtMapped_ + 2 * kSbtRecordSize, closestHitId, D3D12_SHADER_IDENTIFIER_SIZE_IN_BYTES);
		}
		return true;
	}

	bool D3D12RtxRenderer::createAccelerationStructureResources() {
		D3D12_RAYTRACING_GEOMETRY_DESC geometry {};
		geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
		geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
		geometry.Triangles.VertexBuffer.StartAddress = vertexUpload_->GetGPUVirtualAddress();
		geometry.Triangles.VertexBuffer.StrideInBytes = sizeof(float) * 3;
		geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
		geometry.Triangles.VertexCount = kMaxVertices;
		geometry.Triangles.IndexBuffer = indexUpload_->GetGPUVirtualAddress();
		geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
		geometry.Triangles.IndexCount = kMaxIndices;
		geometry.Triangles.Transform3x4 = 0;

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs {};
		blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		blasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		blasInputs.NumDescs = 1;
		blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		blasInputs.pGeometryDescs = &geometry;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO blasInfo {};
		device_->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &blasInfo);
		if (blasInfo.ResultDataMaxSizeInBytes == 0 || blasInfo.ScratchDataSizeInBytes == 0) {
			logError("D3D12: BLAS prebuild info invalid");
			return false;
		}
		blasResultSize_ = alignUp(blasInfo.ResultDataMaxSizeInBytes, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
		blasScratchSize_ = alignUp(blasInfo.ScratchDataSizeInBytes, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);

		D3D12_RAYTRACING_INSTANCE_DESC *instance = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC *>(instanceUploadMapped_);
		std::memset(instanceUploadMapped_, 0, kInstanceUploadSize);
		instance->Transform[0][0] = 1.0f;
		instance->Transform[1][1] = 1.0f;
		instance->Transform[2][2] = 1.0f;
		instance->InstanceID = 0;
		instance->InstanceMask = 0xFF;
		instance->InstanceContributionToHitGroupIndex = 0;
		instance->Flags = D3D12_RAYTRACING_INSTANCE_FLAG_TRIANGLE_CULL_DISABLE;
		instance->AccelerationStructure = 0;

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs {};
		tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		tlasInputs.NumDescs = 1;
		tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		tlasInputs.InstanceDescs = instanceUpload_->GetGPUVirtualAddress();
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO tlasInfo {};
		device_->GetRaytracingAccelerationStructurePrebuildInfo(&tlasInputs, &tlasInfo);
		if (tlasInfo.ResultDataMaxSizeInBytes == 0) {
			logError("D3D12: TLAS prebuild info invalid");
			return false;
		}
		tlasResultSize_ = alignUp(tlasInfo.ResultDataMaxSizeInBytes, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);
		tlasScratchSize_ = alignUp(tlasInfo.ScratchDataSizeInBytes, D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BYTE_ALIGNMENT);

		auto createDefaultBuffer = [&](u64 size, D3D12_RESOURCE_STATES state, ComPtr<ID3D12Resource> &out) -> bool {
			D3D12_RESOURCE_DESC desc = bufferDesc(size, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
			D3D12_HEAP_PROPERTIES defaultHeap = heapProps(D3D12_HEAP_TYPE_DEFAULT);
			const HRESULT hr = device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
				state, nullptr, IID_PPV_ARGS(&out));
			if (FAILED(hr)) {
				logError("D3D12: acceleration buffer creation failed (%llu bytes, 0x%08lX)", static_cast<unsigned long long>(size), static_cast<unsigned long>(hr));
				return false;
			}
			return true;
		};
		if (!createDefaultBuffer(blasResultSize_, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, blasResult_) ||
			!createDefaultBuffer(blasScratchSize_, D3D12_RESOURCE_STATE_COMMON, blasScratch_) ||
			!createDefaultBuffer(tlasResultSize_, D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE, tlasResult_) ||
			!createDefaultBuffer(tlasScratchSize_, D3D12_RESOURCE_STATE_COMMON, tlasScratch_)) {
			return false;
		}
		instance->AccelerationStructure = blasResult_->GetGPUVirtualAddress();
		return true;
	}

#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
	namespace {
		// Approximation used only if the NGX optimal-settings callback is
		// unavailable; normal runs use the SDK's exact recommended dimensions.
		int dlssTargetRenderWidth(int targetW, float ratio) {
			return std::max(2, static_cast<int>(std::lround(static_cast<float>(targetW) * ratio)));
		}
		int dlssTargetRenderHeight(int targetH, float ratio) {
			return std::max(2, static_cast<int>(std::lround(static_cast<float>(targetH) * ratio)));
		}
	} // namespace
#endif

	void D3D12RtxRenderer::releaseSizeDependentTargets() {
		colorTarget_.Reset();
		depthTarget_.Reset();
		mvTarget_.Reset();
		dlssOutput_.Reset();
		targetsInShaderState_ = false;
		dlssOutputInShaderState_ = false;
	}

	bool D3D12RtxRenderer::createSizeDependentTargets() {
		releaseSizeDependentTargets();
		renderWidth_ = outputWidth_;
		renderHeight_ = outputHeight_;
		bool wantDlss = dlssMode_ != static_cast<int>(DlssMode::Off) && dlssAvailable_;
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		if (wantDlss) {
			unsigned int optW = 0, optH = 0, maxW = 0, maxH = 0, minW = 0, minH = 0;
			float sharpness = 0.0f;
			const NVSDK_NGX_Result result = NGX_DLSS_GET_OPTIMAL_SETTINGS(
				ngxParameters_, static_cast<unsigned int>(outputWidth_), static_cast<unsigned int>(outputHeight_),
				mapDlssQuality(dlssMode_), &optW, &optH, &maxW, &maxH, &minW, &minH, &sharpness);
			if (!NVSDK_NGX_FAILED(result) && optW > 0 && optH > 0) {
				renderWidth_ = static_cast<int>(optW);
				renderHeight_ = static_cast<int>(optH);
			} else {
				logWarn("D3D12: NGX optimal DLSS settings unavailable (0x%08lX); using fallback scale", static_cast<unsigned long>(result));
				const float ratio = fallbackDlssRatio(dlssMode_);
				renderWidth_ = dlssTargetRenderWidth(outputWidth_, ratio);
				renderHeight_ = dlssTargetRenderHeight(outputHeight_, ratio);
			}
		}
#endif
		renderWidth_ = std::clamp(renderWidth_, 2, std::max(2, outputWidth_ * 2));
		renderHeight_ = std::clamp(renderHeight_, 2, std::max(2, outputHeight_ * 2));

		auto createTarget = [&](int w, int h, DXGI_FORMAT format, ComPtr<ID3D12Resource> &out) -> bool {
			D3D12_RESOURCE_DESC desc = textureDesc(w, h, format, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
			D3D12_HEAP_PROPERTIES defaultHeap = heapProps(D3D12_HEAP_TYPE_DEFAULT);
			const HRESULT hr = device_->CreateCommittedResource(&defaultHeap, D3D12_HEAP_FLAG_NONE, &desc,
				D3D12_RESOURCE_STATE_UNORDERED_ACCESS, nullptr, IID_PPV_ARGS(&out));
			if (FAILED(hr)) {
				logError("D3D12: render target %dx%d creation failed (0x%08lX)", w, h, static_cast<unsigned long>(hr));
				return false;
			}
			return true;
		};
		if (!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R8G8B8A8_UNORM, colorTarget_) ||
			!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R32_FLOAT, depthTarget_) ||
			!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R16G16_FLOAT, mvTarget_)) {
			return false;
		}
		if (!createTarget(outputWidth_, outputHeight_, DXGI_FORMAT_R8G8B8A8_UNORM, dlssOutput_)) {
			return false;
		}
		targetsInShaderState_ = false;
		dlssOutputInShaderState_ = false;
		updateDescriptors();

		dlssActive_ = false;
		if (wantDlss) {
			if (createDlssFeature()) {
				dlssActive_ = true;
				dlssReset_ = true;
			} else {
				logWarn("D3D12: DLSS feature creation failed; rendering at native output resolution");
				releaseSizeDependentTargets();
				renderWidth_ = outputWidth_;
				renderHeight_ = outputHeight_;
				if (!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R8G8B8A8_UNORM, colorTarget_) ||
					!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R32_FLOAT, depthTarget_) ||
					!createTarget(renderWidth_, renderHeight_, DXGI_FORMAT_R16G16_FLOAT, mvTarget_) ||
					!createTarget(outputWidth_, outputHeight_, DXGI_FORMAT_R8G8B8A8_UNORM, dlssOutput_)) {
					return false;
				}
				targetsInShaderState_ = false;
				dlssOutputInShaderState_ = false;
				updateDescriptors();
			}
		}
		meshValid_ = false;
		return true;
	}

	void D3D12RtxRenderer::updateDescriptors() {
		if (!srvUavHeap_) {
			return;
		}
		auto cpuAt = [&](UINT index) {
			D3D12_CPU_DESCRIPTOR_HANDLE h = srvUavHeap_->GetCPUDescriptorHandleForHeapStart();
			h.ptr += static_cast<SIZE_T>(index) * srvUavDescriptorSize_;
			return h;
		};

		if (sourceColor_) {
			D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
			srv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
			srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Texture2D.MipLevels = 1;
			device_->CreateShaderResourceView(sourceColor_.Get(), &srv, cpuAt(kSrvColor));
		}
		if (sceneUpload_) {
			D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
			srv.Format = DXGI_FORMAT_UNKNOWN;
			srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Buffer.FirstElement = 0;
			srv.Buffer.NumElements = static_cast<UINT>(kStageWidth * kStageHeight);
			srv.Buffer.StructureByteStride = 8;
			device_->CreateShaderResourceView(sceneUpload_.Get(), &srv, cpuAt(kSrvScene));
		}
		if (vertexUpload_) {
			D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
			srv.Format = DXGI_FORMAT_UNKNOWN;
			srv.ViewDimension = D3D12_SRV_DIMENSION_BUFFER;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Buffer.FirstElement = 0;
			srv.Buffer.NumElements = kMaxVertices;
			srv.Buffer.StructureByteStride = 12;
			device_->CreateShaderResourceView(vertexUpload_.Get(), &srv, cpuAt(kSrvVertices));
		}
		if (tlasResult_) {
			D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
			srv.Format = DXGI_FORMAT_UNKNOWN;
			srv.ViewDimension = D3D12_SRV_DIMENSION_RAYTRACING_ACCELERATION_STRUCTURE;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.RaytracingAccelerationStructure.Location = tlasResult_->GetGPUVirtualAddress();
			device_->CreateShaderResourceView(nullptr, &srv, cpuAt(kSrvTlas));
		}
		auto createUav = [&](ID3D12Resource *resource, DXGI_FORMAT format, UINT slot) {
			if (!resource) {
				return;
			}
			D3D12_UNORDERED_ACCESS_VIEW_DESC uav {};
			uav.Format = format;
			uav.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
			uav.Texture2D.MipSlice = 0;
			uav.Texture2D.PlaneSlice = 0;
			device_->CreateUnorderedAccessView(resource, nullptr, &uav, cpuAt(slot));
		};
		createUav(colorTarget_.Get(), DXGI_FORMAT_R8G8B8A8_UNORM, kUavColor);
		createUav(depthTarget_.Get(), DXGI_FORMAT_R32_FLOAT, kUavDepth);
		createUav(mvTarget_.Get(), DXGI_FORMAT_R16G16_FLOAT, kUavMotion);

		auto createBlitSrv = [&](ID3D12Resource *resource, UINT slot) {
			if (!resource) {
				return;
			}
			D3D12_SHADER_RESOURCE_VIEW_DESC srv {};
			srv.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
			srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
			srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
			srv.Texture2D.MipLevels = 1;
			device_->CreateShaderResourceView(resource, &srv, cpuAt(slot));
		};
		createBlitSrv(colorTarget_.Get(), kSrvColorBlit);
		createBlitSrv(dlssOutput_.Get(), kSrvDlssBlit);
	}

	bool D3D12RtxRenderer::initNgx() {
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		if (ngxInitialized_) {
			return true;
		}
		const std::wstring dataPath = toWide(executableDirectory());
		NVSDK_NGX_Result result = NVSDK_NGX_D3D12_Init_with_ProjectID(
			"7b1f5a3c-2d64-4e1b-9a77-6c2f0e8d4f10",
			NVSDK_NGX_ENGINE_TYPE_CUSTOM,
			"0.1.0",
			dataPath.c_str(),
			device_.Get());
		if (NVSDK_NGX_FAILED(result)) {
			logWarn("D3D12: NGX initialization failed (0x%08lX)", static_cast<unsigned long>(result));
			return false;
		}
		ngxInitialized_ = true;
		result = NVSDK_NGX_D3D12_GetCapabilityParameters(&ngxParameters_);
		if (NVSDK_NGX_FAILED(result) || !ngxParameters_) {
			logWarn("D3D12: NGX capability parameters failed (0x%08lX)", static_cast<unsigned long>(result));
			shutdownNgx();
			return false;
		}
		int available = 0;
		result = NVSDK_NGX_Parameter_GetI(ngxParameters_, NVSDK_NGX_Parameter_SuperSampling_Available, &available);
		if (NVSDK_NGX_FAILED(result) || available == 0) {
			int initResult = 0;
			NVSDK_NGX_Parameter_GetI(ngxParameters_, NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult, &initResult);
			logWarn("D3D12: DLSS not available on this system (available=%d, featureInit=0x%08X)", available, static_cast<unsigned int>(initResult));
			shutdownNgx();
			return false;
		}
		dlssAvailable_ = true;
		logInfo("D3D12: NVIDIA DLSS available (NGX SDK 310.9.16)");
		return true;
#else
		return false;
#endif
	}

	void D3D12RtxRenderer::shutdownNgx() {
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		if (ngxParameters_) {
			NVSDK_NGX_D3D12_DestroyParameters(ngxParameters_);
			ngxParameters_ = nullptr;
		}
		if (ngxInitialized_ && device_) {
			NVSDK_NGX_D3D12_Shutdown1(device_.Get());
			ngxInitialized_ = false;
		}
#endif
		dlssAvailable_ = false;
		ngxParameters_ = nullptr;
	}

	void D3D12RtxRenderer::releaseDlssFeature() {
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		if (dlssHandle_) {
			NVSDK_NGX_D3D12_ReleaseFeature(dlssHandle_);
			dlssHandle_ = nullptr;
		}
#endif
		dlssActive_ = false;
	}

	bool D3D12RtxRenderer::createDlssFeature() {
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
		if (!dlssAvailable_ || !ngxParameters_ || !allocator_ || !commandList_) {
			return false;
		}
		waitForGpu();
		if (commandListOpen_) {
			commandList_->Close();
			commandListOpen_ = false;
		}
		HRESULT hr = allocator_->Reset();
		if (FAILED(hr)) {
			return false;
		}
		hr = commandList_->Reset(allocator_.Get(), nullptr);
		if (FAILED(hr)) {
			return false;
		}
		commandListOpen_ = true;
		NVSDK_NGX_DLSS_Create_Params create {};
		create.Feature.InWidth = static_cast<unsigned int>(renderWidth_);
		create.Feature.InHeight = static_cast<unsigned int>(renderHeight_);
		create.Feature.InTargetWidth = static_cast<unsigned int>(outputWidth_);
		create.Feature.InTargetHeight = static_cast<unsigned int>(outputHeight_);
		create.Feature.InPerfQualityValue = mapDlssQuality(dlssMode_);
		// LDR RGBA8 color, standard linear depth (near=0), full-resolution MVs.
		create.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_None;
		create.InEnableOutputSubrects = false;
		const NVSDK_NGX_Result result = NGX_D3D12_CREATE_DLSS_EXT(
			commandList_.Get(), 1, 1, &dlssHandle_, ngxParameters_, &create);
		commandList_->Close();
		commandListOpen_ = false;
		if (NVSDK_NGX_FAILED(result)) {
			logWarn("D3D12: NGX DLSS CreateFeature failed (0x%08lX)", static_cast<unsigned long>(result));
			// Execute the empty list to keep command-list state clean.
			ID3D12CommandList *lists[] = { commandList_.Get() };
			queue_->ExecuteCommandLists(1, lists);
			waitForGpu();
			dlssHandle_ = nullptr;
			return false;
		}
		ID3D12CommandList *lists[] = { commandList_.Get() };
		queue_->ExecuteCommandLists(1, lists);
		if (!waitForGpu()) {
			releaseDlssFeature();
			return false;
		}
		logInfo("D3D12: DLSS feature created (%dx%d -> %dx%d, mode %d)", renderWidth_, renderHeight_, outputWidth_, outputHeight_, dlssMode_);
		return true;
#else
		return false;
#endif
	}

	bool D3D12RtxRenderer::waitForGpu() {
		if (!queue_ || !fence_ || fenceValue_ == 0) {
			return true;
		}
		if (fence_->GetCompletedValue() < fenceValue_) {
			if (!fenceEvent_) {
				return false;
			}
			HRESULT hr = fence_->SetEventOnCompletion(fenceValue_, fenceEvent_);
			if (FAILED(hr)) {
				return false;
			}
			if (WaitForSingleObject(fenceEvent_, 10000) != WAIT_OBJECT_0) {
				logWarn("D3D12: wait for GPU timed out");
				return false;
			}
		}
		return true;
	}

	bool D3D12RtxRenderer::executeCommandListAndWait() {
		if (!commandListOpen_) {
			return false;
		}
		HRESULT hr = commandList_->Close();
		commandListOpen_ = false;
		if (FAILED(hr)) {
			return false;
		}
		ID3D12CommandList *lists[] = { commandList_.Get() };
		queue_->ExecuteCommandLists(1, lists);
		++fenceValue_;
		if (FAILED(queue_->Signal(fence_.Get(), fenceValue_))) {
			return false;
		}
		return waitForGpu();
	}

	bool D3D12RtxRenderer::resize(int width, int height) {
		if (!swapChain_ || width <= 0 || height <= 0) {
			return true;
		}
		waitForGpu();
		if (commandListOpen_) {
			commandList_->Close();
			commandListOpen_ = false;
		}
		releaseDlssFeature();
		releaseSizeDependentTargets();
		for (auto &back : backBuffers_) {
			back.Reset();
		}
		if (FAILED(swapChain_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height), DXGI_FORMAT_UNKNOWN, 0))) {
			logError("D3D12: ResizeBuffers(%d, %d) failed", width, height);
			return false;
		}
		outputWidth_ = width;
		outputHeight_ = height;
		if (!createBackBufferRtvs()) {
			return false;
		}
		if (!createSizeDependentTargets()) {
			return false;
		}
		updateStatus();
		logInfo("D3D12: resized to %dx%d (%s)", outputWidth_, outputHeight_, statusText_.c_str());
		return true;
	}

	bool D3D12RtxRenderer::upload(const u32 *pixels, int width, int height, const SceneMetadata *scene, int sceneOffsetX, int sceneOffsetY) {
		if (!pixels || width <= 0 || height <= 0) {
			return false;
		}
		std::fill(uploadedPixels_.begin(), uploadedPixels_.end(), 0xFF050508u);
		const int copyW = std::min(width, kStageWidth);
		const int copyH = std::min(height, kStageHeight);
		for (int y = 0; y < copyH; ++y) {
			std::memcpy(uploadedPixels_.data() + static_cast<size_t>(y) * kStageWidth,
				pixels + static_cast<size_t>(y) * width, static_cast<size_t>(copyW) * sizeof(u32));
		}
		uploadedScene_.assign(static_cast<size_t>(kStageWidth) * kStageHeight, ScenePixel {});
		if (scene && scene->width > 0 && scene->height > 0 && scene->pixels.size() >= static_cast<size_t>(scene->width) * scene->height) {
			for (int y = 0; y < scene->height; ++y) {
				const int dstY = y + sceneOffsetY;
				if (dstY < 0 || dstY >= kStageHeight) {
					continue;
				}
				for (int x = 0; x < scene->width; ++x) {
					const int dstX = x + sceneOffsetX;
					if (dstX < 0 || dstX >= kStageWidth) {
						continue;
					}
					uploadedScene_[static_cast<size_t>(dstY) * kStageWidth + dstX] = scene->at(x, y);
				}
			}
		}
		uploadWidth_ = width;
		uploadHeight_ = height;
		hasUpload_ = true;
		return true;
	}

	void D3D12RtxRenderer::buildMeshForPresent(int srcWidth, int srcTop, int srcHeight) {
		const int activeW = std::clamp(srcWidth, 1, kStageWidth);
		const int activeTop = std::clamp(srcTop, 0, kStageHeight - 1);
		const int activeH = std::clamp(srcHeight, 1, kStageHeight - activeTop);
		const int srcX = (kStageWidth - activeW) / 2;
		const u32 gridW = static_cast<u32>(std::max(1, (activeW + 1) / 2));
		const u32 gridH = static_cast<u32>(std::max(1, (activeH + 1) / 2));
		const u32 vertices = (gridW + 1) * (gridH + 1);
		const u32 indices = gridW * gridH * 6;
		const float aspect = static_cast<float>(activeW) / static_cast<float>(activeH);

		float *vertexOut = reinterpret_cast<float *>(vertexUploadMapped_);
		// Box-filter the layer depth before building the height field. A raw
		// hard depth edge turns every sprite/text outline into a vertical cliff
		// whose normals produce dark halos under the DXR lighting pass; a small
		// blur spreads the relief over a few pixels while the BLAS still stays a
		// genuine 2.5D height surface.
		constexpr int kReliefRadius = 2;
		constexpr float kReliefRange = 0.45f;
		for (u32 gy = 0; gy <= gridH; ++gy) {
			int sy = activeTop + static_cast<int>((static_cast<u64>(gy) * static_cast<u64>(activeH)) / gridH);
			sy = std::clamp(sy, activeTop, activeTop + activeH - 1);
			for (u32 gx = 0; gx <= gridW; ++gx) {
				int sx = srcX + static_cast<int>((static_cast<u64>(gx) * static_cast<u64>(activeW)) / gridW);
				sx = std::clamp(sx, srcX, srcX + activeW - 1);
				float heightSum = 0.0f;
				int count = 0;
				for (int dy = -kReliefRadius; dy <= kReliefRadius; ++dy) {
					const int py = std::clamp(sy + dy, activeTop, activeTop + activeH - 1);
					for (int dx = -kReliefRadius; dx <= kReliefRadius; ++dx) {
						const int px = std::clamp(sx + dx, srcX, srcX + activeW - 1);
						const ScenePixel &sp = uploadedScene_[static_cast<size_t>(py) * kStageWidth + px];
						heightSum += 1.0f - static_cast<float>(sp.depth) / 255.0f;
						++count;
					}
				}
				const float height = count > 0 ? heightSum / static_cast<float>(count) : 0.0f;
				const float z = 0.08f + height * kReliefRange;
				const float wx = (static_cast<float>(gx) / static_cast<float>(gridW) * 2.0f - 1.0f) * aspect;
				const float wy = 1.0f - static_cast<float>(gy) / static_cast<float>(gridH) * 2.0f;
				const size_t base = (static_cast<size_t>(gy) * (gridW + 1) + gx) * 3;
				vertexOut[base + 0] = wx;
				vertexOut[base + 1] = wy;
				vertexOut[base + 2] = z;
			}
		}

		u32 *indexOut = reinterpret_cast<u32 *>(indexUploadMapped_);
		u32 cursor = 0;
		for (u32 cy = 0; cy < gridH; ++cy) {
			for (u32 cx = 0; cx < gridW; ++cx) {
				const u32 i00 = cy * (gridW + 1) + cx;
				const u32 i10 = i00 + 1;
				const u32 i01 = i00 + gridW + 1;
				const u32 i11 = i01 + 1;
				indexOut[cursor++] = i00;
				indexOut[cursor++] = i10;
				indexOut[cursor++] = i01;
				indexOut[cursor++] = i10;
				indexOut[cursor++] = i11;
				indexOut[cursor++] = i01;
			}
		}

		lastSrcWidth_ = activeW;
		lastSrcTop_ = activeTop;
		lastSrcHeight_ = activeH;
		lastGridW_ = gridW;
		lastGridH_ = gridH;
		lastVertexCount_ = vertices;
		lastIndexCount_ = indices;
		meshValid_ = true;
	}

	bool D3D12RtxRenderer::createAccelerationStructures() {
		if (!rayTracingActive_ || !meshValid_ || !blasResult_ || !tlasResult_ || !commandListOpen_) {
			return false;
		}
		D3D12_RAYTRACING_GEOMETRY_DESC geometry {};
		geometry.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES;
		geometry.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
		geometry.Triangles.VertexBuffer.StartAddress = vertexUpload_->GetGPUVirtualAddress();
		geometry.Triangles.VertexBuffer.StrideInBytes = sizeof(float) * 3;
		geometry.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT;
		geometry.Triangles.VertexCount = lastVertexCount_;
		geometry.Triangles.IndexBuffer = indexUpload_->GetGPUVirtualAddress();
		geometry.Triangles.IndexFormat = DXGI_FORMAT_R32_UINT;
		geometry.Triangles.IndexCount = lastIndexCount_;
		geometry.Triangles.Transform3x4 = 0;

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS blasInputs {};
		blasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		blasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		blasInputs.NumDescs = 1;
		blasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		blasInputs.pGeometryDescs = &geometry;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO blasInfo {};
		device_->GetRaytracingAccelerationStructurePrebuildInfo(&blasInputs, &blasInfo);
		if (blasInfo.ResultDataMaxSizeInBytes > blasResultSize_ || blasInfo.ScratchDataSizeInBytes > blasScratchSize_) {
			logError("D3D12: BLAS build exceeds reserved capacity");
			return false;
		}
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC blasDesc {};
		blasDesc.DestAccelerationStructureData = blasResult_->GetGPUVirtualAddress();
		blasDesc.Inputs = blasInputs;
		blasDesc.ScratchAccelerationStructureData = blasScratch_->GetGPUVirtualAddress();
		commandList_->BuildRaytracingAccelerationStructure(&blasDesc, 0, nullptr);
		D3D12_RESOURCE_BARRIER blasBarrier = uavBarrier(blasResult_.Get());
		commandList_->ResourceBarrier(1, &blasBarrier);

		D3D12_RAYTRACING_INSTANCE_DESC *instance = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC *>(instanceUploadMapped_);
		instance->AccelerationStructure = blasResult_->GetGPUVirtualAddress();

		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS tlasInputs {};
		tlasInputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL;
		tlasInputs.Flags = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;
		tlasInputs.NumDescs = 1;
		tlasInputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		tlasInputs.InstanceDescs = instanceUpload_->GetGPUVirtualAddress();
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC tlasDesc {};
		tlasDesc.DestAccelerationStructureData = tlasResult_->GetGPUVirtualAddress();
		tlasDesc.Inputs = tlasInputs;
		tlasDesc.ScratchAccelerationStructureData = tlasScratch_->GetGPUVirtualAddress();
		commandList_->BuildRaytracingAccelerationStructure(&tlasDesc, 0, nullptr);
		D3D12_RESOURCE_BARRIER tlasBarrier = uavBarrier(tlasResult_.Get());
		commandList_->ResourceBarrier(1, &tlasBarrier);
		return true;
	}

	bool D3D12RtxRenderer::present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, int srcWidth, int srcTop, int srcHeight) {
		if (!valid() || !hasUpload_) {
			return false;
		}
		(void)windowWidth;
		(void)windowHeight;
		(void)antiAliasing;
		if (!waitForGpu()) {
			return false;
		}
		if (commandListOpen_) {
			commandList_->Close();
			commandListOpen_ = false;
		}
		if (FAILED(allocator_->Reset())) {
			return false;
		}
		if (FAILED(commandList_->Reset(allocator_.Get(), nullptr))) {
			return false;
		}
		commandListOpen_ = true;

		{
			ID3D12DescriptorHeap *heaps[] = { srvUavHeap_.Get() };
			commandList_->SetDescriptorHeaps(1, heaps);
		}

		const int activeW = std::clamp(srcWidth, 1, kStageWidth);
		const int activeTop = std::clamp(srcTop, 0, kStageHeight - 1);
		const int activeH = std::clamp(srcHeight, 1, kStageHeight - activeTop);

		// Upload the classic frame into the 320x224 staging texture.
		if (sourceInShaderState_) {
			D3D12_RESOURCE_BARRIER barrier = transitionBarrier(sourceColor_.Get(), D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
			commandList_->ResourceBarrier(1, &barrier);
		}
		const u64 sourceSize = kSourceUploadSize;
		std::memcpy(sourceColorUploadMapped_, uploadedPixels_.data(), static_cast<size_t>(sourceSize));
		D3D12_TEXTURE_COPY_LOCATION srcLoc {};
		srcLoc.pResource = sourceColorUpload_.Get();
		srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		srcLoc.PlacedFootprint.Offset = 0;
		srcLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		srcLoc.PlacedFootprint.Footprint.Width = kStageWidth;
		srcLoc.PlacedFootprint.Footprint.Height = kStageHeight;
		srcLoc.PlacedFootprint.Footprint.Depth = 1;
		srcLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(kSourceRowPitch);
		D3D12_TEXTURE_COPY_LOCATION dstLoc {};
		dstLoc.pResource = sourceColor_.Get();
		dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		dstLoc.SubresourceIndex = 0;
		commandList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
		{
			D3D12_RESOURCE_BARRIER barrier = transitionBarrier(sourceColor_.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			commandList_->ResourceBarrier(1, &barrier);
			sourceInShaderState_ = true;
		}

		// Pack SceneMetadata and build the height-field mesh for this frame.
		u32 *packed = reinterpret_cast<u32 *>(sceneUploadMapped_);
		for (size_t i = 0; i < uploadedScene_.size(); ++i) {
			const ScenePixel &sp = uploadedScene_[i];
			packed[i * 2 + 0] = static_cast<u32>(sp.layer) |
				(static_cast<u32>(sp.depth) << 8) |
				(static_cast<u32>(sp.layers) << 16) |
				(static_cast<u32>(sp.flags) << 24);
			packed[i * 2 + 1] = static_cast<u32>(static_cast<u16>(sp.motionX)) |
				(static_cast<u32>(static_cast<u16>(sp.motionY)) << 16);
		}
		buildMeshForPresent(activeW, activeTop, activeH);

		// Presentation geometry: same active-picture crop as the D3D11 path.
		const PresentSourceRect source {
			(kStageWidth - activeW) / 2,
			activeTop,
			activeW,
			activeH
		};
		const PresentViewport vp = computePresentViewport(outputWidth_, outputHeight_, source, integerScale, wideScreen, fillWindow);
		const float destL = (vp.x + (static_cast<float>(source.x) / kStageWidth) * vp.width) / static_cast<float>(outputWidth_);
		const float destR = (vp.x + (static_cast<float>(source.x + source.width) / kStageWidth) * vp.width) / static_cast<float>(outputWidth_);
		const float destT = (vp.y + (static_cast<float>(source.y) / kStageHeight) * vp.height) / static_cast<float>(outputHeight_);
		const float destB = (vp.y + (static_cast<float>(source.y + source.height) / kStageHeight) * vp.height) / static_cast<float>(outputHeight_);
		const bool frameDlss = dlssActive_ && dlssHandle_ != nullptr;
		const float jitterX = frameDlss ? halton(static_cast<u32>(frameIndex_ + 1), 2) - 0.5f : 0.0f;
		const float jitterY = frameDlss ? halton(static_cast<u32>(frameIndex_ + 1), 3) - 0.5f : 0.0f;

		SceneConstants constants {};
		constants.activeRect[0] = static_cast<float>(source.x);
		constants.activeRect[1] = static_cast<float>(source.y);
		constants.activeRect[2] = static_cast<float>(source.width);
		constants.activeRect[3] = static_cast<float>(source.height);
		constants.destRect[0] = destL;
		constants.destRect[1] = destT;
		constants.destRect[2] = destR;
		constants.destRect[3] = destB;
		constants.renderParams[0] = static_cast<float>(renderWidth_);
		constants.renderParams[1] = static_cast<float>(renderHeight_);
		constants.renderParams[2] = static_cast<float>(lastGridW_);
		constants.renderParams[3] = static_cast<float>(lastGridH_);
		constants.effectParams[0] = jitterX;
		constants.effectParams[1] = jitterY;
		constants.effectParams[2] = rayTracingActive_ ? 1.0f : 0.0f;
		constants.effectParams[3] = static_cast<float>(frameIndex_);
		constants.mvScale[0] = ((destR - destL) * renderWidth_) / static_cast<float>(source.width);
		constants.mvScale[1] = ((destB - destT) * renderHeight_) / static_cast<float>(source.height);
		constants.mvScale[2] = static_cast<float>(source.width) / static_cast<float>(source.height);
		constants.mvScale[3] = 1.0f;
		std::memset(constantUploadMapped_, 0, kConstantUploadSize);
		std::memcpy(constantUploadMapped_, &constants, sizeof(constants));

		{
			const D3D12_RESOURCE_STATES before = targetsInShaderState_ ? D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
			if (targetsInShaderState_) {
				D3D12_RESOURCE_BARRIER bars[3] = {
					transitionBarrier(colorTarget_.Get(), before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
					transitionBarrier(depthTarget_.Get(), before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS),
					transitionBarrier(mvTarget_.Get(), before, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)
				};
				commandList_->ResourceBarrier(3, bars);
			}
		}

		D3D12_GPU_DESCRIPTOR_HANDLE srvTable = srvUavHeap_->GetGPUDescriptorHandleForHeapStart();
		{
			D3D12_GPU_DESCRIPTOR_HANDLE uavTable = srvTable;
			uavTable.ptr += static_cast<UINT64>(kUavColor) * srvUavDescriptorSize_;
			commandList_->SetComputeRootSignature(sceneRootSignature_.Get());
			commandList_->SetComputeRootConstantBufferView(0, constantUpload_->GetGPUVirtualAddress());
			commandList_->SetComputeRootDescriptorTable(1, srvTable);
			commandList_->SetComputeRootDescriptorTable(2, uavTable);
		}

		if (rayTracingActive_) {
			if (!createAccelerationStructures()) {
				return false;
			}
			commandList_->SetPipelineState1(rtStateObject_.Get());
			D3D12_DISPATCH_RAYS_DESC rays {};
			const D3D12_GPU_VIRTUAL_ADDRESS sbt = sbtBuffer_->GetGPUVirtualAddress();
			rays.RayGenerationShaderRecord.StartAddress = sbt;
			rays.RayGenerationShaderRecord.SizeInBytes = kSbtRecordSize;
			rays.MissShaderTable.StartAddress = sbt + kSbtRecordSize;
			rays.MissShaderTable.SizeInBytes = kSbtRecordSize;
			rays.MissShaderTable.StrideInBytes = kSbtRecordSize;
			rays.HitGroupTable.StartAddress = sbt + 2 * kSbtRecordSize;
			rays.HitGroupTable.SizeInBytes = kSbtRecordSize;
			rays.HitGroupTable.StrideInBytes = kSbtRecordSize;
			rays.Width = static_cast<UINT>(renderWidth_);
			rays.Height = static_cast<UINT>(renderHeight_);
			rays.Depth = 1;
			commandList_->DispatchRays(&rays);
		} else {
			commandList_->SetPipelineState(enhancedPipeline_.Get());
			const UINT groupsX = static_cast<UINT>((renderWidth_ + 7) / 8);
			const UINT groupsY = static_cast<UINT>((renderHeight_ + 7) / 8);
			commandList_->Dispatch(groupsX, groupsY, 1);
		}

		{
			D3D12_RESOURCE_BARRIER bars[3] = {
				transitionBarrier(colorTarget_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE),
				transitionBarrier(depthTarget_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE),
				transitionBarrier(mvTarget_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE)
			};
			commandList_->ResourceBarrier(3, bars);
			targetsInShaderState_ = true;
		}

		bool usedDlss = false;
		if (frameDlss) {
			if (dlssOutputInShaderState_) {
				D3D12_RESOURCE_BARRIER barrier = transitionBarrier(dlssOutput_.Get(), D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
				commandList_->ResourceBarrier(1, &barrier);
			}
#if defined(RETRO_HAS_DLSS) && RETRO_HAS_DLSS
			NVSDK_NGX_D3D12_DLSS_Eval_Params eval {};
			eval.Feature.pInColor = colorTarget_.Get();
			eval.Feature.pInOutput = dlssOutput_.Get();
			eval.Feature.InSharpness = 0.0f;
			eval.pInDepth = depthTarget_.Get();
			eval.pInMotionVectors = mvTarget_.Get();
			eval.InJitterOffsetX = jitterX;
			eval.InJitterOffsetY = jitterY;
			eval.InRenderSubrectDimensions.Width = static_cast<unsigned int>(renderWidth_);
			eval.InRenderSubrectDimensions.Height = static_cast<unsigned int>(renderHeight_);
			eval.InReset = dlssReset_ ? 1 : 0;
			eval.InMVScaleX = 1.0f;
			eval.InMVScaleY = 1.0f;
			eval.InPreExposure = 1.0f;
			eval.InExposureScale = 1.0f;
			const NVSDK_NGX_Result result = NGX_D3D12_EVALUATE_DLSS_EXT(commandList_.Get(), dlssHandle_, ngxParameters_, &eval);
			if (!NVSDK_NGX_FAILED(result)) {
				D3D12_RESOURCE_BARRIER barrier = transitionBarrier(dlssOutput_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
				commandList_->ResourceBarrier(1, &barrier);
				dlssOutputInShaderState_ = true;
				usedDlss = true;
				dlssReset_ = false;
			} else {
				logWarn("D3D12: DLSS EvaluateFeature failed (0x%08lX); using native render target", static_cast<unsigned long>(result));
				dlssActive_ = false;
				D3D12_RESOURCE_BARRIER barrier = transitionBarrier(dlssOutput_.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE);
				commandList_->ResourceBarrier(1, &barrier);
				dlssOutputInShaderState_ = true;
			}
#endif
		}
		lastUsedDlss_ = usedDlss;
		{
			struct BlitConstants {
				float texelX;
				float texelY;
				float sharpness;
				float pad;
			};
			const BlitConstants blitConstants {
				1.0f / static_cast<float>(outputWidth_),
				1.0f / static_cast<float>(outputHeight_),
				usedDlss ? 0.35f : 0.0f,
				0.0f
			};
			std::memset(blitConstantUploadMapped_, 0, kConstantUploadSize);
			std::memcpy(blitConstantUploadMapped_, &blitConstants, sizeof(blitConstants));
		}

		UINT backIndex = swapChain_->GetCurrentBackBufferIndex();
		ID3D12Resource *backBuffer = backBuffers_[backIndex].Get();
		D3D12_CPU_DESCRIPTOR_HANDLE rtvHandle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
		rtvHandle.ptr += static_cast<SIZE_T>(backIndex) * rtvDescriptorSize_;
		D3D12_RESOURCE_BARRIER toRtv = transitionBarrier(backBuffer, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET);
		commandList_->ResourceBarrier(1, &toRtv);
		commandList_->OMSetRenderTargets(1, &rtvHandle, FALSE, nullptr);
		commandList_->SetGraphicsRootSignature(blitRootSignature_.Get());
		commandList_->SetPipelineState(blitPipeline_.Get());
		const UINT sourceSlot = usedDlss ? kSrvDlssBlit : kSrvColorBlit;
		D3D12_GPU_DESCRIPTOR_HANDLE blitDescriptor = srvUavHeap_->GetGPUDescriptorHandleForHeapStart();
		blitDescriptor.ptr += static_cast<UINT64>(sourceSlot) * srvUavDescriptorSize_;
		commandList_->SetGraphicsRootDescriptorTable(0, blitDescriptor);
		commandList_->SetGraphicsRootConstantBufferView(1, blitConstantUpload_->GetGPUVirtualAddress());
		D3D12_VIEWPORT viewport {};
		viewport.Width = static_cast<float>(outputWidth_);
		viewport.Height = static_cast<float>(outputHeight_);
		viewport.MaxDepth = 1.0f;
		commandList_->RSSetViewports(1, &viewport);
		D3D12_RECT scissor { 0, 0, outputWidth_, outputHeight_ };
		commandList_->RSSetScissorRects(1, &scissor);
		commandList_->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		commandList_->DrawInstanced(3, 1, 0, 0);
		D3D12_RESOURCE_BARRIER toPresent = transitionBarrier(backBuffer, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT);
		commandList_->ResourceBarrier(1, &toPresent);

		HRESULT hr = commandList_->Close();
		commandListOpen_ = false;
		if (FAILED(hr)) {
			logError("D3D12: command list close failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		ID3D12CommandList *lists[] = { commandList_.Get() };
		queue_->ExecuteCommandLists(1, lists);
		++fenceValue_;
		if (FAILED(queue_->Signal(fence_.Get(), fenceValue_))) {
			logError("D3D12: queue signal failed");
			return false;
		}
		hr = swapChain_->Present(vsync ? 1 : 0, 0);
		if (FAILED(hr)) {
			logError("D3D12: Present failed (0x%08lX)", static_cast<unsigned long>(hr));
			return false;
		}
		++frameIndex_;
		return true;
	}

	bool D3D12RtxRenderer::fullscreen(bool enabled) {
		if (!swapChain_) {
			return false;
		}
		return SUCCEEDED(swapChain_->SetFullscreenState(enabled ? TRUE : FALSE, nullptr));
	}

	bool D3D12RtxRenderer::captureLastFrame(std::vector<u32> &rgba, int &width, int &height) {
		if (!valid() || !hasUpload_) {
			return false;
		}
		waitForGpu();
		ID3D12Resource *source = lastUsedDlss_ ? dlssOutput_.Get() : colorTarget_.Get();
		const int w = lastUsedDlss_ ? outputWidth_ : renderWidth_;
		const int h = lastUsedDlss_ ? outputHeight_ : renderHeight_;
		const u64 rowPitch = alignUp(static_cast<u64>(w) * 4, 256);
		const u64 total = rowPitch * static_cast<u64>(h);
		ComPtr<ID3D12Resource> readback;
		D3D12_RESOURCE_DESC desc = bufferDesc(total);
		D3D12_HEAP_PROPERTIES readbackHeap = heapProps(D3D12_HEAP_TYPE_READBACK);
		HRESULT hr = device_->CreateCommittedResource(&readbackHeap, D3D12_HEAP_FLAG_NONE, &desc,
			D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&readback));
		if (FAILED(hr)) {
			return false;
		}
		if (commandListOpen_) {
			commandList_->Close();
			commandListOpen_ = false;
		}
		if (FAILED(allocator_->Reset()) || FAILED(commandList_->Reset(allocator_.Get(), nullptr))) {
			return false;
		}
		commandListOpen_ = true;
		const D3D12_RESOURCE_STATES previous = lastUsedDlss_ ? D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_ALL_SHADER_RESOURCE;
		D3D12_RESOURCE_BARRIER toCopy = transitionBarrier(source, previous, D3D12_RESOURCE_STATE_COPY_SOURCE);
		commandList_->ResourceBarrier(1, &toCopy);
		D3D12_TEXTURE_COPY_LOCATION srcLoc {};
		srcLoc.pResource = source;
		srcLoc.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		srcLoc.SubresourceIndex = 0;
		D3D12_TEXTURE_COPY_LOCATION dstLoc {};
		dstLoc.pResource = readback.Get();
		dstLoc.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
		dstLoc.PlacedFootprint.Offset = 0;
		dstLoc.PlacedFootprint.Footprint.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		dstLoc.PlacedFootprint.Footprint.Width = static_cast<UINT>(w);
		dstLoc.PlacedFootprint.Footprint.Height = static_cast<UINT>(h);
		dstLoc.PlacedFootprint.Footprint.Depth = 1;
		dstLoc.PlacedFootprint.Footprint.RowPitch = static_cast<UINT>(rowPitch);
		commandList_->CopyTextureRegion(&dstLoc, 0, 0, 0, &srcLoc, nullptr);
		D3D12_RESOURCE_BARRIER fromCopy = transitionBarrier(source, D3D12_RESOURCE_STATE_COPY_SOURCE, previous);
		commandList_->ResourceBarrier(1, &fromCopy);
		if (!executeCommandListAndWait()) {
			return false;
		}
		void *mapped = nullptr;
		D3D12_RANGE range { 0, static_cast<SIZE_T>(total) };
		if (FAILED(readback->Map(0, &range, &mapped))) {
			return false;
		}
		rgba.resize(static_cast<size_t>(w) * h);
		for (int y = 0; y < h; ++y) {
			std::memcpy(rgba.data() + static_cast<size_t>(y) * w,
				static_cast<const u8 *>(mapped) + static_cast<size_t>(y) * rowPitch, static_cast<size_t>(w) * 4);
		}
		readback->Unmap(0, nullptr);
		width = w;
		height = h;
		return true;
	}

	void D3D12RtxRenderer::updateStatus() {
		char buf[256] {};
		const int mode = rayTracingActive_ ? 2 : 0;
		const char *profile = mode == 2 ? "RTX Remastered (DXR)" : "Enhanced";
		const char *dlss = dlssActive_ ? "DLSS active" : (dlssAvailable_ ? "DLSS idle" : "DLSS unavailable/off");
		std::snprintf(buf, sizeof(buf), "%s, %s, render %dx%d -> output %dx%d", profile, dlss, renderWidth_, renderHeight_, outputWidth_, outputHeight_);
		statusText_ = buf;
	}

} // namespace RetroRecomp


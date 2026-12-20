#pragma once
// D3D12 renderer for the Enhanced and RTX Remastered graphics profiles.
//
// Enhanced: a compute shader relights the reconstructed 2.5D scene from the
// shared SceneMetadata depth buffer and optionally feeds DLSS.
// RTX Remastered: a DXR ray-tracing pipeline traces primary rays against a
// per-frame height-field BLAS/TLAS (reconstructed from SceneMetadata) plus
// secondary shadow, ambient-occlusion and reflection rays, then optionally
// feeds NVIDIA DLSS Super Resolution / DLAA.
//
// The classic D3D11Renderer remains the Classic profile and the fallback when
// D3D12 or DXR cannot be created.
#include "common/game_settings.h"
#include "common/scene_metadata.h"
#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>
#include <string>
#include <vector>

struct NVSDK_NGX_Parameter;
struct NVSDK_NGX_Handle;

namespace RetroRecomp {

	class D3D12RtxRenderer {
	public:
		bool init(HWND hwnd, int width, int height, bool vsync, bool enableRayTracing, int dlssMode);
		void shutdown();
		bool resize(int width, int height);
		bool upload(const u32* pixels, int width, int height, const SceneMetadata* scene, int sceneOffsetX, int sceneOffsetY);
		bool present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, int srcWidth, int srcTop, int srcHeight);
		bool fullscreen(bool enabled);
		bool captureLastFrame(std::vector<u32> &rgba, int &width, int &height);

		bool valid() const;
		bool rayTracingRequested() const {
			return rayTracingRequested_;
		}
		bool rayTracingActive() const {
			return rayTracingActive_;
		}
		bool dlssActive() const {
			return dlssActive_;
		}
		int renderWidth() const {
			return renderWidth_;
		}
		int renderHeight() const {
			return renderHeight_;
		}
		int outputWidth() const {
			return outputWidth_;
		}
		int outputHeight() const {
			return outputHeight_;
		}
		const std::string &statusText() const {
			return statusText_;
		}

	private:
		bool createDeviceAndQueue();
		bool createSwapChain(HWND hwnd, int width, int height);
		bool createBackBufferRtvs();
		bool createCommandObjects();
		bool createRootSignatures();
		bool createPipelines();
		bool createDescriptorHeaps();
		bool createStaticResources();
		bool createAccelerationStructureResources();
		bool createSizeDependentTargets();
		void releaseSizeDependentTargets();
		void updateDescriptors();
		bool createDlssFeature();
		void releaseDlssFeature();
		bool initNgx();
		void shutdownNgx();
		bool createAccelerationStructures();
		void buildMeshForPresent(int srcWidth, int srcTop, int srcHeight);
		bool recordBlit(UINT backBufferIndex);
		bool executeAndPresent(UINT backBufferIndex, bool vsync);
		bool waitForGpu();
		bool executeCommandListAndWait();
		void updateStatus();

		HWND hwnd_ = nullptr;
		int outputWidth_ = 0;
		int outputHeight_ = 0;
		int renderWidth_ = 0;
		int renderHeight_ = 0;
		int dlssMode_ = 0;
		bool vsync_ = true;
		bool rayTracingRequested_ = false;
		bool rayTracingActive_ = false;
		bool dlssAvailable_ = false;
		bool dlssActive_ = false;
		bool ngxInitialized_ = false;
		bool dlssReset_ = true;
		bool inFrame_ = false;
		bool commandListOpen_ = false;
		bool sourceInShaderState_ = false;
		bool targetsInShaderState_ = false;
		bool dlssOutputInShaderState_ = false;
		u64 frameIndex_ = 0;
		u64 fenceValue_ = 0;
		std::string statusText_;

		Microsoft::WRL::ComPtr<IDXGIFactory4> factory_;
		Microsoft::WRL::ComPtr<ID3D12Device5> device_;
		Microsoft::WRL::ComPtr<ID3D12CommandQueue> queue_;
		Microsoft::WRL::ComPtr<IDXGISwapChain3> swapChain_;
		Microsoft::WRL::ComPtr<ID3D12CommandAllocator> allocator_;
		Microsoft::WRL::ComPtr<ID3D12GraphicsCommandList4> commandList_;
		Microsoft::WRL::ComPtr<ID3D12Fence> fence_;
		HANDLE fenceEvent_ = nullptr;

		Microsoft::WRL::ComPtr<ID3D12RootSignature> sceneRootSignature_;
		Microsoft::WRL::ComPtr<ID3D12RootSignature> blitRootSignature_;
		Microsoft::WRL::ComPtr<ID3D12StateObject> rtStateObject_;
		Microsoft::WRL::ComPtr<ID3D12PipelineState> enhancedPipeline_;
		Microsoft::WRL::ComPtr<ID3D12PipelineState> blitPipeline_;

		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> rtvHeap_;
		Microsoft::WRL::ComPtr<ID3D12DescriptorHeap> srvUavHeap_;
		std::array<Microsoft::WRL::ComPtr<ID3D12Resource>, 2> backBuffers_;
		UINT rtvDescriptorSize_ = 0;
		UINT srvUavDescriptorSize_ = 0;

		// Fixed-size source upload buffers and targets that survive resize.
		Microsoft::WRL::ComPtr<ID3D12Resource> sourceColor_;
		Microsoft::WRL::ComPtr<ID3D12Resource> sourceColorUpload_;
		u8* sourceColorUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> sceneUpload_;
		u8* sceneUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> vertexUpload_;
		u8* vertexUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> indexUpload_;
		u8* indexUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> constantUpload_;
		u8* constantUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> blitConstantUpload_;
		u8* blitConstantUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> instanceUpload_;
		u8* instanceUploadMapped_ = nullptr;
		Microsoft::WRL::ComPtr<ID3D12Resource> sbtBuffer_;
		u8* sbtMapped_ = nullptr;

		// Acceleration structure storage (allocated at maximum grid size).
		Microsoft::WRL::ComPtr<ID3D12Resource> blasResult_;
		Microsoft::WRL::ComPtr<ID3D12Resource> blasScratch_;
		Microsoft::WRL::ComPtr<ID3D12Resource> tlasResult_;
		Microsoft::WRL::ComPtr<ID3D12Resource> tlasScratch_;
		u64 blasResultSize_ = 0;
		u64 blasScratchSize_ = 0;
		u64 tlasResultSize_ = 0;
		u64 tlasScratchSize_ = 0;

		// Size-dependent render targets.
		Microsoft::WRL::ComPtr<ID3D12Resource> colorTarget_;
		Microsoft::WRL::ComPtr<ID3D12Resource> depthTarget_;
		Microsoft::WRL::ComPtr<ID3D12Resource> mvTarget_;
		Microsoft::WRL::ComPtr<ID3D12Resource> dlssOutput_;
		Microsoft::WRL::ComPtr<ID3D12Resource> readbackBuffer_;
		int readbackWidth_ = 0;
		int readbackHeight_ = 0;
		int readbackFormat_ = 0;

		// CPU-side copies of the last upload (hosts call upload then present).
		std::vector<u32> uploadedPixels_;
		std::vector<ScenePixel> uploadedScene_;
		bool hasUpload_ = false;
		int uploadWidth_ = 0;
		int uploadHeight_ = 0;

		// Presentation arguments retained for mesh generation and readback.
		int lastSrcWidth_ = 320;
		int lastSrcTop_ = 0;
		int lastSrcHeight_ = 224;
		u32 lastGridW_ = 0;
		u32 lastGridH_ = 0;
		u32 lastVertexCount_ = 0;
		u32 lastIndexCount_ = 0;
		bool lastUsedDlss_ = false;
		bool meshValid_ = false;

		NVSDK_NGX_Parameter* ngxParameters_ = nullptr;
		NVSDK_NGX_Handle* dlssHandle_ = nullptr;
	};

} // namespace RetroRecomp

#pragma once
#include "common/types.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace RetroRecomp {

	class D3D11Renderer {
	public:
		bool init(HWND hwnd, int width, int height, bool vsync);
		void shutdown();
		bool resize(int width, int height);
		bool upload(const u32* pixels, int width, int height);
		void present(bool vsync, bool integerScale, bool wideScreen, bool fillWindow, int windowWidth, int windowHeight, int antiAliasing, bool bloom, bool crt, bool sharpen, int srcWidth = 320, int srcTop = 0, int srcHeight = 224);
		bool fullscreen(bool enabled);
		bool valid() const {
			return device_ && swapChain_ && texture_;
		}

	private:
		bool createShaders();
		bool createSizeDependent();
		bool ensureSourceTexture(int width, int height);
		void releaseSizeDependent();

		HWND hwnd_ = nullptr;
		int width_ = 320, height_ = 224;
		int textureWidth_ = 320, textureHeight_ = 224;
		bool vsync_ = true;
		Microsoft::WRL::ComPtr<ID3D11Device> device_;
		Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
		Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> texture_;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> textureView_;
		Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> fxaaPs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> bicubicPs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> brightPs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> blurHPs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> blurVPs_;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> compositePs_;
		Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
		Microsoft::WRL::ComPtr<ID3D11SamplerState> linearSampler_;
		Microsoft::WRL::ComPtr<ID3D11Buffer> fxaaCb_;
		Microsoft::WRL::ComPtr<ID3D11Buffer> bicubicCb_;
		Microsoft::WRL::ComPtr<ID3D11Buffer> postCb_;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> sceneTexture_;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> sceneRtv_;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sceneView_;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> aaTexture_;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> aaRtv_;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> aaView_;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> bloomTextureA_;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> bloomTextureB_;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> bloomRtvA_;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> bloomRtvB_;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bloomViewA_;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> bloomViewB_;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
		bool fullscreen_ = false;
	};

} // namespace RetroRecomp

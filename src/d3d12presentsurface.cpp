#include "newui/d3d12presentsurface.h"

#include <cstdio>
#include <string>

#include <d3d12.h>
#include <dxgi1_6.h>
#include <wrl/client.h>

#include "newui/dxgipresentsurface.h"

// Blend2D's D3D12 debug interface (not installed, but in its source tree, which newui builds from): only used by
// takeGpuFrameStats(), for NEWUI_PROFILE_REPAINT.
#include <blend2d/d3d12/d3d12profile_p.h>

using Microsoft::WRL::ComPtr;

namespace {

	constexpr UINT kMicrosoftVendorId = 0x1414;  // "Microsoft Basic Render Driver" / WARP
	constexpr UINT kBackBufferCount = 2;

	bool isDeviceLoss(HRESULT hr) {
		return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG;
	}

	std::string hex(unsigned long value) {
		char text[16];
		std::snprintf(text, sizeof(text), "0x%08lX", value);
		return text;
	}

}

namespace newui {

	struct D3D12PresentSurface::Gpu {
		ComPtr<ID3D12Device> device;
		ComPtr<ID3D12CommandQueue> queue;
		ComPtr<ID3D12Fence> fence;  // for waitIdle() only - Blend2D keeps its own
		HANDLE fenceEvent = nullptr;
		UINT64 fenceValue = 0;
		BLD3D12Surface surface;
		ComPtr<IDXGISwapChain3> swapChain;
		HWND hwnd = nullptr;  // the window swapChain was created for
		bool profiling = false;  // Blend2D's debug profile is on (takeGpuFrameStats())

		~Gpu() {
			waitIdle();
			swapChain.Reset();
			surface.destroy();
			if (fenceEvent) {
				::CloseHandle(fenceEvent);
			}
		}

		// Everything submitted to the queue so far (Blend2D's batches, its copies, the presents) has finished.
		// Needed before ResizeBuffers() and before the swap chain goes away. Returns at once on a lost device
		// (its fence completes every value).
		void waitIdle() {
			if (!queue || !fence || !fenceEvent) {
				return;
			}
			const UINT64 value = ++fenceValue;
			if (FAILED(queue->Signal(fence.Get(), value))) {
				return;
			}
			if (fence->GetCompletedValue() < value && SUCCEEDED(fence->SetEventOnCompletion(value, fenceEvent))) {
				::WaitForSingleObject(fenceEvent, INFINITE);
			}
		}
	};

	D3D12PresentSurface::D3D12PresentSurface() = default;

	D3D12PresentSurface::~D3D12PresentSurface() = default;

	PresentBackend D3D12PresentSurface::backend() const {
		return fallback_ ? fallback_->backend() : PresentBackend::D3D12;
	}

	bool D3D12PresentSurface::isValid() const {
		return fallback_ ? fallback_->isValid() : (gpu_ && gpu_->surface.is_valid());
	}

	bool D3D12PresentSurface::rendersOnGpu() const {
		return !fallback_;
	}

	void D3D12PresentSurface::waitForGpu() {
		if (fallback_) {
			fallback_->waitForGpu();
		}
		else if (gpu_) {
			gpu_->waitIdle();
		}
	}

	bool D3D12PresentSurface::takeGpuFrameStats(GpuFrameStats& out) {
		if (fallback_) {
			return fallback_->takeGpuFrameStats(out);
		}
		if (!gpu_ || !gpu_->surface.is_valid()) {
			return false;
		}
		BLD3D12SurfaceCore* const core = &gpu_->surface;
		if (!gpu_->profiling) {
			gpu_->profiling = bl_d3d12_surface_set_profiling(core, true) == BL_SUCCESS;
			return false;
		}
		BLD3D12SurfaceProfile profile{};
		if (bl_d3d12_surface_get_profile(core, &profile, true) != BL_SUCCESS) {
			return false;
		}
		out.draws = profile.draws;
		out.batches = profile.batches;
		out.uploadBytes = profile.upload_bytes;
		out.imageHits = profile.image_hits;
		out.imageMisses = profile.image_misses;
		out.glyphHits = profile.glyph_hits;
		out.glyphMisses = profile.glyph_misses;
		out.groups = profile.merged_groups;
		out.outOfMemorySubmits = profile.out_of_memory_submits;
		out.gpuBatchMs = profile.gpu_batch_ms;
		out.gpuFlattenMs = profile.gpu_flatten_ms;
		out.gpuBinMs = profile.gpu_bin_ms;
		out.gpuRasterMs = profile.gpu_raster_ms;
		out.gpuBinCountMs = profile.gpu_bin_count_ms;
		out.gpuBinScanMs = profile.gpu_bin_scan_ms;
		out.gpuBinFillMs = profile.gpu_bin_fill_ms;
		out.segmentsReserved = profile.segments_reserved;
		out.segmentsUsed = profile.segments_used;
		out.entriesReserved = profile.entries_reserved;
		out.entriesUsed = profile.entries_used;
		out.drawTiles = profile.draw_tiles;
		out.fineTiles = profile.fine_tiles;
		out.segmentThreads = profile.segment_threads;
		return true;
	}

	BLSizeI D3D12PresentSurface::size() {
		if (fallback_) {
			return fallback_->size();
		}
		return isValid() ? BLSizeI(width_, height_) : BLSizeI(0, 0);
	}

	BLImage& D3D12PresentSurface::image() {
		if (fallback_) {
			return fallback_->image();
		}
		// A snapshot, read back from the GPU right now. On failure (a lost device) it's left empty rather than
		// stale, so nobody mistakes old pixels for the current frame.
		if (!isValid() || gpu_->surface.read_all(snapshot_) != BL_SUCCESS) {
			snapshot_.reset();
		}
		return snapshot_;
	}

	BLResult D3D12PresentSurface::beginContext(BLContext& ctx) {
		if (fallback_) {
			return fallback_->beginContext(ctx);
		}
		if (!isValid()) {
			return BL_ERROR_INVALID_STATE;
		}
		return ctx.begin(gpu_->surface);
	}

	bool D3D12PresentSurface::takeContentLost() {
		bool lost = contentLost_;
		contentLost_ = false;
		if (fallback_ && fallback_->takeContentLost()) {
			lost = true;
		}
		return lost;
	}

	void D3D12PresentSurface::release() {
		releaseGpu();
		snapshot_.reset();
		width_ = 0;
		height_ = 0;
		if (fallback_) {
			fallback_->release();
		}
	}

	void D3D12PresentSurface::releaseGpu() {
		gpu_.reset();  // ~Gpu waits for the queue first
	}

	bool D3D12PresentSurface::resize(int width, int height, BLFormat format) {
		format_ = format;
		if (fallback_) {
			fallback_->setWindow(window());
			return fallback_->resize(width, height, format);
		}

		if (width <= 0 || height <= 0) {
			release();
			return false;
		}

		width_ = width;
		height_ = height;
		if (!ensureGpu()) {
			return fallback_ ? fallback_->isValid() : false;
		}

		// Same promise as the other surfaces: a fresh buffer is fully transparent black (a resized target's
		// contents are undefined otherwise).
		{
			BLContext ctx;
			if (ctx.begin(gpu_->surface) == BL_SUCCESS) {
				ctx.clear_all();
				ctx.end();
			}
		}

		// The swap chain follows the size: resized in place when there is one, otherwise created now if there's
		// a window to put it on (a RootView sizes its buffer before its HWND exists - present() retries).
		if (gpu_->swapChain) {
			gpu_->waitIdle();
			if (FAILED(gpu_->swapChain->ResizeBuffers(0, UINT(width), UINT(height), DXGI_FORMAT_UNKNOWN, 0))) {
				gpu_->swapChain.Reset();
				gpu_->hwnd = nullptr;
			}
		}
		ensureSwapChain();

		return fallback_ ? fallback_->isValid() : true;
	}

	// The device, queue and Blend2D surface, at width_ x height_. True when they're ready; false after a
	// fallback (fallback_ is set then).
	bool D3D12PresentSurface::ensureGpu() {
		if (gpu_) {
			const BLResult r = gpu_->surface.resize(uint32_t(width_), uint32_t(height_));
			if (r == BL_SUCCESS) {
				return true;
			}
			if (r == BL_ERROR_NO_DEVICE) {
				return recoverFromDeviceLoss("resize");
			}
			fallBack("the D3D12 surface couldn't be resized (" + hex(r) + ")");
			return false;
		}

		auto gpu = std::make_unique<Gpu>();

		// The first hardware adapter that makes a device. A software adapter (WARP, what a Remote Desktop
		// session gets) would emulate the GPU on the CPU - slower than drawing on the CPU in the first place.
		ComPtr<IDXGIFactory6> factory;
		if (FAILED(::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) {
			fallBack("couldn't create a DXGI factory");
			return false;
		}
		ComPtr<IDXGIAdapter1> adapter;
		for (UINT i = 0; factory->EnumAdapterByGpuPreference(i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter)) != DXGI_ERROR_NOT_FOUND; ++i) {
			DXGI_ADAPTER_DESC1 desc = {};
			if (SUCCEEDED(adapter->GetDesc1(&desc)) && (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0 && desc.VendorId != kMicrosoftVendorId
				&& SUCCEEDED(::D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&gpu->device)))) {
				break;
			}
			adapter.Reset();
		}
		if (!gpu->device) {
			fallBack("no D3D12 hardware device");
			return false;
		}

		D3D12_COMMAND_QUEUE_DESC queueDesc = {};
		queueDesc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
		if (FAILED(gpu->device->CreateCommandQueue(&queueDesc, IID_PPV_ARGS(&gpu->queue)))
			|| FAILED(gpu->device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gpu->fence)))
			|| (gpu->fenceEvent = ::CreateEventW(nullptr, FALSE, FALSE, nullptr)) == nullptr) {
			fallBack("couldn't create a D3D12 queue");
			return false;
		}

		// Blend2D adopts the device and queue (AddRef'd), so the swap chain's queue is the one it submits to.
		BLD3D12SurfaceCreateInfo info{};
		info.device = gpu->device.Get();
		info.command_queue = gpu->queue.Get();
		info.width = uint32_t(width_);
		info.height = uint32_t(height_);
		const BLResult r = gpu->surface.create(info);
		if (r != BL_SUCCESS) {
			fallBack("Blend2D couldn't create a D3D12 surface (" + hex(r) + "; needs Shader Model 6.0 and wave operations)");
			return false;
		}

		gpu_ = std::move(gpu);
		return true;
	}

	// The swap chain for the current window. False while there's no window yet, or after a fallback.
	bool D3D12PresentSurface::ensureSwapChain() {
		if (fallback_ || !gpu_ || window() == nullptr) {
			return false;
		}
		if (gpu_->swapChain && gpu_->hwnd == window()) {
			return true;
		}

		// A swap chain made for another window: only one flip-model chain can own an HWND, and the old one
		// must be done with its buffers before it goes.
		gpu_->waitIdle();
		gpu_->swapChain.Reset();
		gpu_->hwnd = nullptr;

		ComPtr<IDXGIFactory2> factory;
		if (FAILED(::CreateDXGIFactory2(0, IID_PPV_ARGS(&factory)))) {
			fallBack("couldn't create a DXGI factory");
			return false;
		}

		DXGI_SWAP_CHAIN_DESC1 sd = {};
		sd.Width = UINT(width_);
		sd.Height = UINT(height_);
		sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;  // byte for byte Blend2D's PRGB32
		sd.SampleDesc.Count = 1;
		sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		sd.BufferCount = kBackBufferCount;
		sd.Scaling = DXGI_SCALING_NONE;
		sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

		ComPtr<IDXGISwapChain1> swapChain1;
		if (FAILED(factory->CreateSwapChainForHwnd(gpu_->queue.Get(), window(), &sd, nullptr, nullptr, &swapChain1))
			|| FAILED(swapChain1.As(&gpu_->swapChain))) {
			fallBack("couldn't create a swap chain for this window");
			return false;
		}

		// RootView owns its window's behavior - no DXGI Alt+Enter fullscreen toggle.
		factory->MakeWindowAssociation(window(), DXGI_MWA_NO_WINDOW_CHANGES);
		gpu_->hwnd = window();
		return true;
	}

	bool D3D12PresentSurface::recoverFromDeviceLoss(const std::string& what) {
		if (recoveringFromLoss_) {
			fallBack("the D3D12 device was lost again (" + what + ")");
			return false;
		}
		::OutputDebugStringA(("newui: D3D12 device lost (" + what + ") - recreating it\n").c_str());
		recoveringFromLoss_ = true;
		contentLost_ = true;
		releaseGpu();
		if (!ensureGpu()) {
			return false;
		}
		ensureSwapChain();
		return !fallback_;
	}

	void D3D12PresentSurface::fallBack(const std::string& reason) {
		fallbackReason_ = reason;
		::OutputDebugStringA(("newui: D3D12 presentation unavailable (" + reason + ") - using DXGI\n").c_str());

		releaseGpu();
		snapshot_.reset();

		auto fallback = std::make_unique<DxgiPresentSurface>();
		fallback->setWindow(window());
		if (width_ > 0 && height_ > 0) {
			fallback->resize(width_, height_, format_);
		}
		fallback_ = std::move(fallback);

		// Nothing that was drawn on the GPU carries over.
		contentLost_ = true;
	}

	void D3D12PresentSurface::present(const newui::Rect& dirty) {
		if (fallback_) {
			fallback_->setWindow(window());
			fallback_->present(dirty);
			return;
		}
		if (!isValid() || window() == nullptr) {
			return;
		}
		if (!ensureSwapChain()) {
			return;  // fell back (contentLost_ makes RootView repaint into the fallback)
		}

		// The whole target every time: FLIP_DISCARD leaves the back buffer undefined after each present.
		ComPtr<ID3D12Resource> backBuffer;
		HRESULT hr = gpu_->swapChain->GetBuffer(gpu_->swapChain->GetCurrentBackBufferIndex(), IID_PPV_ARGS(&backBuffer));
		BLResult r = BL_ERROR_INVALID_STATE;
		if (SUCCEEDED(hr)) {
			r = gpu_->surface.copy_to_resource(backBuffer.Get(), D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_PRESENT);
			backBuffer.Reset();
			if (r == BL_SUCCESS) {
				hr = gpu_->swapChain->Present(0, 0);
			}
		}

		if (r == BL_SUCCESS && SUCCEEDED(hr)) {
			recoveringFromLoss_ = false;
			return;
		}
		if (r == BL_ERROR_NO_DEVICE || isDeviceLoss(hr)) {
			recoverFromDeviceLoss("present");
			return;
		}
		fallBack("present failed (Blend2D " + hex(r) + ", hr=" + hex(static_cast<unsigned long>(hr)) + ")");
	}

	void D3D12PresentSurface::paint(HDC hdc, const newui::Rect& paintRect) {
		if (fallback_) {
			fallback_->setWindow(window());
			fallback_->paint(hdc, paintRect);
		}
		// Otherwise nothing: DWM keeps showing the last presented frame.
	}

}

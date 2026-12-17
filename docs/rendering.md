# Rendering pipeline

newui renders on the CPU with Blend2D and repaints only the parts that changed. Each top-level window has a `RootView` that owns an `XRGB32` back buffer. A `PresentSurface` gets that buffer onto the screen, using either GDI or a DXGI swap chain.

## From invalidation to pixels

Views report the areas that need repainting, and newui merges them into one dirty rect. The repaint happens once, when the run loop goes idle, so a burst of changes costs a single paint and a single present.

```mermaid
flowchart LR
    A["view.markDirty(rect)"] --> B["RootView unions rect<br/>into dirtyRect_"]
    B --> C{"repaint already<br/>scheduled?"}
    C -- no --> D["RunLoop::postIdle()"]
    C -- yes --> E(("wait"))
    D --> F["repaint()"]
    F --> G["clear dirty region<br/>(BLContext, clipped)"]
    G --> H["onRedrawNeeded<br/>(content drawn beneath the tree)"]
    H --> I["paintTree()<br/>style → paint → children → overlay"]
    I --> J["surface_->present(dirtyRect_)"]
```

`paintTree()` clips its `BLContext` to the dirty region, so views outside it cost almost nothing. The layers are painted from bottom to top:

```mermaid
flowchart BT
    L1["cleared dirty region"] --> L2["onRedrawNeeded listeners<br/>(custom / external content)"]
    L2 --> L3["RootView style + paint"]
    L3 --> L4["child views, in z-order"]
    L4 --> L5["overlay (always on top)"]
```

## The DXGI swap chain

`DxgiPresentSurface` keeps Blend2D's CPU rendering but sends the result through Direct3D 11 and a flip-model swap chain, the same presentation path games and GPU apps use. Each present uploads only the dirty rect to a GPU texture whose layout matches Blend2D's `XRGB32`/`PRGB32` byte for byte, so no conversion is needed.

```mermaid
flowchart LR
    subgraph CPU["CPU / system memory"]
        IMG["BLImage<br/>XRGB32 back buffer"]
    end
    subgraph GPU["GPU (D3D11)"]
        TEX["ID3D11Texture2D<br/>B8G8R8A8_UNORM"]
        SC["IDXGISwapChain1<br/>FLIP_DISCARD · 2 buffers"]
    end
    IMG -- "UpdateSubresource<br/>(dirty box only)" --> TEX
    TEX -- "CopyResource" --> SC
    SC -- "Present1" --> DWM["DWM compositor"]
```

How it's set up:

- **Device**: `D3D11CreateDevice` on the hardware adapter (feature level 11_0, falling back to 10_x), with BGRA support turned on
- **Swap chain**: `CreateSwapChainForHwnd` with `B8G8R8A8_UNORM`, two buffers, `DXGI_SWAP_EFFECT_FLIP_DISCARD`, `DXGI_SCALING_NONE`, and DXGI's own window-message handling (Alt+Enter and so on) turned off
- **Uploads**: only the dirty rect is uploaded, snapped outward to whole pixels. A full upload happens after a resize or a device rebuild.
- **Full copy to the back buffer**: flip-discard leaves back-buffer contents undefined, so the whole texture is copied into the buffer before every `Present1`
- **Resizing**: `ResizeBuffers` resizes in place. If that fails, the device and swap chain are rebuilt from scratch.
- **WM_PAINT**: does nothing on the DXGI path. DWM keeps showing the last frame presented, and drawing with GDI into a flip-model window would flicker.

## Choosing a backend, and falling back

GDI is the default. To opt in to DXGI, set an environment variable or make one API call:

```cpp
newui::setDefaultPresentBackend(newui::PresentBackend::Dxgi);
```

```sh
set NEWUI_PRESENT=dxgi
```

If DXGI can't do the job, the surface falls back to GDI without the app noticing. It copies the current pixels across, so no frame is lost.

```mermaid
flowchart TD
    S["createPresentSurface(backend)"] --> Q{"backend"}
    Q -- Gdi --> GDI["GdiPresentSurface"]
    Q -- Dxgi --> DX["DxgiPresentSurface"]
    DX --> C1{"hardware D3D11 device<br/>and not WARP?"}
    C1 -- no --> FB["fallBackToGdi(reason)"]
    C1 -- yes --> C2{"swap chain + texture<br/>created?"}
    C2 -- no --> FB
    C2 -- yes --> P["present()"]
    P --> C3{"device removed / reset?"}
    C3 -- no --> OK(("frame on screen"))
    C3 -- "first time" --> RB["rebuild device + swap chain,<br/>full upload, present again"]
    RB --> P
    C3 -- "again, before a good frame" --> FB
    FB --> GDI
```

`backend()` returns the backend that is actually in use, and the fallback reason is logged with `OutputDebugStringA`.

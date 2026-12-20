// SurfaceView in the headless Linux build (NEWUI_WAYLAND off): no windows, so never a surface.
#include "newui/linux/surfaceview.h"

#include <algorithm>
#include <cmath>

namespace newui {

    struct SurfaceView::Native {};

    SurfaceView::SurfaceView() : native_(new Native) {}
    SurfaceView::~SurfaceView() = default;

    void SurfaceView::destroy() {
        SubView::destroy();
    }

    void* SurfaceView::nativeDisplay() const { return nullptr; }
    void* SurfaceView::nativeSurface() const { return nullptr; }

    Size SurfaceView::pixelSize() const {
        return Size(std::max(1.0f, std::round(bounds().width())), std::max(1.0f, std::round(bounds().height())));
    }

}

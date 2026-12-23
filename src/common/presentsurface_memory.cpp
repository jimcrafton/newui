// A PresentSurface that is a plain Blend2D buffer and presents nowhere: iOS and headless Linux, until they have native
// views (macOS: src/macos/presentsurface_macos.mm).
#include "newui/presentsurface.h"

namespace newui {

    namespace {

        class MemoryPresentSurface : public PresentSurface {
        public:
            PresentBackend backend() const override { return PresentBackend::Memory; }

            bool resize(int width, int height, BLFormat format) override {
                if (width <= 0 || height <= 0) {
                    return false;
                }
                // A freshly created BLImage is zero-filled, same as the Windows surfaces' resize().
                return image_.create(width, height, format) == BL_SUCCESS;
            }

            void release() override { image_.reset(); }
            bool isValid() const override { return !image_.is_empty(); }
            BLImage& image() override { return image_; }

            void present(const newui::Rect&) override {}
            void paint(NativeDeviceContextHandle, const newui::Rect&) override {}

        private:
            BLImage image_;
        };

    }

    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend) {
        return std::make_unique<MemoryPresentSurface>();
    }

}

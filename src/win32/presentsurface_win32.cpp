#include "newui/presentsurface.h"

#include "newui/dxgipresentsurface.h"
#include "newui/gdipresentsurface.h"

namespace newui {

	std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend backend) {
		if (backend == PresentBackend::Dxgi) {
			return std::make_unique<DxgiPresentSurface>();
		}
		return std::make_unique<GdiPresentSurface>();
	}

}

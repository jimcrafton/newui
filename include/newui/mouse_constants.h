
#pragma once
#include <cstdint>


namespace newui {
	enum MouseButtonMasks {
		mbmUndefined = 0,
		mbmLeftButton = 1,
		mbmMiddleButton = 2,
		mbmRightButton = 4,
		// The side buttons many mice have (Windows' XBUTTON1 and XBUTTON2). They come to View::onNavigateButton, not
		// onMouseDown, so a control that takes any press as a click isn't clicked by them.
		mbmBackButton = 8,
		mbmForwardButton = 16,
		mbmPrimaryButton = mbmLeftButton,
		mbmSecondaryButton = mbmRightButton,
		mbmTertiaryButton = mbmMiddleButton
	};
}
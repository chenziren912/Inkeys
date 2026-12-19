#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d2d1_1.h>
#include <dwrite_1.h>

#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	struct WbPatternRenderParams
	{
		D2D1_RECT_F viewRect{ 0.0f, 0.0f, 1280.0f, 720.0f };
		double panX = 0.0;
		double panY = 0.0;
		float zoom = 1.0f;
		float dpiScale = 1.0f;
		WbColor bgColor = WbColor::White();
		WbColor patternColor = WbColor::FromRgba(0, 0, 0, 0); // alpha==0 => auto-contrast
		WbExtendedPattern pattern = WbExtendedPattern::Blank;
	};

	struct WbPatternPalette
	{
		D2D1_COLOR_F primary{};
		D2D1_COLOR_F secondary{};
		D2D1_COLOR_F accent{};
		D2D1_COLOR_F bandTint{};
		D2D1_COLOR_F axis{};
		D2D1_COLOR_F label{};
		bool isLightBg = true;
	};

	[[nodiscard]] WbPatternPalette ResolvePatternPalette(WbColor bgColor, WbColor patternColor) noexcept;

	// Returns Chinese/English readable name for UI menus (UTF-16 wide string).
	[[nodiscard]] const wchar_t* PatternDisplayName(WbExtendedPattern pattern) noexcept;

	// Renders any of the 11 background templates onto rt, aligned to world viewport (panX, panY, zoom).
	// dwriteFactory is optional; if null, CoordinateAxes still renders axes/ticks without numeric labels.
	void DrawBackgroundPattern(
		ID2D1RenderTarget* rt,
		IDWriteFactory* dwriteFactory,
		const WbPatternRenderParams& params);

	// Convenience helper for small UI swatch previews (no pan, optional label omission).
	void DrawPatternPreviewSwatch(
		ID2D1RenderTarget* rt,
		D2D1_RECT_F bounds,
		WbColor bgColor,
		WbExtendedPattern pattern,
		float dpiScale = 1.0f);
}

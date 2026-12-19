#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d2d1_1.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	// Plain runtime snapshot of Inkeys' UI3 ThemeMaterial (zero UI3 module dependency).
	struct WbUi3ThemeSnapshot
	{
		float lightWeight = 0.0f;     // 0.0 = Dark (#191C1C / #58FFEC), 1.0 = Light (#FBFBFB / #006A63)
		float bgOpacity = 0.86f;      // Surface background alpha
		float contentOpacity = 1.0f;  // Text/icon foreground alpha
		float dpiScale = 1.0f;        // Physical pixels per DIP
		float uiScale = 1.0f;         // User UI scale factor
		bool edgeLighting = true;     // Specular/subtle frame highlight matching UI3 Material
	};

	// Plain runtime snapshot of WhiteboardPro settings stored in Other.Config.
	struct WbProConfigSnapshot
	{
		bool smartPenEnabled = false;
		bool snapEnabled = true;
		bool snapToGrid = false;
		int defaultExportFormat = 0;  // 0=PDF, 1=PNG, 2=JPG, 3=BMP
		int defaultExportScale = 2;   // 1..3
		bool autoSaveProject = false;
		std::string rollCallRoster;   // UTF-8 newline/comma separated roster
	};

	struct WbUi3Palette
	{
		D2D1_COLOR_F surface{};
		D2D1_COLOR_F surfaceElevated{};
		D2D1_COLOR_F frame{};
		D2D1_COLOR_F text{};
		D2D1_COLOR_F textMuted{};
		D2D1_COLOR_F textOnAccent{};
		D2D1_COLOR_F icon{};
		D2D1_COLOR_F accent{};
		D2D1_COLOR_F selectedFill{};
		D2D1_COLOR_F selectedFrame{};
		D2D1_COLOR_F hoverFill{};
		D2D1_COLOR_F pressFill{};
		D2D1_COLOR_F divider{};
		D2D1_COLOR_F shadow{};
		D2D1_COLOR_F danger{};
		D2D1_COLOR_F dangerFill{};
		D2D1_COLOR_F chipBg{};
		D2D1_COLOR_F canvasMaskDim{};
		D2D1_COLOR_F toolGlassFill{};
		D2D1_COLOR_F toolGlassStroke{};
		D2D1_COLOR_F toolTickMajor{};
		D2D1_COLOR_F toolTickMinor{};

		float barRadius = 8.0f;       // DIP
		float buttonRadius = 6.0f;    // DIP
		float buttonGap = 5.0f;       // DIP
		float frameWidth = 1.0f;      // DIP
		float shadowOffsetY = 2.0f;   // DIP
		float lightWeight = 0.0f;
		float scale = 1.0f;           // dpiScale * uiScale
		bool isLight = false;
		bool edgeLighting = true;
	};

	[[nodiscard]] inline D2D1_COLOR_F WbColorToD2D(WbColor c, float alphaMul = 1.0f) noexcept
	{
		return D2D1::ColorF(
			static_cast<float>(c.r) / 255.0f,
			static_cast<float>(c.g) / 255.0f,
			static_cast<float>(c.b) / 255.0f,
			std::clamp((static_cast<float>(c.a) / 255.0f) * alphaMul, 0.0f, 1.0f));
	}

	[[nodiscard]] inline D2D1_COLOR_F WbRgbHex(std::uint32_t rgb, float alpha = 1.0f) noexcept
	{
		return D2D1::ColorF(
			static_cast<float>((rgb >> 16) & 0xFFu) / 255.0f,
			static_cast<float>((rgb >> 8) & 0xFFu) / 255.0f,
			static_cast<float>(rgb & 0xFFu) / 255.0f,
			std::clamp(alpha, 0.0f, 1.0f));
	}

	[[nodiscard]] inline D2D1_COLOR_F WbLerpColor(const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) noexcept
	{
		const float k = std::clamp(t, 0.0f, 1.0f);
		return D2D1::ColorF(
			a.r + (b.r - a.r) * k,
			a.g + (b.g - a.g) * k,
			a.b + (b.b - a.b) * k,
			a.a + (b.a - a.a) * k);
	}

	[[nodiscard]] inline const wchar_t* WbUi3FontFamily() noexcept
	{
		return L"Microsoft YaHei UI";
	}

	[[nodiscard]] inline WbUi3Palette ResolveUi3Palette(const WbUi3ThemeSnapshot& snap) noexcept
	{
		const float lw = std::clamp(snap.lightWeight, 0.0f, 1.0f);
		const float bgA = std::clamp(snap.bgOpacity > 0.01f ? snap.bgOpacity : (0.80f + 0.12f * lw), 0.15f, 0.99f);
		const float fgA = std::clamp(snap.contentOpacity > 0.01f ? snap.contentOpacity : 1.0f, 0.25f, 1.0f);
		const float dpi = (std::max)(snap.dpiScale, 0.5f);
		const float uis = std::clamp(snap.uiScale > 0.01f ? snap.uiScale : 1.0f, 0.5f, 2.5f);

		WbUi3Palette p;
		p.lightWeight = lw;
		p.isLight = lw >= 0.5f;
		p.edgeLighting = snap.edgeLighting;
		p.scale = dpi * uis;

		p.surface = WbLerpColor(WbRgbHex(0x191C1C, bgA), WbRgbHex(0xFBFBFB, bgA), lw);
		p.surfaceElevated = WbLerpColor(
			WbRgbHex(0x222626, std::clamp(bgA + 0.08f, 0.0f, 0.98f)),
			WbRgbHex(0xFFFFFF, std::clamp(bgA + 0.04f, 0.0f, 0.98f)),
			lw);
		p.frame = WbLerpColor(WbRgbHex(0xFFFFFF, 0.18f), WbRgbHex(0x8B8B8B, 0.18f), lw);
		p.text = WbLerpColor(WbRgbHex(0xFFFFFF, fgA), WbRgbHex(0x1A1A1A, fgA), lw);
		p.textMuted = WbLerpColor(WbRgbHex(0xFFFFFF, 0.65f * fgA), WbRgbHex(0x5A5A5A, fgA), lw);
		p.textOnAccent = WbLerpColor(WbRgbHex(0x0D1F1D, 1.0f), WbRgbHex(0xFFFFFF, 1.0f), lw);
		p.icon = WbLerpColor(WbRgbHex(0xFFFFFF, fgA), WbRgbHex(0x2B2B2B, fgA), lw);
		p.accent = WbLerpColor(WbRgbHex(0x58FFEC, 1.0f), WbRgbHex(0x006A63, 1.0f), lw);
		p.selectedFill = WbLerpColor(WbRgbHex(0x58FFEC, 0.20f), WbRgbHex(0x006A63, 0.10f), lw);
		p.selectedFrame = WbLerpColor(WbRgbHex(0x58FFEC, 0.56f), WbRgbHex(0x006A63, 0.42f), lw);
		p.hoverFill = WbLerpColor(WbRgbHex(0xFFFFFF, 0.10f), WbRgbHex(0xE1E1E1, 0.18f), lw);
		p.pressFill = WbLerpColor(WbRgbHex(0xFFFFFF, 0.16f), WbRgbHex(0xD2D2D2, 0.30f), lw);
		p.divider = WbLerpColor(WbRgbHex(0xFFFFFF, 0.18f), WbRgbHex(0xA7A7A7, 0.30f), lw);
		p.shadow = WbLerpColor(WbRgbHex(0x000000, 0.24f), WbRgbHex(0x000000, 0.08f), lw);
		p.danger = WbLerpColor(WbRgbHex(0xFF6B6B, fgA), WbRgbHex(0xC62828, fgA), lw);
		p.dangerFill = WbLerpColor(WbRgbHex(0xFF5A5A, 0.18f), WbRgbHex(0xC62828, 0.10f), lw);
		p.chipBg = WbLerpColor(WbRgbHex(0xFFFFFF, 0.08f), WbRgbHex(0x000000, 0.05f), lw);
		p.canvasMaskDim = WbRgbHex(0x0D1010, 0.72f);

		// Subject tools: subtle frosted acrylic matching UI3 surface neutrality.
		p.toolGlassFill = WbLerpColor(WbRgbHex(0x1F2424, 0.78f), WbRgbHex(0xF8FAFA, 0.80f), lw);
		p.toolGlassStroke = WbLerpColor(WbRgbHex(0xFFFFFF, 0.36f), WbRgbHex(0x3A4544, 0.48f), lw);
		p.toolTickMajor = WbLerpColor(WbRgbHex(0xFFFFFF, 0.88f), WbRgbHex(0x1A1A1A, 0.88f), lw);
		p.toolTickMinor = WbLerpColor(WbRgbHex(0xFFFFFF, 0.48f), WbRgbHex(0x454D4D, 0.56f), lw);

		p.barRadius = 8.0f * p.scale;
		p.buttonRadius = 6.0f * p.scale;
		p.buttonGap = 5.0f * p.scale;
		p.frameWidth = (std::max)(1.0f, snap.dpiScale);
		p.shadowOffsetY = 2.0f * p.scale;
		return p;
	}
}

#include "WhiteboardPro.Patterns.h"

#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cwchar>
#include <string>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		using Microsoft::WRL::ComPtr;

		constexpr float kMaxGridLinesPerAxis = 220.0f;

		[[nodiscard]] D2D1_COLOR_F ToD2D(WbColor c, float alphaMul = 1.0f) noexcept
		{
			return D2D1::ColorF(
				static_cast<float>(c.r) / 255.0f,
				static_cast<float>(c.g) / 255.0f,
				static_cast<float>(c.b) / 255.0f,
				std::clamp((static_cast<float>(c.a) / 255.0f) * alphaMul, 0.0f, 1.0f));
		}

		[[nodiscard]] bool IsLightInkeys(WbColor bg) noexcept
		{
			// Matches Inkeys UI::WhiteboardVisual::DrawThemePattern luminance rule.
			const unsigned luminance =
				static_cast<unsigned>(bg.r) * 299u +
				static_cast<unsigned>(bg.g) * 587u +
				static_cast<unsigned>(bg.b) * 114u;
			return luminance > 128000u;
		}

		[[nodiscard]] float AdaptiveWorldStep(float baseStep, float zoom, float minScreenPx, float maxScreenPx) noexcept
		{
			float step = (std::max)(baseStep, 1.0f);
			const float z = (std::max)(zoom, 0.05f);
			for (int i = 0; i < 8 && step * z < minScreenPx; ++i)
			{
				step *= 2.0f;
			}
			for (int i = 0; i < 8 && step * z > maxScreenPx; ++i)
			{
				step *= 0.5f;
			}
			return step;
		}

		[[nodiscard]] double FloorMod(double value, double step) noexcept
		{
			if (step <= 0.0) return 0.0;
			return std::floor(value / step) * step;
		}

		[[nodiscard]] float WorldToScreenX(double wx, const WbPatternRenderParams& p) noexcept
		{
			const float cx = (p.viewRect.left + p.viewRect.right) * 0.5f;
			return static_cast<float>(cx + (wx - p.panX) * p.zoom);
		}

		[[nodiscard]] float WorldToScreenY(double wy, const WbPatternRenderParams& p) noexcept
		{
			const float cy = (p.viewRect.top + p.viewRect.bottom) * 0.5f;
			return static_cast<float>(cy + (wy - p.panY) * p.zoom);
		}

		[[nodiscard]] double ScreenToWorldX(float sx, const WbPatternRenderParams& p) noexcept
		{
			const float cx = (p.viewRect.left + p.viewRect.right) * 0.5f;
			return p.panX + static_cast<double>(sx - cx) / (std::max)(static_cast<double>(p.zoom), 0.05);
		}

		[[nodiscard]] double ScreenToWorldY(float sy, const WbPatternRenderParams& p) noexcept
		{
			const float cy = (p.viewRect.top + p.viewRect.bottom) * 0.5f;
			return p.panY + static_cast<double>(sy - cy) / (std::max)(static_cast<double>(p.zoom), 0.05);
		}

		[[nodiscard]] ComPtr<ID2D1StrokeStyle> CreateDashedStyle(
			ID2D1RenderTarget* rt, float dashLen, float gapLen)
		{
			if (!rt) return nullptr;
			ComPtr<ID2D1Factory> factory;
			rt->GetFactory(&factory);
			if (!factory) return nullptr;

			const FLOAT dashes[2] = { dashLen, gapLen };
			D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
				D2D1_CAP_STYLE_FLAT,
				D2D1_CAP_STYLE_FLAT,
				D2D1_CAP_STYLE_FLAT,
				D2D1_LINE_JOIN_MITER,
				10.0f,
				D2D1_DASH_STYLE_CUSTOM,
				0.0f);
			ComPtr<ID2D1StrokeStyle> style;
			if (FAILED(factory->CreateStrokeStyle(&props, dashes, 2, &style)))
			{
				return nullptr;
			}
			return style;
		}

		[[nodiscard]] std::wstring FormatTickValue(double v)
		{
			if (std::fabs(v) < 1e-6) return L"0";
			wchar_t buf[32]{};
			if (std::fabs(v - std::round(v)) < 1e-4)
			{
				std::swprintf(buf, 32, L"%lld", static_cast<long long>(std::llround(v)));
			}
			else
			{
				std::swprintf(buf, 32, L"%.1f", v);
			}
			return buf;
		}

		void DrawDots(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float step = AdaptiveWorldStep(28.0f, p.zoom, 12.0f, 160.0f);
			const double wMinX = FloorMod(ScreenToWorldX(p.viewRect.left, p), step);
			const double wMaxX = ScreenToWorldX(p.viewRect.right, p) + step;
			const double wMinY = FloorMod(ScreenToWorldY(p.viewRect.top, p), step);
			const double wMaxY = ScreenToWorldY(p.viewRect.bottom, p) + step;

			const float radius = std::clamp(1.25f * p.dpiScale * std::sqrt((std::min)(p.zoom, 2.0f)), 0.85f, 3.0f);
			brush->SetColor(pal.primary);

			float colCount = 0.0f;
			for (double wx = wMinX; wx <= wMaxX && colCount < kMaxGridLinesPerAxis; wx += step, colCount += 1.0f)
			{
				const float sx = WorldToScreenX(wx, p);
				float rowCount = 0.0f;
				for (double wy = wMinY; wy <= wMaxY && rowCount < kMaxGridLinesPerAxis; wy += step, rowCount += 1.0f)
				{
					const float sy = WorldToScreenY(wy, p);
					rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sx, sy), radius, radius), brush);
				}
			}
		}

		void DrawGrid(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float majorStep = AdaptiveWorldStep(40.0f, p.zoom, 22.0f, 220.0f);
			const float minorStep = majorStep * 0.25f;
			const bool drawMinor = minorStep * p.zoom >= 7.5f;
			const float lw = std::clamp(0.9f * p.dpiScale, 0.75f, 2.0f);

			const double wLeft = ScreenToWorldX(p.viewRect.left, p);
			const double wRight = ScreenToWorldX(p.viewRect.right, p);
			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);

			if (drawMinor)
			{
				brush->SetColor(pal.secondary);
				float count = 0.0f;
				for (double wx = FloorMod(wLeft, minorStep); wx <= wRight + minorStep && count < kMaxGridLinesPerAxis; wx += minorStep, count += 1.0f)
				{
					const float sx = WorldToScreenX(wx, p);
					rt->DrawLine(D2D1::Point2F(sx, p.viewRect.top), D2D1::Point2F(sx, p.viewRect.bottom), brush, lw * 0.75f);
				}
				count = 0.0f;
				for (double wy = FloorMod(wTop, minorStep); wy <= wBottom + minorStep && count < kMaxGridLinesPerAxis; wy += minorStep, count += 1.0f)
				{
					const float sy = WorldToScreenY(wy, p);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, sy), D2D1::Point2F(p.viewRect.right, sy), brush, lw * 0.75f);
				}
			}

			brush->SetColor(pal.primary);
			float count = 0.0f;
			for (double wx = FloorMod(wLeft, majorStep); wx <= wRight + majorStep && count < kMaxGridLinesPerAxis; wx += majorStep, count += 1.0f)
			{
				const float sx = WorldToScreenX(wx, p);
				rt->DrawLine(D2D1::Point2F(sx, p.viewRect.top), D2D1::Point2F(sx, p.viewRect.bottom), brush, lw);
			}
			count = 0.0f;
			for (double wy = FloorMod(wTop, majorStep); wy <= wBottom + majorStep && count < kMaxGridLinesPerAxis; wy += majorStep, count += 1.0f)
			{
				const float sy = WorldToScreenY(wy, p);
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, sy), D2D1::Point2F(p.viewRect.right, sy), brush, lw);
			}
		}

		void DrawRuledLines(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float step = AdaptiveWorldStep(44.0f, p.zoom, 18.0f, 180.0f);
			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);
			const float lw = std::clamp(1.0f * p.dpiScale, 0.75f, 2.0f);

			brush->SetColor(pal.primary);
			float count = 0.0f;
			for (double wy = FloorMod(wTop, step); wy <= wBottom + step && count < kMaxGridLinesPerAxis; wy += step, count += 1.0f)
			{
				const float sy = WorldToScreenY(wy, p);
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, sy), D2D1::Point2F(p.viewRect.right, sy), brush, lw);
			}

			// Classic subtle left margin line anchored at world x = -520 (or visible origin edge).
			const float marginX = WorldToScreenX(-520.0, p);
			if (marginX >= p.viewRect.left && marginX <= p.viewRect.right)
			{
				brush->SetColor(pal.accent);
				rt->DrawLine(D2D1::Point2F(marginX, p.viewRect.top), D2D1::Point2F(marginX, p.viewRect.bottom), brush, lw * 1.15f);
			}
		}

		void DrawChineseCalligraphyGrid(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal, bool withDiagonals)
		{
			const float cellSize = AdaptiveWorldStep(108.0f, p.zoom, 42.0f, 320.0f);
			const float gapY = cellSize * 0.18f;
			const float rowPitch = cellSize + gapY;
			const float lw = std::clamp(1.1f * p.dpiScale, 0.8f, 2.2f);
			ComPtr<ID2D1StrokeStyle> dashStyle = CreateDashedStyle(rt, 4.0f, 3.5f);

			const double wLeft = ScreenToWorldX(p.viewRect.left, p);
			const double wRight = ScreenToWorldX(p.viewRect.right, p);
			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);

			float rowCount = 0.0f;
			for (double wy = FloorMod(wTop, rowPitch); wy <= wBottom + rowPitch && rowCount < 48.0f; wy += rowPitch, rowCount += 1.0f)
			{
				const float syTop = WorldToScreenY(wy, p);
				const float syBot = WorldToScreenY(wy + cellSize, p);
				const float syMid = (syTop + syBot) * 0.5f;
				float colCount = 0.0f;
				for (double wx = FloorMod(wLeft, cellSize); wx <= wRight + cellSize && colCount < 64.0f; wx += cellSize, colCount += 1.0f)
				{
					const float sxL = WorldToScreenX(wx, p);
					const float sxR = WorldToScreenX(wx + cellSize, p);
					const float sxMid = (sxL + sxR) * 0.5f;

					brush->SetColor(pal.secondary);
					rt->DrawLine(D2D1::Point2F(sxL, syMid), D2D1::Point2F(sxR, syMid), brush, lw * 0.78f, dashStyle.Get());
					rt->DrawLine(D2D1::Point2F(sxMid, syTop), D2D1::Point2F(sxMid, syBot), brush, lw * 0.78f, dashStyle.Get());
					if (withDiagonals)
					{
						rt->DrawLine(D2D1::Point2F(sxL, syTop), D2D1::Point2F(sxR, syBot), brush, lw * 0.72f, dashStyle.Get());
						rt->DrawLine(D2D1::Point2F(sxR, syTop), D2D1::Point2F(sxL, syBot), brush, lw * 0.72f, dashStyle.Get());
					}

					brush->SetColor(pal.primary);
					rt->DrawRectangle(D2D1::RectF(sxL, syTop, sxR, syBot), brush, lw);
				}
			}
		}

		void DrawFourLineGrid(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal, bool isEnglish)
		{
			const float bandH = AdaptiveWorldStep(24.0f, p.zoom, 9.0f, 96.0f);
			const float groupH = bandH * 3.0f;
			const float groupGap = bandH * (isEnglish ? 2.1f : 1.75f);
			const float pitch = groupH + groupGap;
			const float lw = std::clamp(1.05f * p.dpiScale, 0.8f, 2.2f);
			ComPtr<ID2D1StrokeStyle> dashStyle = CreateDashedStyle(rt, 5.0f, 4.0f);

			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);
			float count = 0.0f;
			for (double wy = FloorMod(wTop, pitch); wy <= wBottom + pitch && count < 64.0f; wy += pitch, count += 1.0f)
			{
				const float y0 = WorldToScreenY(wy, p);
				const float y1 = WorldToScreenY(wy + bandH, p);
				const float y2 = WorldToScreenY(wy + bandH * 2.0, p);
				const float y3 = WorldToScreenY(wy + bandH * 3.0, p);

				// Subtle middle writing band tint.
				brush->SetColor(pal.bandTint);
				rt->FillRectangle(D2D1::RectF(p.viewRect.left, y1, p.viewRect.right, y2), brush);

				// Top and bottom solid lines.
				brush->SetColor(pal.primary);
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, y0), D2D1::Point2F(p.viewRect.right, y0), brush, lw);
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, y3), D2D1::Point2F(p.viewRect.right, y3), brush, lw);

				if (isEnglish)
				{
					// English four-line: 2nd dashed, 3rd solid baseline accent (reddish on light paper).
					brush->SetColor(pal.secondary);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, y1), D2D1::Point2F(p.viewRect.right, y1), brush, lw * 0.85f, dashStyle.Get());
					brush->SetColor(pal.accent);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, y2), D2D1::Point2F(p.viewRect.right, y2), brush, lw * 1.15f);
				}
				else
				{
					// Pinyin four-line: inner two lines dashed.
					brush->SetColor(pal.secondary);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, y1), D2D1::Point2F(p.viewRect.right, y1), brush, lw * 0.88f, dashStyle.Get());
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, y2), D2D1::Point2F(p.viewRect.right, y2), brush, lw * 0.88f, dashStyle.Get());
				}
			}
		}

		void DrawMusicStaff(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float lineGap = AdaptiveWorldStep(16.0f, p.zoom, 6.0f, 64.0f);
			const float staffH = lineGap * 4.0f;
			const float pitch = staffH + lineGap * 4.5f;
			const float lw = std::clamp(1.0f * p.dpiScale, 0.75f, 2.0f);

			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);
			const double barSpacing = lineGap * 20.0;
			const double wLeft = ScreenToWorldX(p.viewRect.left, p);
			const double wRight = ScreenToWorldX(p.viewRect.right, p);

			float count = 0.0f;
			for (double wy = FloorMod(wTop, pitch); wy <= wBottom + pitch && count < 48.0f; wy += pitch, count += 1.0f)
			{
				const float yTop = WorldToScreenY(wy, p);
				const float yBot = WorldToScreenY(wy + staffH, p);
				brush->SetColor(pal.primary);
				for (int i = 0; i < 5; ++i)
				{
					const float yi = WorldToScreenY(wy + static_cast<double>(i) * lineGap, p);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, yi), D2D1::Point2F(p.viewRect.right, yi), brush, lw);
				}

				// Light vertical measure barlines aligned to world coordinates.
				brush->SetColor(pal.secondary);
				float barCount = 0.0f;
				for (double wx = FloorMod(wLeft, barSpacing); wx <= wRight + barSpacing && barCount < 24.0f; wx += barSpacing, barCount += 1.0f)
				{
					const float sx = WorldToScreenX(wx, p);
					rt->DrawLine(D2D1::Point2F(sx, yTop), D2D1::Point2F(sx, yBot), brush, lw * 0.9f);
				}
			}
		}

		void DrawIsometricDots(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float stepX = AdaptiveWorldStep(36.0f, p.zoom, 16.0f, 180.0f);
			const float stepY = stepX * 0.8660254f; // sqrt(3) / 2
			const double wLeft = ScreenToWorldX(p.viewRect.left, p) - stepX;
			const double wRight = ScreenToWorldX(p.viewRect.right, p) + stepX;
			const double wTop = ScreenToWorldY(p.viewRect.top, p) - stepY;
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p) + stepY;

			const float radius = std::clamp(1.3f * p.dpiScale * std::sqrt((std::min)(p.zoom, 2.0f)), 0.9f, 3.2f);
			brush->SetColor(pal.primary);

			long long rowIdx = static_cast<long long>(std::floor(wTop / stepY));
			const long long rowEnd = static_cast<long long>(std::ceil(wBottom / stepY));
			float drawnRows = 0.0f;
			for (; rowIdx <= rowEnd && drawnRows < kMaxGridLinesPerAxis; ++rowIdx, drawnRows += 1.0f)
			{
				const double wy = static_cast<double>(rowIdx) * stepY;
				const float sy = WorldToScreenY(wy, p);
				const double offsetX = ((rowIdx & 1LL) != 0) ? static_cast<double>(stepX) * 0.5 : 0.0;
				const double startX = FloorMod(wLeft - offsetX, stepX) + offsetX;
				float drawnCols = 0.0f;
				for (double wx = startX; wx <= wRight && drawnCols < kMaxGridLinesPerAxis; wx += stepX, drawnCols += 1.0f)
				{
					const float sx = WorldToScreenX(wx, p);
					rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(sx, sy), radius, radius), brush);
				}
			}
		}

		void DrawArrowHead(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			D2D1_POINT_2F tip, D2D1_POINT_2F dir, float size, float strokeWidth)
		{
			const D2D1_POINT_2F perp{ -dir.y, dir.x };
			const D2D1_POINT_2F p1{ tip.x - dir.x * size + perp.x * size * 0.55f, tip.y - dir.y * size + perp.y * size * 0.55f };
			const D2D1_POINT_2F p2{ tip.x - dir.x * size - perp.x * size * 0.55f, tip.y - dir.y * size - perp.y * size * 0.55f };
			rt->DrawLine(p1, tip, brush, strokeWidth);
			rt->DrawLine(p2, tip, brush, strokeWidth);
		}

		void DrawCoordinateAxes(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			IDWriteFactory* dwriteFactory, const WbPatternRenderParams& p, const WbPatternPalette& pal)
		{
			const float unitWorld = AdaptiveWorldStep(60.0f, p.zoom, 34.0f, 160.0f);
			const double labelScale = static_cast<double>(unitWorld) / 60.0;
			const float minorWorld = unitWorld * 0.25f;
			const bool drawMinor = minorWorld * p.zoom >= 8.0f;
			const float lw = std::clamp(1.0f * p.dpiScale, 0.75f, 2.0f);

			const double wLeft = ScreenToWorldX(p.viewRect.left, p);
			const double wRight = ScreenToWorldX(p.viewRect.right, p);
			const double wTop = ScreenToWorldY(p.viewRect.top, p);
			const double wBottom = ScreenToWorldY(p.viewRect.bottom, p);

			if (drawMinor)
			{
				brush->SetColor(pal.secondary);
				float c = 0.0f;
				for (double wx = FloorMod(wLeft, minorWorld); wx <= wRight + minorWorld && c < kMaxGridLinesPerAxis; wx += minorWorld, c += 1.0f)
				{
					const float sx = WorldToScreenX(wx, p);
					rt->DrawLine(D2D1::Point2F(sx, p.viewRect.top), D2D1::Point2F(sx, p.viewRect.bottom), brush, lw * 0.65f);
				}
				c = 0.0f;
				for (double wy = FloorMod(wTop, minorWorld); wy <= wBottom + minorWorld && c < kMaxGridLinesPerAxis; wy += minorWorld, c += 1.0f)
				{
					const float sy = WorldToScreenY(wy, p);
					rt->DrawLine(D2D1::Point2F(p.viewRect.left, sy), D2D1::Point2F(p.viewRect.right, sy), brush, lw * 0.65f);
				}
			}

			brush->SetColor(pal.primary);
			float c = 0.0f;
			for (double wx = FloorMod(wLeft, unitWorld); wx <= wRight + unitWorld && c < kMaxGridLinesPerAxis; wx += unitWorld, c += 1.0f)
			{
				const float sx = WorldToScreenX(wx, p);
				rt->DrawLine(D2D1::Point2F(sx, p.viewRect.top), D2D1::Point2F(sx, p.viewRect.bottom), brush, lw);
			}
			c = 0.0f;
			for (double wy = FloorMod(wTop, unitWorld); wy <= wBottom + unitWorld && c < kMaxGridLinesPerAxis; wy += unitWorld, c += 1.0f)
			{
				const float sy = WorldToScreenY(wy, p);
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, sy), D2D1::Point2F(p.viewRect.right, sy), brush, lw);
			}

			const float axisX = WorldToScreenX(0.0, p);
			const float axisY = WorldToScreenY(0.0, p);
			const float axisLw = std::clamp(1.85f * p.dpiScale, 1.3f, 3.2f);
			const float tickHalf = 5.0f * p.dpiScale;
			const float arrowSize = 10.0f * p.dpiScale;

			brush->SetColor(pal.axis);
			const bool xVisible = axisY >= p.viewRect.top - 10.0f && axisY <= p.viewRect.bottom + 10.0f;
			const bool yVisible = axisX >= p.viewRect.left - 10.0f && axisX <= p.viewRect.right + 10.0f;

			if (xVisible)
			{
				rt->DrawLine(D2D1::Point2F(p.viewRect.left, axisY), D2D1::Point2F(p.viewRect.right - 4.0f, axisY), brush, axisLw);
				DrawArrowHead(rt, brush, D2D1::Point2F(p.viewRect.right - 4.0f, axisY), D2D1::Point2F(1.0f, 0.0f), arrowSize, axisLw);
			}
			if (yVisible)
			{
				rt->DrawLine(D2D1::Point2F(axisX, p.viewRect.bottom), D2D1::Point2F(axisX, p.viewRect.top + 4.0f), brush, axisLw);
				DrawArrowHead(rt, brush, D2D1::Point2F(axisX, p.viewRect.top + 4.0f), D2D1::Point2F(0.0f, -1.0f), arrowSize, axisLw);
			}

			ComPtr<IDWriteTextFormat> fmt;
			ComPtr<IDWriteTextFormat> axisFmt;
			if (dwriteFactory)
			{
				const float fontSize = std::clamp(11.0f * p.dpiScale, 9.0f, 16.0f);
				dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
					DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"en-US", &fmt);
				dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
					DWRITE_FONT_STYLE_ITALIC, DWRITE_FONT_STRETCH_NORMAL, fontSize + 3.0f, L"en-US", &axisFmt);
				if (fmt)
				{
					fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
					fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
				}
			}

			const float clampedAxisY = std::clamp(axisY, p.viewRect.top + 4.0f, p.viewRect.bottom - 22.0f);
			const float clampedAxisX = std::clamp(axisX, p.viewRect.left + 6.0f, p.viewRect.right - 36.0f);

			if (xVisible)
			{
				const long long iStart = static_cast<long long>(std::floor(wLeft / unitWorld));
				const long long iEnd = static_cast<long long>(std::ceil(wRight / unitWorld));
				float ticks = 0.0f;
				for (long long i = iStart; i <= iEnd && ticks < 100.0f; ++i, ticks += 1.0f)
				{
					if (i == 0) continue;
					const float sx = WorldToScreenX(static_cast<double>(i) * unitWorld, p);
					if (sx < p.viewRect.left + 12.0f || sx > p.viewRect.right - 24.0f) continue;
					brush->SetColor(pal.axis);
					rt->DrawLine(D2D1::Point2F(sx, axisY - tickHalf), D2D1::Point2F(sx, axisY + tickHalf), brush, lw * 1.15f);
					if (fmt)
					{
						brush->SetColor(pal.label);
						const std::wstring s = FormatTickValue(static_cast<double>(i) * labelScale);
						rt->DrawText(s.c_str(), static_cast<UINT32>(s.size()), fmt.Get(),
							D2D1::RectF(sx - 24.0f, axisY + tickHalf + 1.0f, sx + 24.0f, axisY + tickHalf + 18.0f), brush);
					}
				}
			}

			if (yVisible)
			{
				if (fmt) fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
				const long long jStart = static_cast<long long>(std::floor(wTop / unitWorld));
				const long long jEnd = static_cast<long long>(std::ceil(wBottom / unitWorld));
				float ticks = 0.0f;
				for (long long j = jStart; j <= jEnd && ticks < 100.0f; ++j, ticks += 1.0f)
				{
					if (j == 0) continue;
					const float sy = WorldToScreenY(static_cast<double>(j) * unitWorld, p);
					if (sy < p.viewRect.top + 22.0f || sy > p.viewRect.bottom - 12.0f) continue;
					brush->SetColor(pal.axis);
					rt->DrawLine(D2D1::Point2F(axisX - tickHalf, sy), D2D1::Point2F(axisX + tickHalf, sy), brush, lw * 1.15f);
					if (fmt)
					{
						brush->SetColor(pal.label);
						// Math convention: positive y points upward.
						const std::wstring s = FormatTickValue(-static_cast<double>(j) * labelScale);
						rt->DrawText(s.c_str(), static_cast<UINT32>(s.size()), fmt.Get(),
							D2D1::RectF(axisX - 48.0f, sy - 9.0f, axisX - tickHalf - 3.0f, sy + 10.0f), brush);
					}
				}
			}

			if (fmt)
			{
				brush->SetColor(pal.label);
				if (xVisible && yVisible)
				{
					fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
					rt->DrawText(L"O", 1, fmt.Get(),
						D2D1::RectF(axisX - 24.0f, axisY + 4.0f, axisX - 4.0f, axisY + 22.0f), brush);
				}
				if (axisFmt)
				{
					rt->DrawText(L"x", 1, axisFmt.Get(),
						D2D1::RectF(p.viewRect.right - 22.0f, clampedAxisY + 6.0f, p.viewRect.right - 4.0f, clampedAxisY + 28.0f), brush);
					rt->DrawText(L"y", 1, axisFmt.Get(),
						D2D1::RectF(clampedAxisX + 10.0f, p.viewRect.top + 4.0f, clampedAxisX + 30.0f, p.viewRect.top + 26.0f), brush);
				}
			}
		}
	}

	WbPatternPalette ResolvePatternPalette(WbColor bgColor, WbColor patternColor) noexcept
	{
		WbPatternPalette pal;
		pal.isLightBg = IsLightInkeys(bgColor);

		if (patternColor.a > 0)
		{
			pal.primary = ToD2D(patternColor, 1.0f);
			pal.secondary = ToD2D(patternColor, 0.45f);
			pal.bandTint = ToD2D(patternColor, 0.14f);
		}
		else if (pal.isLightBg)
		{
			pal.primary = D2D1::ColorF(0.06f, 0.10f, 0.16f, 0.22f);
			pal.secondary = D2D1::ColorF(0.06f, 0.10f, 0.16f, 0.12f);
			pal.bandTint = D2D1::ColorF(0.18f, 0.49f, 0.96f, 0.045f);
		}
		else
		{
			pal.primary = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.22f);
			pal.secondary = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.11f);
			pal.bandTint = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f);
		}

		if (pal.isLightBg)
		{
			pal.accent = D2D1::ColorF(0.86f, 0.27f, 0.27f, 0.48f);
			pal.axis = D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.72f);
			pal.label = D2D1::ColorF(0.14f, 0.18f, 0.24f, 0.78f);
		}
		else
		{
			pal.accent = D2D1::ColorF(0.98f, 0.56f, 0.56f, 0.52f);
			pal.axis = D2D1::ColorF(0.94f, 0.96f, 0.99f, 0.76f);
			pal.label = D2D1::ColorF(0.90f, 0.93f, 0.97f, 0.80f);
		}
		return pal;
	}

	const wchar_t* PatternDisplayName(WbExtendedPattern pattern) noexcept
	{
		switch (pattern)
		{
		case WbExtendedPattern::Blank: return L"\u7a7a\u767d";           // 空白
		case WbExtendedPattern::Dots: return L"\u70b9\u9635";            // 点阵
		case WbExtendedPattern::Grid: return L"\u65b9\u683c";            // 方格
		case WbExtendedPattern::RuledLines: return L"\u6a2a\u7ebf";      // 横线
		case WbExtendedPattern::TianZiGe: return L"\u7530\u5b57\u683c";  // 田字格
		case WbExtendedPattern::MiZiGe: return L"\u7c73\u5b57\u683c";    // 米字格
		case WbExtendedPattern::PinyinGrid: return L"\u62fc\u97f3\u683c"; // 拼音格
		case WbExtendedPattern::EnglishFourLine: return L"\u82f1\u8bed\u56db\u7ebf"; // 英语四线
		case WbExtendedPattern::MusicStaff: return L"\u4e94\u7ebf\u8c31"; // 五线谱
		case WbExtendedPattern::CoordinateAxes: return L"\u5750\u6807\u7cfb"; // 坐标系
		case WbExtendedPattern::IsometricDots: return L"\u7b49\u8ddd\u70b9\u9635"; // 等距点阵
		default: return L"\u7a7a\u767d";
		}
	}

	void DrawBackgroundPattern(
		ID2D1RenderTarget* rt,
		IDWriteFactory* dwriteFactory,
		const WbPatternRenderParams& params)
	{
		if (!rt || params.pattern == WbExtendedPattern::Blank) return;
		if (params.viewRect.right <= params.viewRect.left || params.viewRect.bottom <= params.viewRect.top) return;

		const WbPatternPalette pal = ResolvePatternPalette(params.bgColor, params.patternColor);
		ComPtr<ID2D1SolidColorBrush> brush;
		if (FAILED(rt->CreateSolidColorBrush(pal.primary, &brush)) || !brush) return;

		rt->PushAxisAlignedClip(params.viewRect, D2D1_ANTIALIAS_MODE_ALIASED);
		switch (params.pattern)
		{
		case WbExtendedPattern::Dots:
			DrawDots(rt, brush.Get(), params, pal);
			break;
		case WbExtendedPattern::Grid:
			DrawGrid(rt, brush.Get(), params, pal);
			break;
		case WbExtendedPattern::RuledLines:
			DrawRuledLines(rt, brush.Get(), params, pal);
			break;
		case WbExtendedPattern::TianZiGe:
			DrawChineseCalligraphyGrid(rt, brush.Get(), params, pal, false);
			break;
		case WbExtendedPattern::MiZiGe:
			DrawChineseCalligraphyGrid(rt, brush.Get(), params, pal, true);
			break;
		case WbExtendedPattern::PinyinGrid:
			DrawFourLineGrid(rt, brush.Get(), params, pal, false);
			break;
		case WbExtendedPattern::EnglishFourLine:
			DrawFourLineGrid(rt, brush.Get(), params, pal, true);
			break;
		case WbExtendedPattern::MusicStaff:
			DrawMusicStaff(rt, brush.Get(), params, pal);
			break;
		case WbExtendedPattern::CoordinateAxes:
			DrawCoordinateAxes(rt, brush.Get(), dwriteFactory, params, pal);
			break;
		case WbExtendedPattern::IsometricDots:
			DrawIsometricDots(rt, brush.Get(), params, pal);
			break;
		case WbExtendedPattern::Blank:
		default:
			break;
		}
		rt->PopAxisAlignedClip();
	}

	void DrawPatternPreviewSwatch(
		ID2D1RenderTarget* rt,
		D2D1_RECT_F bounds,
		WbColor bgColor,
		WbExtendedPattern pattern,
		float dpiScale)
	{
		if (!rt) return;
		ComPtr<ID2D1SolidColorBrush> bgBrush;
		if (SUCCEEDED(rt->CreateSolidColorBrush(ToD2D(bgColor), &bgBrush)) && bgBrush)
		{
			rt->FillRectangle(bounds, bgBrush.Get());
		}

		WbPatternRenderParams p;
		p.viewRect = bounds;
		p.panX = 0.0;
		p.panY = 0.0;
		p.zoom = 0.35f * (std::max)(dpiScale, 0.5f);
		p.dpiScale = (std::max)(dpiScale * 0.8f, 0.7f);
		p.bgColor = bgColor;
		p.pattern = pattern;
		DrawBackgroundPattern(rt, nullptr, p);
	}
}

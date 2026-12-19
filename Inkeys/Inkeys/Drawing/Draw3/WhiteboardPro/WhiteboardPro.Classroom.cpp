#include "WhiteboardPro.Classroom.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		constexpr std::size_t kMiniBoardMaxUndo = 50;

		[[nodiscard]] float ClampF(float v, float lo, float hi) noexcept
		{
			return std::clamp(v, lo, hi);
		}

		[[nodiscard]] bool IsAsciiWhitespace(char ch) noexcept
		{
			return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f';
		}

		[[nodiscard]] std::string TrimAscii(std::string_view sv)
		{
			std::size_t start = 0;
			while (start < sv.size() && IsAsciiWhitespace(sv[start])) ++start;
			std::size_t end = sv.size();
			while (end > start && IsAsciiWhitespace(sv[end - 1])) --end;
			return std::string(sv.substr(start, end - start));
		}

		// Splits UTF-8 text on \n, \r, \t, ',', ';', Chinese comma (U+FF0C), ideographic comma (U+3001), Chinese semicolon (U+FF1B).
		[[nodiscard]] std::vector<std::string> ParseUtf8TokenList(const std::string& utf8)
		{
			std::vector<std::string> tokens;
			std::size_t tokenStart = 0;
			std::size_t i = 0;
			auto flush = [&](std::size_t endPos)
			{
				if (endPos > tokenStart)
				{
					std::string tok = TrimAscii(std::string_view(utf8).substr(tokenStart, endPos - tokenStart));
					if (!tok.empty())
					{
						tokens.push_back(std::move(tok));
					}
				}
			};

			while (i < utf8.size())
			{
				const unsigned char c = static_cast<unsigned char>(utf8[i]);
				if (c == '\n' || c == '\r' || c == '\t' || c == ',' || c == ';')
				{
					flush(i);
					++i;
					tokenStart = i;
					continue;
				}
				if (i + 2 < utf8.size())
				{
					const unsigned char c1 = static_cast<unsigned char>(utf8[i + 1]);
					const unsigned char c2 = static_cast<unsigned char>(utf8[i + 2]);
					const bool isFullComma = (c == 0xEF && c1 == 0xBC && c2 == 0x8C);     // U+FF0C
					const bool isIdeogrComma = (c == 0xE3 && c1 == 0x80 && c2 == 0x81);   // U+3001
					const bool isFullSemi = (c == 0xEF && c1 == 0xBC && c2 == 0x9B);      // U+FF1B
					if (isFullComma || isIdeogrComma || isFullSemi)
					{
						flush(i);
						i += 3;
						tokenStart = i;
						continue;
					}
				}
				++i;
			}
			flush(utf8.size());
			return tokens;
		}

		[[nodiscard]] bool ApplyMaskCircleOp(
			WbMaskData& mask,
			const WbVec2& worldCenter,
			float radiusWorld,
			bool erase,
			bool softEdge) noexcept
		{
			if (mask.gridW <= 0 || mask.gridH <= 0 || radiusWorld <= 0.0f)
			{
				return false;
			}
			const std::size_t expected = static_cast<std::size_t>(mask.gridW) * static_cast<std::size_t>(mask.gridH);
			if (mask.alpha.size() != expected)
			{
				return false;
			}
			const WbRect b = mask.bounds.Normalized();
			if (b.Empty())
			{
				return false;
			}

			const float cellW = b.width / static_cast<float>(mask.gridW);
			const float cellH = b.height / static_cast<float>(mask.gridH);
			const int minX = std::clamp(static_cast<int>(std::floor((worldCenter.x - radiusWorld - b.x) / cellW)), 0, mask.gridW - 1);
			const int maxX = std::clamp(static_cast<int>(std::ceil((worldCenter.x + radiusWorld - b.x) / cellW)), 0, mask.gridW - 1);
			const int minY = std::clamp(static_cast<int>(std::floor((worldCenter.y - radiusWorld - b.y) / cellH)), 0, mask.gridH - 1);
			const int maxY = std::clamp(static_cast<int>(std::ceil((worldCenter.y + radiusWorld - b.y) / cellH)), 0, mask.gridH - 1);

			if ((worldCenter.x + radiusWorld < b.Left()) || (worldCenter.x - radiusWorld > b.Right()) ||
				(worldCenter.y + radiusWorld < b.Top()) || (worldCenter.y - radiusWorld > b.Bottom()))
			{
				return false;
			}

			bool changed = false;
			for (int gy = minY; gy <= maxY; ++gy)
			{
				const float py = b.y + (static_cast<float>(gy) + 0.5f) * cellH;
				for (int gx = minX; gx <= maxX; ++gx)
				{
					const float px = b.x + (static_cast<float>(gx) + 0.5f) * cellW;
					const float dist = std::hypot(px - worldCenter.x, py - worldCenter.y);
					if (dist > radiusWorld) continue;

					float strength = 1.0f;
					if (softEdge)
					{
						const float inner = radiusWorld * 0.65f;
						if (dist > inner)
						{
							strength = 1.0f - (dist - inner) / (std::max)(radiusWorld - inner, 1e-4f);
						}
					}

					const std::size_t idx = static_cast<std::size_t>(gy) * static_cast<std::size_t>(mask.gridW) + static_cast<std::size_t>(gx);
					const std::uint8_t oldVal = mask.alpha[idx];
					std::uint8_t newVal = oldVal;
					if (erase)
					{
						const std::uint8_t target = static_cast<std::uint8_t>(std::lround((1.0f - strength) * 255.0f));
						newVal = (std::min)(oldVal, target);
					}
					else
					{
						const std::uint8_t target = static_cast<std::uint8_t>(std::lround(strength * 255.0f));
						newVal = (std::max)(oldVal, target);
					}
					if (newVal != oldVal)
					{
						mask.alpha[idx] = newVal;
						changed = true;
					}
				}
			}
			return changed;
		}

		[[nodiscard]] std::string TwoDigit(int v)
		{
			std::ostringstream oss;
			oss << std::setw(2) << std::setfill('0') << (std::max)(0, v);
			return oss.str();
		}

		[[nodiscard]] float EstimateUtf8TextUnits(const std::string& s) noexcept
		{
			float units = 0.0f;
			std::size_t i = 0;
			while (i < s.size())
			{
				const unsigned char c = static_cast<unsigned char>(s[i]);
				if (c < 0x80)
				{
					units += 1.0f;
					++i;
				}
				else if ((c & 0xE0) == 0xC0)
				{
					units += 1.2f;
					i += 2;
				}
				else if ((c & 0xF0) == 0xE0)
				{
					units += 1.85f; // CJK width
					i += 3;
				}
				else if ((c & 0xF8) == 0xF0)
				{
					units += 2.0f;
					i += 4;
				}
				else
				{
					++i;
				}
			}
			return units;
		}

		[[nodiscard]] WbColor MindMapBranchColor(std::size_t idx) noexcept
		{
			static constexpr std::array<std::uint32_t, 8> kPalette = {
				0x2F80ED, 0x2EA043, 0xF97316, 0x8B5CF6,
				0x06B6D4, 0xEC4899, 0xEAB308, 0x14B8A6
			};
			return WbColor::FromRgbHex(kPalette[idx % kPalette.size()]);
		}
	}

	// ============================================================
	// Curtain
	// ============================================================
	void WbCurtain::Open() noexcept
	{
		topInset = 0.0f;
		bottomInset = 0.0f;
		leftInset = 0.0f;
		rightInset = 0.0f;
	}

	void WbCurtain::Reset() noexcept
	{
		active = true;
		topInset = 1.0f;
		bottomInset = 0.0f;
		leftInset = 0.0f;
		rightInset = 0.0f;
		peekMode = false;
	}

	void WbCurtain::TogglePeek() noexcept
	{
		peekMode = !peekMode;
	}

	void WbCurtain::SetEdgeInset(WbCurtainEdge edge, float ratio) noexcept
	{
		switch (edge)
		{
		case WbCurtainEdge::Top:
			topInset = ClampF(ratio, 0.0f, (std::max)(0.0f, 1.0f - bottomInset));
			break;
		case WbCurtainEdge::Bottom:
			bottomInset = ClampF(ratio, 0.0f, (std::max)(0.0f, 1.0f - topInset));
			break;
		case WbCurtainEdge::Left:
			leftInset = ClampF(ratio, 0.0f, (std::max)(0.0f, 1.0f - rightInset));
			break;
		case WbCurtainEdge::Right:
			rightInset = ClampF(ratio, 0.0f, (std::max)(0.0f, 1.0f - leftInset));
			break;
		default:
			break;
		}
	}

	void WbCurtain::DragEdgeByNormalized(WbCurtainEdge edge, float deltaNorm) noexcept
	{
		// Positive deltaNorm moves right/down; negative moves left/up.
		switch (edge)
		{
		case WbCurtainEdge::Top: SetEdgeInset(edge, topInset + deltaNorm); break;
		case WbCurtainEdge::Bottom: SetEdgeInset(edge, bottomInset - deltaNorm); break;
		case WbCurtainEdge::Left: SetEdgeInset(edge, leftInset + deltaNorm); break;
		case WbCurtainEdge::Right: SetEdgeInset(edge, rightInset - deltaNorm); break;
		default: break;
		}
	}

	float WbCurtain::EffectiveOpacity() const noexcept
	{
		return peekMode ? ClampF(peekOpacity, 0.1f, 0.95f) : 1.0f;
	}

	WbRect WbCurtain::ApertureRect(const WbRect& canvasRect) const noexcept
	{
		const WbRect c = canvasRect.Normalized();
		const float l = c.x + ClampF(leftInset, 0.0f, 1.0f) * c.width;
		const float t = c.y + ClampF(topInset, 0.0f, 1.0f) * c.height;
		const float r = c.Right() - ClampF(rightInset, 0.0f, 1.0f) * c.width;
		const float b = c.Bottom() - ClampF(bottomInset, 0.0f, 1.0f) * c.height;
		if (r <= l || b <= t)
		{
			return { l, t, 0.0f, 0.0f };
		}
		return { l, t, r - l, b - t };
	}

	std::vector<WbRect> WbCurtain::CoveredRects(const WbRect& canvasRect) const
	{
		std::vector<WbRect> out;
		const WbRect c = canvasRect.Normalized();
		const WbRect ap = ApertureRect(c);
		if (c.Empty()) return out;

		if (ap.Empty())
		{
			out.push_back(c);
			return out;
		}
		if (ap.Top() > c.Top())
		{
			out.push_back({ c.Left(), c.Top(), c.width, ap.Top() - c.Top() });
		}
		if (ap.Bottom() < c.Bottom())
		{
			out.push_back({ c.Left(), ap.Bottom(), c.width, c.Bottom() - ap.Bottom() });
		}
		if (ap.Left() > c.Left())
		{
			out.push_back({ c.Left(), ap.Top(), ap.Left() - c.Left(), ap.height });
		}
		if (ap.Right() < c.Right())
		{
			out.push_back({ ap.Right(), ap.Top(), c.Right() - ap.Right(), ap.height });
		}
		return out;
	}

	WbCurtainEdge WbCurtain::HitTestEdge(const WbRect& canvasRect, const WbVec2& pt, float handleThicknessPx) const noexcept
	{
		const WbRect c = canvasRect.Normalized();
		if (c.Empty()) return WbCurtainEdge::None;
		const float tol = (std::max)(handleThicknessPx, 4.0f);

		const float topY = c.Top() + ClampF(topInset, 0.0f, 1.0f) * c.height;
		const float botY = c.Bottom() - ClampF(bottomInset, 0.0f, 1.0f) * c.height;
		const float leftX = c.Left() + ClampF(leftInset, 0.0f, 1.0f) * c.width;
		const float rightX = c.Right() - ClampF(rightInset, 0.0f, 1.0f) * c.width;

		float bestDist = tol + 1.0f;
		WbCurtainEdge best = WbCurtainEdge::None;
		auto tryEdge = [&](WbCurtainEdge edge, float dist, bool inSpan)
		{
			if (inSpan && dist <= tol && dist < bestDist)
			{
				bestDist = dist;
				best = edge;
			}
		};

		const bool inX = pt.x >= c.Left() - tol && pt.x <= c.Right() + tol;
		const bool inY = pt.y >= c.Top() - tol && pt.y <= c.Bottom() + tol;
		tryEdge(WbCurtainEdge::Top, std::fabs(pt.y - topY), inX);
		tryEdge(WbCurtainEdge::Bottom, std::fabs(pt.y - botY), inX);
		tryEdge(WbCurtainEdge::Left, std::fabs(pt.x - leftX), inY);
		tryEdge(WbCurtainEdge::Right, std::fabs(pt.x - rightX), inY);
		return best;
	}

	// ============================================================
	// Spotlight
	// ============================================================
	void WbSpotlight::SetDimOpacity(float opacity) noexcept
	{
		dimOpacity = ClampF(opacity, 0.2f, 0.95f);
	}

	void WbSpotlight::SetRadius(float newRadiusPx) noexcept
	{
		radiusPx = ClampF(newRadiusPx, 30.0f, 1200.0f);
	}

	void WbSpotlight::SetRectSize(float widthPx, float heightPx) noexcept
	{
		rectWidthPx = ClampF(widthPx, 40.0f, 2400.0f);
		rectHeightPx = ClampF(heightPx, 40.0f, 2400.0f);
	}

	void WbSpotlight::ToggleShape() noexcept
	{
		shape = (shape == WbSpotlightShape::Circle) ? WbSpotlightShape::Rect : WbSpotlightShape::Circle;
	}

	void WbSpotlight::MoveTo(const WbVec2& newCenter) noexcept
	{
		center = newCenter;
	}

	WbRect WbSpotlight::ApertureRect() const noexcept
	{
		if (shape == WbSpotlightShape::Circle)
		{
			return { center.x - radiusPx, center.y - radiusPx, radiusPx * 2.0f, radiusPx * 2.0f };
		}
		return { center.x - rectWidthPx * 0.5f, center.y - rectHeightPx * 0.5f, rectWidthPx, rectHeightPx };
	}

	bool WbSpotlight::IsPointInsideAperture(const WbVec2& pt) const noexcept
	{
		if (shape == WbSpotlightShape::Circle)
		{
			return WbVec2::Distance(pt, center) <= radiusPx;
		}
		return ApertureRect().Contains(pt);
	}

	WbSpotlightHit WbSpotlight::HitTest(const WbVec2& pt, float edgeTolerancePx) const noexcept
	{
		const float tol = (std::max)(edgeTolerancePx, 4.0f);
		if (shape == WbSpotlightShape::Circle)
		{
			const float d = WbVec2::Distance(pt, center);
			if (std::fabs(d - radiusPx) <= tol)
			{
				return WbSpotlightHit::ResizeRadius;
			}
			return d < radiusPx ? WbSpotlightHit::Move : WbSpotlightHit::None;
		}

		const WbRect r = ApertureRect();
		const bool withinY = pt.y >= r.Top() - tol && pt.y <= r.Bottom() + tol;
		const bool withinX = pt.x >= r.Left() - tol && pt.x <= r.Right() + tol;
		if (withinY && std::fabs(pt.x - r.Left()) <= tol) return WbSpotlightHit::ResizeLeft;
		if (withinY && std::fabs(pt.x - r.Right()) <= tol) return WbSpotlightHit::ResizeRight;
		if (withinX && std::fabs(pt.y - r.Top()) <= tol) return WbSpotlightHit::ResizeTop;
		if (withinX && std::fabs(pt.y - r.Bottom()) <= tol) return WbSpotlightHit::ResizeBottom;
		return r.Contains(pt) ? WbSpotlightHit::Move : WbSpotlightHit::None;
	}

	void WbSpotlight::ApplyDrag(WbSpotlightHit hit, const WbVec2& delta) noexcept
	{
		switch (hit)
		{
		case WbSpotlightHit::Move:
			center += delta;
			break;
		case WbSpotlightHit::ResizeRadius:
			SetRadius(radiusPx + delta.x);
			break;
		case WbSpotlightHit::ResizeLeft:
		{
			const float newW = ClampF(rectWidthPx - delta.x, 40.0f, 2400.0f);
			const float actualDelta = rectWidthPx - newW;
			rectWidthPx = newW;
			center.x += actualDelta * 0.5f;
			break;
		}
		case WbSpotlightHit::ResizeRight:
		{
			const float newW = ClampF(rectWidthPx + delta.x, 40.0f, 2400.0f);
			const float actualDelta = newW - rectWidthPx;
			rectWidthPx = newW;
			center.x += actualDelta * 0.5f;
			break;
		}
		case WbSpotlightHit::ResizeTop:
		{
			const float newH = ClampF(rectHeightPx - delta.y, 40.0f, 2400.0f);
			const float actualDelta = rectHeightPx - newH;
			rectHeightPx = newH;
			center.y += actualDelta * 0.5f;
			break;
		}
		case WbSpotlightHit::ResizeBottom:
		{
			const float newH = ClampF(rectHeightPx + delta.y, 40.0f, 2400.0f);
			const float actualDelta = newH - rectHeightPx;
			rectHeightPx = newH;
			center.y += actualDelta * 0.5f;
			break;
		}
		default:
			break;
		}
	}

	// ============================================================
	// Magnifier
	// ============================================================
	void WbMagnifier::SetZoom(float newZoom) noexcept
	{
		zoom = ClampF(newZoom, 1.5f, 4.0f);
	}

	void WbMagnifier::AdjustZoomByWheel(float wheelSteps, float stepPerNotch) noexcept
	{
		SetZoom(zoom + wheelSteps * stepPerNotch);
	}

	void WbMagnifier::SetRadius(float newRadiusPx) noexcept
	{
		radiusPx = ClampF(newRadiusPx, 50.0f, 500.0f);
	}

	void WbMagnifier::ToggleShape() noexcept
	{
		shape = (shape == WbMagnifierShape::Circle) ? WbMagnifierShape::Square : WbMagnifierShape::Circle;
	}

	void WbMagnifier::MoveBy(const WbVec2& delta) noexcept
	{
		center += delta;
	}

	WbRect WbMagnifier::LensRect() const noexcept
	{
		return { center.x - radiusPx, center.y - radiusPx, radiusPx * 2.0f, radiusPx * 2.0f };
	}

	WbRect WbMagnifier::SourceRect() const noexcept
	{
		const float z = ClampF(zoom, 1.5f, 4.0f);
		const float half = radiusPx / z;
		return { center.x - half, center.y - half, half * 2.0f, half * 2.0f };
	}

	bool WbMagnifier::ContainsPoint(const WbVec2& pt) const noexcept
	{
		if (shape == WbMagnifierShape::Circle)
		{
			return WbVec2::Distance(pt, center) <= radiusPx;
		}
		return LensRect().Contains(pt);
	}

	// ============================================================
	// ScratchMask
	// ============================================================
	namespace WbScratchMask
	{
		void InitMask(
			WbMaskData& mask,
			const WbRect& bounds,
			int gridW,
			int gridH,
			WbColor color,
			std::string label)
		{
			mask.bounds = bounds.Normalized();
			mask.gridW = std::clamp(gridW, 1, 1024);
			mask.gridH = std::clamp(gridH, 1, 1024);
			mask.alpha.assign(static_cast<std::size_t>(mask.gridW) * static_cast<std::size_t>(mask.gridH), 255u);
			mask.color = color;
			mask.label = std::move(label);
		}

		bool EraseCircle(WbMaskData& mask, const WbVec2& worldCenter, float radiusWorld, bool softEdge) noexcept
		{
			return ApplyMaskCircleOp(mask, worldCenter, radiusWorld, true, softEdge);
		}

		bool RestoreCircle(WbMaskData& mask, const WbVec2& worldCenter, float radiusWorld, bool softEdge) noexcept
		{
			return ApplyMaskCircleOp(mask, worldCenter, radiusWorld, false, softEdge);
		}

		void RevealAll(WbMaskData& mask) noexcept
		{
			std::fill(mask.alpha.begin(), mask.alpha.end(), static_cast<std::uint8_t>(0u));
		}

		void CoverAll(WbMaskData& mask) noexcept
		{
			std::fill(mask.alpha.begin(), mask.alpha.end(), static_cast<std::uint8_t>(255u));
		}

		float RevealedRatio(const WbMaskData& mask) noexcept
		{
			if (mask.alpha.empty())
			{
				return 0.0f;
			}
			double sum = 0.0;
			for (std::uint8_t a : mask.alpha)
			{
				sum += 1.0 - static_cast<double>(a) / 255.0;
			}
			return ClampF(static_cast<float>(sum / static_cast<double>(mask.alpha.size())), 0.0f, 1.0f);
		}

		std::uint8_t SampleAlphaAt(const WbMaskData& mask, const WbVec2& worldPt) noexcept
		{
			if (mask.gridW <= 0 || mask.gridH <= 0) return 0;
			const std::size_t expected = static_cast<std::size_t>(mask.gridW) * static_cast<std::size_t>(mask.gridH);
			if (mask.alpha.size() != expected) return 0;
			const WbRect b = mask.bounds.Normalized();
			if (b.Empty() || !b.Contains(worldPt)) return 0;
			const int gx = std::clamp(static_cast<int>(((worldPt.x - b.x) / b.width) * static_cast<float>(mask.gridW)), 0, mask.gridW - 1);
			const int gy = std::clamp(static_cast<int>(((worldPt.y - b.y) / b.height) * static_cast<float>(mask.gridH)), 0, mask.gridH - 1);
			return mask.alpha[static_cast<std::size_t>(gy) * static_cast<std::size_t>(mask.gridW) + static_cast<std::size_t>(gx)];
		}
	}

	// ============================================================
	// Board-in-Board
	// ============================================================
	WbMiniBoardPage& WbMiniBoard::CurrentPage()
	{
		if (pages.empty())
		{
			pages.emplace_back();
			activePage = 0;
		}
		if (activePage >= pages.size())
		{
			activePage = pages.size() - 1;
		}
		return pages[activePage];
	}

	const WbMiniBoardPage& WbMiniBoard::CurrentPage() const
	{
		static const WbMiniBoardPage kEmpty{};
		if (pages.empty()) return kEmpty;
		return pages[(std::min)(activePage, pages.size() - 1)];
	}

	std::size_t WbMiniBoard::AddPage()
	{
		pages.emplace_back();
		activePage = pages.size() - 1;
		return activePage;
	}

	bool WbMiniBoard::SwitchPage(std::size_t index) noexcept
	{
		if (index >= pages.size()) return false;
		activePage = index;
		return true;
	}

	bool WbMiniBoard::NextPage() noexcept
	{
		if (activePage + 1 >= pages.size()) return false;
		++activePage;
		return true;
	}

	bool WbMiniBoard::PrevPage() noexcept
	{
		if (activePage == 0) return false;
		--activePage;
		return true;
	}

	void WbMiniBoard::AddStroke(WbStrokeData stroke)
	{
		WbMiniBoardPage& pg = CurrentPage();
		pg.undoStack.push_back(pg.strokes);
		if (pg.undoStack.size() > kMiniBoardMaxUndo)
		{
			pg.undoStack.erase(pg.undoStack.begin());
		}
		pg.redoStack.clear();
		pg.strokes.push_back(std::move(stroke));
	}

	void WbMiniBoard::ClearCurrentPage()
	{
		WbMiniBoardPage& pg = CurrentPage();
		if (pg.strokes.empty()) return;
		pg.undoStack.push_back(pg.strokes);
		if (pg.undoStack.size() > kMiniBoardMaxUndo)
		{
			pg.undoStack.erase(pg.undoStack.begin());
		}
		pg.redoStack.clear();
		pg.strokes.clear();
	}

	bool WbMiniBoard::Undo()
	{
		WbMiniBoardPage& pg = CurrentPage();
		if (pg.undoStack.empty()) return false;
		pg.redoStack.push_back(std::move(pg.strokes));
		pg.strokes = std::move(pg.undoStack.back());
		pg.undoStack.pop_back();
		return true;
	}

	bool WbMiniBoard::Redo()
	{
		WbMiniBoardPage& pg = CurrentPage();
		if (pg.redoStack.empty()) return false;
		pg.undoStack.push_back(std::move(pg.strokes));
		pg.strokes = std::move(pg.redoStack.back());
		pg.redoStack.pop_back();
		return true;
	}

	bool WbMiniBoard::CanUndo() const noexcept
	{
		return !CurrentPage().undoStack.empty();
	}

	bool WbMiniBoard::CanRedo() const noexcept
	{
		return !CurrentPage().redoStack.empty();
	}

	void WbMiniBoard::ToggleMinimized() noexcept
	{
		minimized = !minimized;
	}

	void WbMiniBoard::MoveBy(const WbVec2& delta) noexcept
	{
		rect.x += delta.x;
		rect.y += delta.y;
	}

	void WbMiniBoard::ResizeTo(float widthPx, float heightPx) noexcept
	{
		rect.width = ClampF(widthPx, 220.0f, 1920.0f);
		rect.height = ClampF(heightPx, 150.0f, 1200.0f);
	}

	WbRect WbMiniBoard::CanvasRect(float titleBarHeightPx) const noexcept
	{
		const WbRect r = rect.Normalized();
		const float th = (std::max)(titleBarHeightPx, 20.0f);
		return { r.x, r.y + th, r.width, (std::max)(0.0f, r.height - th) };
	}

	WbMiniBoardHit WbMiniBoard::HitTest(const WbVec2& pt, float titleBarHeightPx) const noexcept
	{
		const WbRect r = rect.Normalized();
		const float th = (std::max)(titleBarHeightPx, 20.0f);
		const float effectiveH = minimized ? th : r.height;
		const WbRect outer{ r.x, r.y, r.width, effectiveH };
		if (!outer.Contains(pt))
		{
			return WbMiniBoardHit::None;
		}

		// Title bar buttons laid out right-to-left (26px slots).
		if (pt.y <= r.y + th)
		{
			const float btnW = 26.0f;
			const float closeL = r.Right() - btnW;
			const float minL = closeL - btnW;
			const float stampL = minL - btnW;
			const float clearL = stampL - btnW;
			const float addPageL = clearL - btnW;
			const float nextL = addPageL - btnW;
			const float prevL = nextL - btnW;

			if (pt.x >= closeL) return WbMiniBoardHit::CloseButton;
			if (pt.x >= minL) return WbMiniBoardHit::MinimizeButton;
			if (pt.x >= stampL) return WbMiniBoardHit::StampButton;
			if (pt.x >= clearL) return WbMiniBoardHit::ClearButton;
			if (pt.x >= addPageL) return WbMiniBoardHit::AddPageButton;
			if (pt.x >= nextL) return WbMiniBoardHit::NextPageButton;
			if (pt.x >= prevL) return WbMiniBoardHit::PrevPageButton;
			return WbMiniBoardHit::TitleBar;
		}

		if (pt.x >= r.Right() - 18.0f && pt.y >= r.Bottom() - 18.0f)
		{
			return WbMiniBoardHit::ResizeSE;
		}
		return WbMiniBoardHit::Canvas;
	}

	WbObject WbMiniBoard::ExportStampObject(
		WbId newObjectId,
		const WbVec2& targetWorldPos,
		float targetWidth,
		float titleBarHeightPx) const
	{
		WbObject obj;
		obj.id = newObjectId;
		obj.kind = WbObjectKind::StrokeGroup;
		obj.name = title + " Stamp";

		const WbRect canvas = CanvasRect(titleBarHeightPx);
		const float srcW = (std::max)(canvas.width, 1.0f);
		const float srcH = (std::max)(canvas.height, 1.0f);
		const float dstW = (std::max)(targetWidth, 20.0f);
		const float scale = dstW / srcW;
		const float dstH = srcH * scale;

		obj.transform.tx = targetWorldPos.x;
		obj.transform.ty = targetWorldPos.y;
		obj.localBounds = { 0.0f, 0.0f, dstW, dstH };

		const WbMiniBoardPage& pg = CurrentPage();
		obj.strokes.reserve(pg.strokes.size());
		for (const auto& s : pg.strokes)
		{
			WbStrokeData copy = s;
			copy.baseWidth *= scale;
			for (auto& sp : copy.points)
			{
				sp.x = (sp.x - canvas.x) * scale;
				sp.y = (sp.y - canvas.y) * scale;
			}
			obj.strokes.push_back(std::move(copy));
		}
		return obj;
	}

	WbMiniBoard& WbBoardInBoardManager::AddBoard(std::string title, const WbRect& rect, WbColor bgColor)
	{
		WbMiniBoard board;
		board.id = nextId_++;
		board.title = std::move(title);
		board.rect = rect.Normalized();
		board.bgColor = bgColor;
		board.penColor = bgColor.IsLight() ? WbColor::Black() : WbColor::White();
		boards_.push_back(std::move(board));
		activeBoardId_ = boards_.back().id;
		return boards_.back();
	}

	bool WbBoardInBoardManager::RemoveBoard(WbId id)
	{
		const auto it = std::find_if(boards_.begin(), boards_.end(), [id](const WbMiniBoard& b) { return b.id == id; });
		if (it == boards_.end()) return false;
		boards_.erase(it);
		if (activeBoardId_ == id)
		{
			activeBoardId_ = boards_.empty() ? kWbInvalidId : boards_.back().id;
		}
		return true;
	}

	WbMiniBoard* WbBoardInBoardManager::FindBoard(WbId id) noexcept
	{
		for (auto& b : boards_)
		{
			if (b.id == id) return &b;
		}
		return nullptr;
	}

	const WbMiniBoard* WbBoardInBoardManager::FindBoard(WbId id) const noexcept
	{
		for (const auto& b : boards_)
		{
			if (b.id == id) return &b;
		}
		return nullptr;
	}

	bool WbBoardInBoardManager::BringToFront(WbId id)
	{
		const auto it = std::find_if(boards_.begin(), boards_.end(), [id](const WbMiniBoard& b) { return b.id == id; });
		if (it == boards_.end()) return false;
		WbMiniBoard moved = std::move(*it);
		boards_.erase(it);
		boards_.push_back(std::move(moved));
		activeBoardId_ = id;
		return true;
	}

	void WbBoardInBoardManager::Clear() noexcept
	{
		boards_.clear();
		activeBoardId_ = kWbInvalidId;
	}

	// ============================================================
	// Timer / Stopwatch
	// ============================================================
	void WbClassroomTimer::SetCountdown(double totalSeconds) noexcept
	{
		mode_ = WbTimerMode::Countdown;
		running_ = false;
		alarmTriggered_ = false;
		initialSeconds_ = (std::max)(0.0, totalSeconds);
		remainingSeconds_ = initialSeconds_;
		elapsedSeconds_ = 0.0;
	}

	void WbClassroomTimer::SetStopwatch() noexcept
	{
		mode_ = WbTimerMode::Stopwatch;
		running_ = false;
		alarmTriggered_ = false;
		initialSeconds_ = 0.0;
		remainingSeconds_ = 0.0;
		elapsedSeconds_ = 0.0;
	}

	void WbClassroomTimer::Start() noexcept
	{
		if (mode_ == WbTimerMode::Countdown && remainingSeconds_ <= 0.0)
		{
			return;
		}
		running_ = true;
	}

	void WbClassroomTimer::Pause() noexcept
	{
		running_ = false;
	}

	void WbClassroomTimer::ToggleStartPause() noexcept
	{
		if (running_) Pause();
		else Start();
	}

	void WbClassroomTimer::Reset() noexcept
	{
		running_ = false;
		alarmTriggered_ = false;
		remainingSeconds_ = (mode_ == WbTimerMode::Countdown) ? initialSeconds_ : 0.0;
		elapsedSeconds_ = 0.0;
	}

	bool WbClassroomTimer::Tick(double dtSec) noexcept
	{
		if (!running_ || dtSec <= 0.0 || !std::isfinite(dtSec))
		{
			return false;
		}
		if (mode_ == WbTimerMode::Stopwatch)
		{
			elapsedSeconds_ += dtSec;
			return false;
		}
		const double prev = remainingSeconds_;
		remainingSeconds_ = (std::max)(0.0, remainingSeconds_ - dtSec);
		elapsedSeconds_ += (prev - remainingSeconds_);
		if (prev > 0.0 && remainingSeconds_ <= 0.0)
		{
			running_ = false;
			alarmTriggered_ = true;
			return true;
		}
		return false;
	}

	std::string WbClassroomTimer::Formatted() const
	{
		const long long total = (mode_ == WbTimerMode::Countdown)
			? static_cast<long long>(std::ceil((std::max)(0.0, remainingSeconds_)))
			: static_cast<long long>(std::floor((std::max)(0.0, elapsedSeconds_)));
		const long long hrs = total / 3600;
		const long long mins = (total % 3600) / 60;
		const long long secs = total % 60;
		if (hrs > 0)
		{
			return TwoDigit(static_cast<int>(hrs)) + ":" + TwoDigit(static_cast<int>(mins)) + ":" + TwoDigit(static_cast<int>(secs));
		}
		return TwoDigit(static_cast<int>(mins)) + ":" + TwoDigit(static_cast<int>(secs));
	}

	// ============================================================
	// RandomRollCall
	// ============================================================
	WbRandomRollCall::WbRandomRollCall()
		: rng_(std::random_device{}())
	{
	}

	void WbRandomRollCall::Seed(std::uint64_t seed) noexcept
	{
		rng_.seed(seed);
	}

	void WbRandomRollCall::SetRosterFromText(const std::string& utf8Text)
	{
		SetRoster(ParseUtf8TokenList(utf8Text));
	}

	void WbRandomRollCall::SetRoster(std::vector<std::string> names)
	{
		roster_ = std::move(names);
		history_.clear();
		cycleCount_ = 0;
		ResetPool();
	}

	void WbRandomRollCall::ResetPool()
	{
		pool_ = roster_;
		std::shuffle(pool_.begin(), pool_.end(), rng_);
	}

	void WbRandomRollCall::RefillPool(const std::string& avoidFirst)
	{
		pool_ = roster_;
		std::shuffle(pool_.begin(), pool_.end(), rng_);
		++cycleCount_;
		// Avoid immediate repeat across cycle boundary when there are >= 2 students.
		if (pool_.size() > 1 && !avoidFirst.empty() && pool_.back() == avoidFirst)
		{
			std::swap(pool_.front(), pool_.back());
		}
	}

	std::vector<std::string> WbRandomRollCall::Draw(std::size_t count)
	{
		std::vector<std::string> picks;
		if (roster_.empty() || count == 0)
		{
			return picks;
		}
		const std::size_t n = std::clamp(count, std::size_t{ 1 }, roster_.size());
		picks.reserve(n);
		for (std::size_t i = 0; i < n; ++i)
		{
			if (pool_.empty())
			{
				const std::string last = picks.empty() ? (history_.empty() ? std::string{} : history_.back()) : picks.back();
				RefillPool(last);
			}
			std::string chosen = std::move(pool_.back());
			pool_.pop_back();
			picks.push_back(chosen);
			history_.push_back(std::move(chosen));
			if (history_.size() > maxHistory_)
			{
				history_.erase(history_.begin());
			}
		}
		return picks;
	}

	// ============================================================
	// DiceRoller & LotDraw
	// ============================================================
	WbDiceRoller::WbDiceRoller()
		: rng_(std::random_device{}())
	{
	}

	void WbDiceRoller::Seed(std::uint64_t seed) noexcept
	{
		rng_.seed(seed);
	}

	void WbDiceRoller::SetDiceCount(int count) noexcept
	{
		diceCount_ = std::clamp(count, 1, 6);
	}

	void WbDiceRoller::SetSides(int sides) noexcept
	{
		sides_ = std::clamp(sides, 2, 20);
	}

	std::vector<int> WbDiceRoller::Roll()
	{
		std::uniform_int_distribution<int> dist(1, sides_);
		lastValues_.clear();
		lastValues_.reserve(static_cast<std::size_t>(diceCount_));
		lastSum_ = 0;
		for (int i = 0; i < diceCount_; ++i)
		{
			const int v = dist(rng_);
			lastValues_.push_back(v);
			lastSum_ += v;
		}
		return lastValues_;
	}

	WbLotDraw::WbLotDraw()
		: rng_(std::random_device{}())
	{
	}

	void WbLotDraw::Seed(std::uint64_t seed) noexcept
	{
		rng_.seed(seed);
	}

	void WbLotDraw::SetOptionsFromText(const std::string& utf8Text)
	{
		SetOptions(ParseUtf8TokenList(utf8Text));
	}

	void WbLotDraw::SetOptions(std::vector<std::string> options)
	{
		options_ = std::move(options);
		history_.clear();
		lastIndex_ = -1;
		lastResult_.clear();
		ResetPool();
	}

	void WbLotDraw::SetRemoveAfterDraw(bool removeAfterDraw) noexcept
	{
		removeAfterDraw_ = removeAfterDraw;
	}

	void WbLotDraw::ResetPool()
	{
		pool_.clear();
		pool_.reserve(options_.size());
		for (std::size_t i = 0; i < options_.size(); ++i)
		{
			pool_.push_back(i);
		}
		std::shuffle(pool_.begin(), pool_.end(), rng_);
	}

	std::string WbLotDraw::DrawOne()
	{
		if (options_.empty())
		{
			lastIndex_ = -1;
			lastResult_.clear();
			return {};
		}

		std::size_t chosenIdx = 0;
		if (removeAfterDraw_)
		{
			if (pool_.empty())
			{
				ResetPool();
			}
			chosenIdx = pool_.back();
			pool_.pop_back();
		}
		else
		{
			std::uniform_int_distribution<std::size_t> dist(0, options_.size() - 1);
			chosenIdx = dist(rng_);
		}

		lastIndex_ = static_cast<int>(chosenIdx);
		lastResult_ = options_[chosenIdx];
		history_.push_back(lastResult_);
		if (history_.size() > 50)
		{
			history_.erase(history_.begin());
		}
		return lastResult_;
	}

	// ============================================================
	// MindMapEngine
	// ============================================================
	namespace WbMindMapEngine
	{
		WbId AllocateNodeId(const WbMindMapData& map) noexcept
		{
			WbId maxId = 0;
			for (const auto& n : map.nodes)
			{
				if (n.id > maxId) maxId = n.id;
			}
			return maxId + 1;
		}

		void InitDefaultMap(WbMindMapData& map, const std::string& rootText, WbId rootId)
		{
			map.nodes.clear();
			map.rootId = (rootId == kWbInvalidId) ? 1 : rootId;
			WbMindMapNode root;
			root.id = map.rootId;
			root.parentId = kWbInvalidId;
			root.text = rootText;
			root.color = WbColor::FromRgbHex(0x1E3A8A);
			root.textColor = WbColor::White();
			map.nodes.push_back(std::move(root));
		}

		WbMindMapNode* FindNode(WbMindMapData& map, WbId id) noexcept
		{
			for (auto& n : map.nodes)
			{
				if (n.id == id) return &n;
			}
			return nullptr;
		}

		const WbMindMapNode* FindNode(const WbMindMapData& map, WbId id) noexcept
		{
			for (const auto& n : map.nodes)
			{
				if (n.id == id) return &n;
			}
			return nullptr;
		}

		WbId AddChild(WbMindMapData& map, WbId parentId, const std::string& text, WbId explicitId)
		{
			WbMindMapNode* parent = FindNode(map, parentId);
			if (!parent) return kWbInvalidId;
			parent->collapsed = false;
			const WbColor parentColor = parent->color;
			const bool parentIsRoot = (parentId == map.rootId);

			std::size_t existingChildren = 0;
			for (const auto& n : map.nodes)
			{
				if (n.parentId == parentId) ++existingChildren;
			}

			WbMindMapNode child;
			child.id = (explicitId != kWbInvalidId) ? explicitId : AllocateNodeId(map);
			child.parentId = parentId;
			child.text = text;
			auto lighten = [](WbColor c, float amount) -> WbColor
			{
				auto blend = [amount](std::uint8_t ch) -> std::uint8_t
				{
					return static_cast<std::uint8_t>(std::lround(static_cast<float>(ch) + (255.0f - static_cast<float>(ch)) * amount));
				};
				return { blend(c.r), blend(c.g), blend(c.b), 255u };
			};
			child.color = parentIsRoot ? MindMapBranchColor(existingChildren) : lighten(parentColor, 0.14f);
			child.textColor = child.color.IsLight() ? WbColor::Black() : WbColor::White();
			const WbId id = child.id;
			map.nodes.push_back(std::move(child));
			return id;
		}

		WbId AddSibling(WbMindMapData& map, WbId nodeId, const std::string& text, WbId explicitId)
		{
			if (nodeId == map.rootId) return kWbInvalidId;
			auto it = std::find_if(map.nodes.begin(), map.nodes.end(), [nodeId](const WbMindMapNode& n) { return n.id == nodeId; });
			if (it == map.nodes.end()) return kWbInvalidId;
			const WbId parentId = it->parentId;
			const WbColor baseColor = it->color;
			const bool parentIsRoot = (parentId == map.rootId);

			std::size_t existingSiblings = 0;
			for (const auto& n : map.nodes)
			{
				if (n.parentId == parentId) ++existingSiblings;
			}

			WbMindMapNode sib;
			sib.id = (explicitId != kWbInvalidId) ? explicitId : AllocateNodeId(map);
			sib.parentId = parentId;
			sib.text = text;
			sib.color = parentIsRoot ? MindMapBranchColor(existingSiblings) : baseColor;
			sib.textColor = sib.color.IsLight() ? WbColor::Black() : WbColor::White();
			const WbId id = sib.id;
			map.nodes.insert(it + 1, std::move(sib));
			return id;
		}

		std::size_t DeleteSubtree(WbMindMapData& map, WbId nodeId)
		{
			if (nodeId == map.rootId || !FindNode(map, nodeId))
			{
				return 0;
			}
			std::unordered_set<WbId> doomed;
			doomed.insert(nodeId);
			bool added = true;
			while (added)
			{
				added = false;
				for (const auto& n : map.nodes)
				{
					if (!doomed.count(n.id) && doomed.count(n.parentId))
					{
						doomed.insert(n.id);
						added = true;
					}
				}
			}
			const std::size_t before = map.nodes.size();
			map.nodes.erase(
				std::remove_if(map.nodes.begin(), map.nodes.end(), [&](const WbMindMapNode& n) { return doomed.count(n.id) > 0; }),
				map.nodes.end());
			return before - map.nodes.size();
		}

		bool ToggleCollapse(WbMindMapData& map, WbId nodeId) noexcept
		{
			WbMindMapNode* node = FindNode(map, nodeId);
			if (!node) return false;
			node->collapsed = !node->collapsed;
			return true;
		}

		bool MoveNode(WbMindMapData& map, WbId nodeId, WbId newParentId)
		{
			if (nodeId == map.rootId || nodeId == newParentId) return false;
			WbMindMapNode* node = FindNode(map, nodeId);
			const WbMindMapNode* newParent = FindNode(map, newParentId);
			if (!node || !newParent) return false;

			// Reject cycle: walk ancestors of newParentId.
			WbId cur = newParentId;
			std::size_t guard = 0;
			while (cur != kWbInvalidId && guard <= map.nodes.size())
			{
				if (cur == nodeId) return false;
				const WbMindMapNode* anc = FindNode(map, cur);
				if (!anc) break;
				cur = anc->parentId;
				++guard;
			}
			node->parentId = newParentId;
			return true;
		}

		WbMindMapLayoutResult ComputeLayout(
			WbMindMapData& map,
			const WbVec2& rootCenter,
			float minNodeWidth,
			float nodeHeight)
		{
			WbMindMapLayoutResult result;
			if (map.nodes.empty())
			{
				return result;
			}

			std::unordered_map<WbId, std::size_t> idToIndex;
			for (std::size_t i = 0; i < map.nodes.size(); ++i)
			{
				idToIndex[map.nodes[i].id] = i;
			}
			if (!idToIndex.count(map.rootId))
			{
				map.rootId = map.nodes.front().id;
			}

			std::unordered_map<WbId, std::vector<WbId>> children;
			for (const auto& n : map.nodes)
			{
				if (n.parentId != kWbInvalidId && idToIndex.count(n.parentId) && n.id != map.rootId)
				{
					children[n.parentId].push_back(n.id);
				}
			}

			const float hGap = (std::max)(map.hGap, 16.0f);
			const float vGap = (std::max)(map.vGap, 8.0f);
			const float minW = (std::max)(minNodeWidth, 48.0f);
			const float nH = (std::max)(nodeHeight, 24.0f);

			auto nodeWidth = [&](WbId id) -> float
			{
				const auto& n = map.nodes[idToIndex[id]];
				const float units = EstimateUtf8TextUnits(n.text);
				const float extra = (id == map.rootId) ? 38.0f : 28.0f;
				return (std::max)(minW, units * 10.0f + extra);
			};
			auto nodeHeightFor = [&](WbId id) -> float
			{
				return (id == map.rootId) ? (nH + 10.0f) : nH;
			};

			// Compute subtree span for vertical packing (TreeRight / MindMapRadial) or horizontal packing (OrgChartDown).
			std::unordered_map<WbId, float> subtreeSpan;
			auto computeVerticalSpan = [&](auto&& self, WbId id) -> float
			{
				const auto& n = map.nodes[idToIndex[id]];
				const float selfH = nodeHeightFor(id);
				const auto it = children.find(id);
				if (n.collapsed || it == children.end() || it->second.empty())
				{
					subtreeSpan[id] = selfH;
					return selfH;
				}
				float sum = 0.0f;
				for (std::size_t i = 0; i < it->second.size(); ++i)
				{
					sum += self(self, it->second[i]);
					if (i > 0) sum += vGap;
				}
				const float span = (std::max)(selfH, sum);
				subtreeSpan[id] = span;
				return span;
			};

			auto computeHorizontalSpan = [&](auto&& self, WbId id) -> float
			{
				const auto& n = map.nodes[idToIndex[id]];
				const float selfW = nodeWidth(id);
				const auto it = children.find(id);
				if (n.collapsed || it == children.end() || it->second.empty())
				{
					subtreeSpan[id] = selfW;
					return selfW;
				}
				float sum = 0.0f;
				for (std::size_t i = 0; i < it->second.size(); ++i)
				{
					sum += self(self, it->second[i]);
					if (i > 0) sum += hGap;
				}
				const float span = (std::max)(selfW, sum);
				subtreeSpan[id] = span;
				return span;
			};

			auto addBezierHoriz = [&](WbId parentId, WbId childId, bool goRight)
			{
				const WbRect& pr = map.nodes[idToIndex[parentId]].rect;
				const WbRect& cr = map.nodes[idToIndex[childId]].rect;
				const WbVec2 p0 = goRight ? WbVec2{ pr.Right(), pr.CenterY() } : WbVec2{ pr.Left(), pr.CenterY() };
				const WbVec2 p3 = goRight ? WbVec2{ cr.Left(), cr.CenterY() } : WbVec2{ cr.Right(), cr.CenterY() };
				const float dx = (p3.x - p0.x) * 0.52f;
				result.edges.push_back({ parentId, childId, p0, { p0.x + dx, p0.y }, { p3.x - dx, p3.y }, p3 });
			};

			auto addBezierVert = [&](WbId parentId, WbId childId)
			{
				const WbRect& pr = map.nodes[idToIndex[parentId]].rect;
				const WbRect& cr = map.nodes[idToIndex[childId]].rect;
				const WbVec2 p0{ pr.CenterX(), pr.Bottom() };
				const WbVec2 p3{ cr.CenterX(), cr.Top() };
				const float dy = (p3.y - p0.y) * 0.52f;
				result.edges.push_back({ parentId, childId, p0, { p0.x, p0.y + dy }, { p3.x, p3.y - dy }, p3 });
			};

			auto placeHorizontalBranch = [&](auto&& self, WbId id, float anchorEdgeX, float centerY, bool goRight) -> void
			{
				auto& n = map.nodes[idToIndex[id]];
				const float w = nodeWidth(id);
				const float h = nodeHeightFor(id);
				const float x = goRight ? anchorEdgeX : (anchorEdgeX - w);
				n.rect = { x, centerY - h * 0.5f, w, h };
				result.visibleNodeIds.push_back(id);

				const auto it = children.find(id);
				if (n.collapsed || it == children.end() || it->second.empty())
				{
					return;
				}
				float totalChildSpan = 0.0f;
				for (std::size_t i = 0; i < it->second.size(); ++i)
				{
					totalChildSpan += subtreeSpan[it->second[i]];
					if (i > 0) totalChildSpan += vGap;
				}
				float curY = centerY - totalChildSpan * 0.5f;
				const float nextEdgeX = goRight ? (x + w + hGap) : (x - hGap);
				for (WbId cid : it->second)
				{
					const float span = subtreeSpan[cid];
					self(self, cid, nextEdgeX, curY + span * 0.5f, goRight);
					addBezierHoriz(id, cid, goRight);
					curY += span + vGap;
				}
			};

			auto placeVerticalBranch = [&](auto&& self, WbId id, float centerX, float topY) -> void
			{
				auto& n = map.nodes[idToIndex[id]];
				const float w = nodeWidth(id);
				const float h = nodeHeightFor(id);
				n.rect = { centerX - w * 0.5f, topY, w, h };
				result.visibleNodeIds.push_back(id);

				const auto it = children.find(id);
				if (n.collapsed || it == children.end() || it->second.empty())
				{
					return;
				}
				float totalChildSpan = 0.0f;
				for (std::size_t i = 0; i < it->second.size(); ++i)
				{
					totalChildSpan += subtreeSpan[it->second[i]];
					if (i > 0) totalChildSpan += hGap;
				}
				float curX = centerX - totalChildSpan * 0.5f;
				const float nextTopY = topY + h + vGap * 2.0f;
				for (WbId cid : it->second)
				{
					const float span = subtreeSpan[cid];
					self(self, cid, curX + span * 0.5f, nextTopY);
					addBezierVert(id, cid);
					curX += span + hGap;
				}
			};

			const float rootW = nodeWidth(map.rootId);
			const float rootH = nodeHeightFor(map.rootId);
			if (map.layout == WbMindMapLayout::TreeRight)
			{
				computeVerticalSpan(computeVerticalSpan, map.rootId);
				placeHorizontalBranch(placeHorizontalBranch, map.rootId, rootCenter.x - rootW * 0.5f, rootCenter.y, true);
			}
			else if (map.layout == WbMindMapLayout::OrgChartDown)
			{
				computeHorizontalSpan(computeHorizontalSpan, map.rootId);
				placeVerticalBranch(placeVerticalBranch, map.rootId, rootCenter.x, rootCenter.y - rootH * 0.5f);
			}
			else // MindMapRadial: balanced left/right split
			{
				auto& root = map.nodes[idToIndex[map.rootId]];
				root.rect = { rootCenter.x - rootW * 0.5f, rootCenter.y - rootH * 0.5f, rootW, rootH };
				result.visibleNodeIds.push_back(map.rootId);

				const auto it = children.find(map.rootId);
				if (!root.collapsed && it != children.end() && !it->second.empty())
				{
					std::vector<WbId> rightChildren;
					std::vector<WbId> leftChildren;
					float rightTotal = 0.0f;
					float leftTotal = 0.0f;
					for (WbId cid : it->second)
					{
						const float span = computeVerticalSpan(computeVerticalSpan, cid);
						if (rightTotal <= leftTotal)
						{
							if (!rightChildren.empty()) rightTotal += vGap;
							rightChildren.push_back(cid);
							rightTotal += span;
						}
						else
						{
							if (!leftChildren.empty()) leftTotal += vGap;
							leftChildren.push_back(cid);
							leftTotal += span;
						}
					}

					float curY = rootCenter.y - rightTotal * 0.5f;
					for (WbId cid : rightChildren)
					{
						const float span = subtreeSpan[cid];
						placeHorizontalBranch(placeHorizontalBranch, cid, root.rect.Right() + hGap, curY + span * 0.5f, true);
						addBezierHoriz(map.rootId, cid, true);
						curY += span + vGap;
					}

					curY = rootCenter.y - leftTotal * 0.5f;
					for (WbId cid : leftChildren)
					{
						const float span = subtreeSpan[cid];
						placeHorizontalBranch(placeHorizontalBranch, cid, root.rect.Left() - hGap, curY + span * 0.5f, false);
						addBezierHoriz(map.rootId, cid, false);
						curY += span + vGap;
					}
				}
			}

			for (WbId id : result.visibleNodeIds)
			{
				result.boundingBox = result.boundingBox.Union(map.nodes[idToIndex[id]].rect);
			}
			return result;
		}
	}
}

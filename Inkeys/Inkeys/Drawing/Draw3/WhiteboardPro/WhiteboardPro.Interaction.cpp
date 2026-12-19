#include "WhiteboardPro.Interaction.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		constexpr float kEpsilon = 1e-5f;
		constexpr float kTwoPiF = static_cast<float>(kWbPi * 2.0);
		constexpr float kHalfPiF = static_cast<float>(kWbPi * 0.5);

		[[nodiscard]] WbVec2 RotateVec(WbVec2 v, float rad) noexcept
		{
			const float c = std::cos(rad);
			const float s = std::sin(rad);
			return { v.x * c - v.y * s, v.x * s + v.y * c };
		}

		[[nodiscard]] float SafeZoom(float zoom) noexcept
		{
			return std::max(zoom, 1e-4f);
		}

		[[nodiscard]] WbTransform MakeTransformForWorldCenter(
			WbVec2 localCenter,
			WbVec2 worldCenter,
			float scaleX,
			float scaleY,
			float rotationRad) noexcept
		{
			const WbVec2 scaled{ localCenter.x * scaleX, localCenter.y * scaleY };
			const WbVec2 rotated = RotateVec(scaled, rotationRad);
			WbTransform t;
			t.scaleX = scaleX;
			t.scaleY = scaleY;
			t.rotationRad = rotationRad;
			t.tx = worldCenter.x - rotated.x;
			t.ty = worldCenter.y - rotated.y;
			return t;
		}

		[[nodiscard]] float PointToBoxDistanceLocal(WbVec2 p, WbRect rect) noexcept
		{
			const WbRect r = rect.Normalized();
			const float dx = std::max({ r.Left() - p.x, 0.0f, p.x - r.Right() });
			const float dy = std::max({ r.Top() - p.y, 0.0f, p.y - r.Bottom() });
			return std::sqrt(dx * dx + dy * dy);
		}

		[[nodiscard]] float PointToRoundRectSignedDistance(WbVec2 p, WbRect rect, float radius) noexcept
		{
			const WbRect r = rect.Normalized();
			const float maxR = std::min(r.width, r.height) * 0.5f;
			const float cr = std::clamp(radius, 0.0f, maxR);
			const float hx = r.width * 0.5f - cr;
			const float hy = r.height * 0.5f - cr;
			const float dx = std::fabs(p.x - r.CenterX()) - hx;
			const float dy = std::fabs(p.y - r.CenterY()) - hy;
			const float ox = std::max(dx, 0.0f);
			const float oy = std::max(dy, 0.0f);
			const float outside = std::sqrt(ox * ox + oy * oy);
			const float inside = std::min(std::max(dx, dy), 0.0f);
			return outside + inside - cr;
		}

		[[nodiscard]] float EstimateEllipseBoundaryDistance(WbVec2 p, WbRect rect) noexcept
		{
			const WbRect r = rect.Normalized();
			const float rx = std::max(r.width * 0.5f, kEpsilon);
			const float ry = std::max(r.height * 0.5f, kEpsilon);
			const float dx = p.x - r.CenterX();
			const float dy = p.y - r.CenterY();
			const float norm = std::sqrt((dx * dx) / (rx * rx) + (dy * dy) / (ry * ry));
			if (norm <= kEpsilon)
			{
				return std::min(rx, ry);
			}
			// Approximate signed distance to ellipse perimeter using gradient normalization.
			const float gx = dx / (rx * rx);
			const float gy = dy / (ry * ry);
			const float gLen = std::sqrt(gx * gx + gy * gy);
			if (gLen <= kEpsilon)
			{
				return std::min(rx, ry);
			}
			const float f = (dx * dx) / (rx * rx) + (dy * dy) / (ry * ry) - 1.0f;
			return std::fabs(f) / (2.0f * gLen);
		}

		[[nodiscard]] bool PointInEllipseExpanded(WbVec2 p, WbRect rect, float tol) noexcept
		{
			const WbRect r = rect.Normalized();
			const float rx = r.width * 0.5f + tol;
			const float ry = r.height * 0.5f + tol;
			if (rx <= kEpsilon || ry <= kEpsilon)
			{
				return false;
			}
			const float nx = (p.x - r.CenterX()) / rx;
			const float ny = (p.y - r.CenterY()) / ry;
			return nx * nx + ny * ny <= 1.0f;
		}

		[[nodiscard]] float ComputeAverageScale(const WbTransform& t) noexcept
		{
			const float sx = std::fabs(t.scaleX);
			const float sy = std::fabs(t.scaleY);
			return std::max(0.5f * (sx + sy), 1e-4f);
		}

		[[nodiscard]] float ComputeLocalTolerance(const WbTransform& t, float worldTol) noexcept
		{
			const float minScale = std::max(std::min(std::fabs(t.scaleX), std::fabs(t.scaleY)), 1e-4f);
			return worldTol / minScale;
		}

		[[nodiscard]] bool IsMindMapNodeVisible(const WbMindMapData& data, WbId nodeId) noexcept
		{
			std::unordered_map<WbId, const WbMindMapNode*> byId;
			byId.reserve(data.nodes.size());
			for (const WbMindMapNode& n : data.nodes)
			{
				byId[n.id] = &n;
			}

			auto it = byId.find(nodeId);
			if (it == byId.end())
			{
				return false;
			}

			std::size_t guard = 0;
			WbId parentId = it->second->parentId;
			while (parentId != kWbInvalidId && guard <= data.nodes.size())
			{
				auto pit = byId.find(parentId);
				if (pit == byId.end())
				{
					break;
				}
				if (pit->second->collapsed)
				{
					return false;
				}
				parentId = pit->second->parentId;
				++guard;
			}
			return true;
		}

		[[nodiscard]] bool IsLineShape(WbShapeKind kind) noexcept
		{
			return kind == WbShapeKind::Line ||
				kind == WbShapeKind::DashedLine ||
				kind == WbShapeKind::Arrow ||
				kind == WbShapeKind::DoubleArrow;
		}

		[[nodiscard]] bool IsPolygonShape(WbShapeKind kind) noexcept
		{
			return kind == WbShapeKind::Triangle ||
				kind == WbShapeKind::RightTriangle ||
				kind == WbShapeKind::IsoscelesTriangle ||
				kind == WbShapeKind::Diamond ||
				kind == WbShapeKind::Parallelogram ||
				kind == WbShapeKind::Trapezoid ||
				kind == WbShapeKind::RegularPolygon ||
				kind == WbShapeKind::Star5;
		}

		[[nodiscard]] bool HitTestPolygonWorld(
			const std::vector<WbVec2>& localVerts,
			const WbTransform& transform,
			WbVec2 worldPoint,
			float worldTol,
			bool hitInterior)
		{
			if (localVerts.size() < 3)
			{
				return false;
			}
			std::vector<WbVec2> worldVerts;
			worldVerts.reserve(localVerts.size());
			for (const WbVec2& v : localVerts)
			{
				worldVerts.push_back(transform.TransformPoint(v));
			}
			if (hitInterior && PointInPolygon(worldPoint, worldVerts))
			{
				return true;
			}
			for (std::size_t i = 0; i < worldVerts.size(); ++i)
			{
				const WbVec2 a = worldVerts[i];
				const WbVec2 b = worldVerts[(i + 1) % worldVerts.size()];
				if (PointToSegmentDistance(worldPoint, a, b) <= worldTol)
				{
					return true;
				}
			}
			return false;
		}

		[[nodiscard]] bool PointInQuad(WbVec2 p, const std::array<WbVec2, 4>& quad) noexcept
		{
			return PointInPolygon(p, quad.data(), quad.size());
		}

		[[nodiscard]] bool ShouldSnapAxis(
			float movingMin,
			float movingCenter,
			float movingMax,
			float spanStart,
			float spanEnd,
			const std::vector<WbRect>& candidates,
			bool verticalGuide,
			float thresholdWorld,
			float& outDelta,
			std::vector<WbSnapGuide>& outGuides)
		{
			const std::array<float, 3> movingAnchors{ movingMin, movingCenter, movingMax };
			float bestAbs = thresholdWorld + 1.0f;
			float bestDelta = 0.0f;
			float bestPos = 0.0f;
			bool found = false;

			for (const WbRect& cand : candidates)
			{
				const WbRect c = cand.Normalized();
				if (c.Empty())
				{
					continue;
				}
				const std::array<float, 3> candAnchors = verticalGuide
					? std::array<float, 3>{ c.Left(), c.CenterX(), c.Right() }
					: std::array<float, 3>{ c.Top(), c.CenterY(), c.Bottom() };

				for (const float ma : movingAnchors)
				{
					for (const float ca : candAnchors)
					{
						const float diff = ca - ma;
						const float ad = std::fabs(diff);
						if (ad <= thresholdWorld && ad < bestAbs)
						{
							bestAbs = ad;
							bestDelta = diff;
							bestPos = ca;
							found = true;
						}
					}
				}
			}

			if (!found)
			{
				return false;
			}

			outDelta = bestDelta;
			float guideStart = spanStart;
			float guideEnd = spanEnd;
			const float matchEps = std::max(0.5f, thresholdWorld * 0.05f);
			for (const WbRect& cand : candidates)
			{
				const WbRect c = cand.Normalized();
				if (c.Empty())
				{
					continue;
				}
				const std::array<float, 3> candAnchors = verticalGuide
					? std::array<float, 3>{ c.Left(), c.CenterX(), c.Right() }
					: std::array<float, 3>{ c.Top(), c.CenterY(), c.Bottom() };

				for (const float ca : candAnchors)
				{
					if (std::fabs(ca - bestPos) <= matchEps)
					{
						const float cs = verticalGuide ? c.Top() : c.Left();
						const float ce = verticalGuide ? c.Bottom() : c.Right();
						guideStart = std::min(guideStart, cs);
						guideEnd = std::max(guideEnd, ce);
						break;
					}
				}
			}

			WbSnapGuide g;
			g.vertical = verticalGuide;
			g.position = bestPos;
			g.spanStart = guideStart;
			g.spanEnd = guideEnd;
			g.isGrid = false;
			outGuides.push_back(g);
			return true;
		}

		[[nodiscard]] bool ObjectContainsWorldRect(const WbObject& obj, WbRect rect) noexcept
		{
			const WbRect r = rect.Normalized();
			return r.ContainsRect(obj.WorldBounds());
		}

		[[nodiscard]] std::vector<WbVec2> StrokeWorldPoints(const WbObject& obj, const WbStrokeData& stroke)
		{
			std::vector<WbVec2> pts;
			pts.reserve(stroke.points.size());
			for (const WbStrokePoint& sp : stroke.points)
			{
				pts.push_back(obj.transform.TransformPoint({ sp.x, sp.y }));
			}
			return pts;
		}
	}

	// ---------------- WbViewport ----------------

	float WbViewport::ClampZoom(float value) noexcept
	{
		if (!std::isfinite(value))
		{
			return 1.0f;
		}
		return std::clamp(value, kMinZoom, kMaxZoom);
	}

	WbVec2 WbViewport::ScreenToWorld(WbVec2 screen) const noexcept
	{
		const double z = static_cast<double>(SafeZoom(zoom));
		return {
			static_cast<float>((static_cast<double>(screen.x) - panX) / z),
			static_cast<float>((static_cast<double>(screen.y) - panY) / z)
		};
	}

	WbVec2 WbViewport::WorldToScreen(WbVec2 world) const noexcept
	{
		const double z = static_cast<double>(SafeZoom(zoom));
		return {
			static_cast<float>(static_cast<double>(world.x) * z + panX),
			static_cast<float>(static_cast<double>(world.y) * z + panY)
		};
	}

	WbRect WbViewport::ScreenRectToWorld(WbRect screenRect) const noexcept
	{
		const WbRect r = screenRect.Normalized();
		const WbVec2 p0 = ScreenToWorld({ r.Left(), r.Top() });
		const WbVec2 p1 = ScreenToWorld({ r.Right(), r.Bottom() });
		return WbRect::FromLTRB(p0.x, p0.y, p1.x, p1.y);
	}

	WbRect WbViewport::WorldRectToScreen(WbRect worldRect) const noexcept
	{
		const WbRect r = worldRect.Normalized();
		const WbVec2 p0 = WorldToScreen({ r.Left(), r.Top() });
		const WbVec2 p1 = WorldToScreen({ r.Right(), r.Bottom() });
		return WbRect::FromLTRB(p0.x, p0.y, p1.x, p1.y);
	}

	void WbViewport::SetZoom(float newZoom) noexcept
	{
		zoom = ClampZoom(newZoom);
	}

	void WbViewport::ZoomAtPoint(WbVec2 screenAnchor, float newZoom) noexcept
	{
		const WbVec2 worldAnchor = ScreenToWorld(screenAnchor);
		const float clamped = ClampZoom(newZoom);
		zoom = clamped;
		panX = static_cast<double>(screenAnchor.x) - static_cast<double>(worldAnchor.x) * static_cast<double>(clamped);
		panY = static_cast<double>(screenAnchor.y) - static_cast<double>(worldAnchor.y) * static_cast<double>(clamped);
	}

	void WbViewport::ZoomBy(WbVec2 screenAnchor, float factor) noexcept
	{
		if (!std::isfinite(factor) || factor <= 0.0f)
		{
			return;
		}
		ZoomAtPoint(screenAnchor, zoom * factor);
	}

	void WbViewport::PanBy(double screenDx, double screenDy) noexcept
	{
		panX += screenDx;
		panY += screenDy;
	}

	void WbViewport::CenterOnWorld(WbVec2 worldCenter, float viewWidth, float viewHeight) noexcept
	{
		const double z = static_cast<double>(SafeZoom(zoom));
		panX = static_cast<double>(viewWidth) * 0.5 - static_cast<double>(worldCenter.x) * z;
		panY = static_cast<double>(viewHeight) * 0.5 - static_cast<double>(worldCenter.y) * z;
	}

	void WbViewport::FitBounds(WbRect worldBounds, float viewWidth, float viewHeight, float paddingPx) noexcept
	{
		const WbRect r = worldBounds.Normalized();
		if (r.Empty() || viewWidth <= 1.0f || viewHeight <= 1.0f)
		{
			Reset100Centered(r.Center(), viewWidth, viewHeight);
			return;
		}
		const float pad = std::max(paddingPx, 0.0f);
		const float availW = std::max(viewWidth - pad * 2.0f, 1.0f);
		const float availH = std::max(viewHeight - pad * 2.0f, 1.0f);
		const float fitZ = std::min(availW / r.width, availH / r.height);
		zoom = ClampZoom(fitZ);
		CenterOnWorld(r.Center(), viewWidth, viewHeight);
	}

	void WbViewport::Reset100(bool resetPan) noexcept
	{
		zoom = 1.0f;
		if (resetPan)
		{
			panX = 0.0;
			panY = 0.0;
		}
	}

	void WbViewport::Reset100Centered(WbVec2 worldCenter, float viewWidth, float viewHeight) noexcept
	{
		zoom = 1.0f;
		CenterOnWorld(worldCenter, viewWidth, viewHeight);
	}

	void WbViewport::SaveToPage(WbPage& page) const noexcept
	{
		page.viewportX = panX;
		page.viewportY = panY;
		page.zoom = zoom;
	}

	void WbViewport::LoadFromPage(const WbPage& page) noexcept
	{
		panX = page.viewportX;
		panY = page.viewportY;
		zoom = ClampZoom(page.zoom);
	}

	// ---------------- WbMultiTouchState ----------------

	bool WbMultiTouchState::PointerDown(std::uint32_t id, WbVec2 screenPos)
	{
		for (WbTouchPoint& tp : contacts_)
		{
			if (tp.id == id)
			{
				tp.screenPos = screenPos;
				RebaselineGesture();
				return contacts_.size() >= 2;
			}
		}
		contacts_.push_back({ id, screenPos });
		RebaselineGesture();
		return contacts_.size() >= 2;
	}

	bool WbMultiTouchState::PointerMove(std::uint32_t id, WbVec2 screenPos, WbViewport& viewport)
	{
		bool found = false;
		for (WbTouchPoint& tp : contacts_)
		{
			if (tp.id == id)
			{
				tp.screenPos = screenPos;
				found = true;
				break;
			}
		}
		if (!found || contacts_.size() < 2)
		{
			return false;
		}

		const WbVec2 p0 = contacts_[0].screenPos;
		const WbVec2 p1 = contacts_[1].screenPos;
		const WbVec2 curMid = (p0 + p1) * 0.5f;
		const float curDist = WbVec2::Distance(p0, p1);

		if (!gestureActive_)
		{
			gestureActive_ = true;
			lastMidpoint_ = curMid;
			lastDistance_ = curDist;
			return true;
		}

		const WbVec2 worldAnchor = viewport.ScreenToWorld(lastMidpoint_);
		float newZoom = viewport.zoom;
		if (lastDistance_ > 4.0f && curDist > 4.0f)
		{
			newZoom = WbViewport::ClampZoom(viewport.zoom * (curDist / lastDistance_));
		}
		viewport.zoom = newZoom;
		viewport.panX = static_cast<double>(curMid.x) - static_cast<double>(worldAnchor.x) * static_cast<double>(newZoom);
		viewport.panY = static_cast<double>(curMid.y) - static_cast<double>(worldAnchor.y) * static_cast<double>(newZoom);

		lastMidpoint_ = curMid;
		lastDistance_ = curDist;
		return true;
	}

	bool WbMultiTouchState::PointerUp(std::uint32_t id)
	{
		const auto it = std::find_if(contacts_.begin(), contacts_.end(), [id](const WbTouchPoint& tp) { return tp.id == id; });
		if (it == contacts_.end())
		{
			return false;
		}
		contacts_.erase(it);
		RebaselineGesture();
		return true;
	}

	void WbMultiTouchState::Reset() noexcept
	{
		contacts_.clear();
		gestureActive_ = false;
		lastMidpoint_ = {};
		lastDistance_ = 0.0f;
	}

	bool WbMultiTouchState::HasContact(std::uint32_t id) const noexcept
	{
		return std::any_of(contacts_.begin(), contacts_.end(), [id](const WbTouchPoint& tp) { return tp.id == id; });
	}

	void WbMultiTouchState::RebaselineGesture() noexcept
	{
		if (contacts_.size() >= 2)
		{
			gestureActive_ = true;
			lastMidpoint_ = (contacts_[0].screenPos + contacts_[1].screenPos) * 0.5f;
			lastDistance_ = WbVec2::Distance(contacts_[0].screenPos, contacts_[1].screenPos);
		}
		else
		{
			gestureActive_ = false;
			lastMidpoint_ = {};
			lastDistance_ = 0.0f;
		}
	}

	// ---------------- Geometry helpers ----------------

	float PointToSegmentDistance(WbVec2 p, WbVec2 a, WbVec2 b) noexcept
	{
		const WbVec2 ab = b - a;
		const float lenSq = ab.LengthSq();
		if (lenSq <= 1e-12f)
		{
			return WbVec2::Distance(p, a);
		}
		const float t = std::clamp(WbVec2::Dot(p - a, ab) / lenSq, 0.0f, 1.0f);
		const WbVec2 proj = a + ab * t;
		return WbVec2::Distance(p, proj);
	}

	bool SegmentsIntersect(WbVec2 a, WbVec2 b, WbVec2 c, WbVec2 d) noexcept
	{
		auto orient = [](WbVec2 p, WbVec2 q, WbVec2 r) noexcept
		{
			return (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
		};
		auto onSegment = [](WbVec2 p, WbVec2 q, WbVec2 r) noexcept
		{
			return q.x >= std::min(p.x, r.x) - kEpsilon && q.x <= std::max(p.x, r.x) + kEpsilon &&
				q.y >= std::min(p.y, r.y) - kEpsilon && q.y <= std::max(p.y, r.y) + kEpsilon;
		};

		const float o1 = orient(a, b, c);
		const float o2 = orient(a, b, d);
		const float o3 = orient(c, d, a);
		const float o4 = orient(c, d, b);

		if (((o1 > kEpsilon && o2 < -kEpsilon) || (o1 < -kEpsilon && o2 > kEpsilon)) &&
			((o3 > kEpsilon && o4 < -kEpsilon) || (o3 < -kEpsilon && o4 > kEpsilon)))
		{
			return true;
		}
		if (std::fabs(o1) <= kEpsilon && onSegment(a, c, b)) return true;
		if (std::fabs(o2) <= kEpsilon && onSegment(a, d, b)) return true;
		if (std::fabs(o3) <= kEpsilon && onSegment(c, a, d)) return true;
		if (std::fabs(o4) <= kEpsilon && onSegment(c, b, d)) return true;
		return false;
	}

	bool PointInPolygon(WbVec2 point, const std::vector<WbVec2>& polygon) noexcept
	{
		return PointInPolygon(point, polygon.data(), polygon.size());
	}

	bool PointInPolygon(WbVec2 point, const WbVec2* vertices, std::size_t count) noexcept
	{
		if (vertices == nullptr || count < 3)
		{
			return false;
		}
		bool inside = false;
		for (std::size_t i = 0, j = count - 1; i < count; j = i++)
		{
			const WbVec2& vi = vertices[i];
			const WbVec2& vj = vertices[j];
			const bool crossesY = (vi.y > point.y) != (vj.y > point.y);
			if (crossesY)
			{
				const float intersectX = (vj.x - vi.x) * (point.y - vi.y) / (vj.y - vi.y) + vi.x;
				if (point.x < intersectX)
				{
					inside = !inside;
				}
			}
		}
		return inside;
	}

	bool RectIntersectsQuad(WbRect rect, const std::array<WbVec2, 4>& quad) noexcept
	{
		const WbRect r = rect.Normalized();
		const std::array<WbVec2, 4> rectCorners{
			WbVec2{ r.Left(), r.Top() },
			WbVec2{ r.Right(), r.Top() },
			WbVec2{ r.Right(), r.Bottom() },
			WbVec2{ r.Left(), r.Bottom() }
		};

		for (const WbVec2& q : quad)
		{
			if (r.Contains(q))
			{
				return true;
			}
		}
		for (const WbVec2& rc : rectCorners)
		{
			if (PointInQuad(rc, quad))
			{
				return true;
			}
		}
		for (std::size_t i = 0; i < 4; ++i)
		{
			const WbVec2 a = rectCorners[i];
			const WbVec2 b = rectCorners[(i + 1) % 4];
			for (std::size_t j = 0; j < 4; ++j)
			{
				const WbVec2 c = quad[j];
				const WbVec2 d = quad[(j + 1) % 4];
				if (SegmentsIntersect(a, b, c, d))
				{
					return true;
				}
			}
		}
		return false;
	}

	bool PolygonIntersectsRect(const std::vector<WbVec2>& polygon, WbRect rect) noexcept
	{
		if (polygon.size() < 3)
		{
			return false;
		}
		const WbRect r = rect.Normalized();
		for (const WbVec2& p : polygon)
		{
			if (r.Contains(p))
			{
				return true;
			}
		}
		const std::array<WbVec2, 4> corners{
			WbVec2{ r.Left(), r.Top() },
			WbVec2{ r.Right(), r.Top() },
			WbVec2{ r.Right(), r.Bottom() },
			WbVec2{ r.Left(), r.Bottom() }
		};
		for (const WbVec2& c : corners)
		{
			if (PointInPolygon(c, polygon))
			{
				return true;
			}
		}
		for (std::size_t i = 0; i < polygon.size(); ++i)
		{
			const WbVec2 a = polygon[i];
			const WbVec2 b = polygon[(i + 1) % polygon.size()];
			for (std::size_t j = 0; j < 4; ++j)
			{
				if (SegmentsIntersect(a, b, corners[j], corners[(j + 1) % 4]))
				{
					return true;
				}
			}
		}
		return false;
	}

	bool PolygonIntersectsObject(const std::vector<WbVec2>& polygon, const WbObject& obj) noexcept
	{
		if (polygon.size() < 3)
		{
			return false;
		}
		if (obj.kind == WbObjectKind::StrokeGroup && !obj.strokes.empty())
		{
			for (const WbStrokeData& stroke : obj.strokes)
			{
				if (stroke.points.empty())
				{
					continue;
				}
				const std::vector<WbVec2> worldPts = StrokeWorldPoints(obj, stroke);
				for (const WbVec2& wp : worldPts)
				{
					if (PointInPolygon(wp, polygon))
					{
						return true;
					}
				}
				for (std::size_t s = 0; s + 1 < worldPts.size(); ++s)
				{
					const WbVec2 p0 = worldPts[s];
					const WbVec2 p1 = worldPts[s + 1];
					for (std::size_t i = 0; i < polygon.size(); ++i)
					{
						if (SegmentsIntersect(p0, p1, polygon[i], polygon[(i + 1) % polygon.size()]))
						{
							return true;
						}
					}
				}
			}
			return false;
		}

		const auto corners = obj.WorldCorners();
		for (const WbVec2& c : corners)
		{
			if (PointInPolygon(c, polygon))
			{
				return true;
			}
		}
		const WbVec2 center = obj.transform.TransformPoint(obj.localBounds.Normalized().Center());
		if (PointInPolygon(center, polygon))
		{
			return true;
		}
		for (const WbVec2& p : polygon)
		{
			if (PointInQuad(p, corners))
			{
				return true;
			}
		}
		for (std::size_t i = 0; i < polygon.size(); ++i)
		{
			const WbVec2 a = polygon[i];
			const WbVec2 b = polygon[(i + 1) % polygon.size()];
			for (std::size_t j = 0; j < 4; ++j)
			{
				if (SegmentsIntersect(a, b, corners[j], corners[(j + 1) % 4]))
				{
					return true;
				}
			}
		}
		return false;
	}

	std::vector<WbVec2> BuildShapeLocalPolygon(const WbShapeData& shape, WbRect localBounds)
	{
		const WbRect r = localBounds.Normalized();
		const float l = r.Left();
		const float t = r.Top();
		const float rt = r.Right();
		const float b = r.Bottom();
		const float cx = r.CenterX();
		const float cy = r.CenterY();
		const float rx = r.width * 0.5f;
		const float ry = r.height * 0.5f;

		std::vector<WbVec2> verts;
		switch (shape.kind)
		{
		case WbShapeKind::Triangle:
		case WbShapeKind::IsoscelesTriangle:
			verts = { { cx, t }, { rt, b }, { l, b } };
			break;
		case WbShapeKind::RightTriangle:
			verts = { { l, t }, { l, b }, { rt, b } };
			break;
		case WbShapeKind::Diamond:
			verts = { { cx, t }, { rt, cy }, { cx, b }, { l, cy } };
			break;
		case WbShapeKind::Parallelogram:
		{
			const float skew = std::clamp(shape.skewRatio, 0.0f, 0.49f) * r.width;
			verts = { { l + skew, t }, { rt, t }, { rt - skew, b }, { l, b } };
			break;
		}
		case WbShapeKind::Trapezoid:
		{
			const float topW = std::clamp(shape.trapezoidTopRatio, 0.05f, 1.0f) * r.width;
			const float inset = (r.width - topW) * 0.5f;
			verts = { { l + inset, t }, { rt - inset, t }, { rt, b }, { l, b } };
			break;
		}
		case WbShapeKind::RegularPolygon:
		{
			const int n = std::clamp(shape.sides, 3, 24);
			verts.reserve(static_cast<std::size_t>(n));
			for (int i = 0; i < n; ++i)
			{
				const float a = -kHalfPiF + kTwoPiF * static_cast<float>(i) / static_cast<float>(n);
				verts.push_back({ cx + std::cos(a) * rx, cy + std::sin(a) * ry });
			}
			break;
		}
		case WbShapeKind::Star5:
		{
			verts.reserve(10);
			for (int i = 0; i < 10; ++i)
			{
				const float a = -kHalfPiF + kTwoPiF * static_cast<float>(i) / 10.0f;
				const float factor = (i % 2 == 0) ? 1.0f : 0.382f;
				verts.push_back({ cx + std::cos(a) * rx * factor, cy + std::sin(a) * ry * factor });
			}
			break;
		}
		default:
			verts = { { l, t }, { rt, t }, { rt, b }, { l, b } };
			break;
		}
		return verts;
	}

	// ---------------- Hit testing ----------------

	bool HitTestObject(
		const WbObject& obj,
		WbVec2 worldPoint,
		float zoom,
		const WbHitTestOptions& options,
		WbId* outMindMapNodeId)
	{
		if (outMindMapNodeId != nullptr)
		{
			*outMindMapNodeId = kWbInvalidId;
		}
		if (obj.hidden && !options.includeHidden)
		{
			return false;
		}
		if (std::fabs(obj.transform.scaleX) <= 1e-6f || std::fabs(obj.transform.scaleY) <= 1e-6f)
		{
			return false;
		}

		const float worldTol = std::max(options.tolerancePx, 0.0f) / SafeZoom(zoom);
		const float avgScale = ComputeAverageScale(obj.transform);
		const float localTol = ComputeLocalTolerance(obj.transform, worldTol);
		const WbVec2 local = obj.transform.InverseTransformPoint(worldPoint);
		const WbRect r = obj.localBounds.Normalized();

		switch (obj.kind)
		{
		case WbObjectKind::StrokeGroup:
		{
			for (const WbStrokeData& stroke : obj.strokes)
			{
				if (stroke.points.empty())
				{
					continue;
				}
				const float hitRadius = std::max(stroke.baseWidth * 0.5f, 0.5f) * avgScale + worldTol;
				if (stroke.points.size() == 1)
				{
					const WbVec2 wp = obj.transform.TransformPoint({ stroke.points[0].x, stroke.points[0].y });
					if (WbVec2::Distance(worldPoint, wp) <= hitRadius)
					{
						return true;
					}
					continue;
				}
				WbVec2 prev = obj.transform.TransformPoint({ stroke.points[0].x, stroke.points[0].y });
				for (std::size_t i = 1; i < stroke.points.size(); ++i)
				{
					const WbVec2 curr = obj.transform.TransformPoint({ stroke.points[i].x, stroke.points[i].y });
					if (PointToSegmentDistance(worldPoint, prev, curr) <= hitRadius)
					{
						return true;
					}
					prev = curr;
				}
			}
			return false;
		}
		case WbObjectKind::Shape:
		{
			const float strokeHalfWorld = std::max(obj.shape.strokeWidth * 0.5f, 0.5f) * avgScale;
			const float edgeTolWorld = strokeHalfWorld + worldTol;
			const bool filled = obj.shape.fillColor.a > 0;
			const bool allowInterior = filled || options.hitHollowShapeInterior;

			if (IsLineShape(obj.shape.kind))
			{
				const WbVec2 a = obj.transform.TransformPoint({ r.Left(), r.Top() });
				const WbVec2 b = obj.transform.TransformPoint({ r.Right(), r.Bottom() });
				return PointToSegmentDistance(worldPoint, a, b) <= edgeTolWorld;
			}
			if (obj.shape.kind == WbShapeKind::Circle || obj.shape.kind == WbShapeKind::Ellipse)
			{
				if (allowInterior)
				{
					return PointInEllipseExpanded(local, r, localTol + obj.shape.strokeWidth * 0.5f);
				}
				return EstimateEllipseBoundaryDistance(local, r) <= (obj.shape.strokeWidth * 0.5f + localTol);
			}
			if (obj.shape.kind == WbShapeKind::RoundRect)
			{
				const float sdf = PointToRoundRectSignedDistance(local, r, obj.shape.cornerRadius);
				const float localEdgeTol = obj.shape.strokeWidth * 0.5f + localTol;
				return allowInterior ? (sdf <= localEdgeTol) : (std::fabs(sdf) <= localEdgeTol);
			}
			if (IsPolygonShape(obj.shape.kind))
			{
				const std::vector<WbVec2> localVerts = BuildShapeLocalPolygon(obj.shape, r);
				return HitTestPolygonWorld(localVerts, obj.transform, worldPoint, edgeTolWorld, allowInterior);
			}
			// Rect, FunctionPlot, and 3D solids.
			if (allowInterior)
			{
				return r.Expand(localTol + obj.shape.strokeWidth * 0.5f).Contains(local);
			}
			const float localEdgeTol = obj.shape.strokeWidth * 0.5f + localTol;
			const bool insideOuter = r.Expand(localEdgeTol).Contains(local);
			const bool insideInner = r.width > localEdgeTol * 2.0f && r.height > localEdgeTol * 2.0f &&
				r.Expand(-localEdgeTol).Contains(local);
			return insideOuter && !insideInner;
		}
		case WbObjectKind::MindMap:
		{
			for (std::size_t i = obj.mindMap.nodes.size(); i > 0; --i)
			{
				const WbMindMapNode& node = obj.mindMap.nodes[i - 1];
				if (!IsMindMapNodeVisible(obj.mindMap, node.id))
				{
					continue;
				}
				if (node.rect.Normalized().Expand(localTol).Contains(local))
				{
					if (outMindMapNodeId != nullptr)
					{
						*outMindMapNodeId = node.id;
					}
					return true;
				}
			}
			return false;
		}
		case WbObjectKind::Mask:
		{
			const WbRect mb = obj.mask.bounds.Empty() ? r : obj.mask.bounds.Normalized();
			if (!mb.Expand(localTol).Contains(local))
			{
				return false;
			}
			const int gw = obj.mask.gridW;
			const int gh = obj.mask.gridH;
			const std::size_t expected = (gw > 0 && gh > 0)
				? static_cast<std::size_t>(gw) * static_cast<std::size_t>(gh)
				: 0u;
			if (expected > 0 && obj.mask.alpha.size() == expected)
			{
				const float u = mb.width > kEpsilon ? (local.x - mb.Left()) / mb.width : 0.0f;
				const float v = mb.height > kEpsilon ? (local.y - mb.Top()) / mb.height : 0.0f;
				const int gx = std::clamp(static_cast<int>(u * static_cast<float>(gw)), 0, gw - 1);
				const int gy = std::clamp(static_cast<int>(v * static_cast<float>(gh)), 0, gh - 1);
				return obj.mask.alpha[static_cast<std::size_t>(gy) * static_cast<std::size_t>(gw) + static_cast<std::size_t>(gx)] > 0;
			}
			return true;
		}
		case WbObjectKind::Image:
		case WbObjectKind::Text:
		case WbObjectKind::StickyNote:
		case WbObjectKind::Group:
		default:
			return PointToBoxDistanceLocal(local, r) <= localTol;
		}
	}

	WbHitResult HitTestPage(
		const WbPage& page,
		WbVec2 worldPoint,
		float zoom,
		const WbHitTestOptions& options)
	{
		std::vector<const WbObject*> sorted;
		sorted.reserve(page.objects.size());
		for (const WbObject& obj : page.objects)
		{
			if (obj.hidden && !options.includeHidden)
			{
				continue;
			}
			sorted.push_back(&obj);
		}
		std::stable_sort(sorted.begin(), sorted.end(), [](const WbObject* a, const WbObject* b)
		{
			return a->zOrder > b->zOrder; // Top-down.
		});

		for (const WbObject* obj : sorted)
		{
			if (obj->locked && !options.includeLocked)
			{
				continue;
			}
			WbId nodeId = kWbInvalidId;
			if (HitTestObject(*obj, worldPoint, zoom, options, &nodeId))
			{
				WbHitResult res;
				res.objectId = obj->id;
				res.mindMapNodeId = nodeId;
				res.hitLocked = obj->locked;
				res.worldPoint = worldPoint;
				return res;
			}
		}
		return {};
	}

	// ---------------- Transform handles ----------------

	std::array<WbHandleInfo, 9> GetTransformHandles(
		const WbOrientedBox& box,
		const WbViewport& viewport,
		float rotateHandleOffsetPx) noexcept
	{
		std::array<WbHandleInfo, 9> handles{};
		const WbRect r = box.localBounds.Normalized();
		const float l = r.Left();
		const float t = r.Top();
		const float rt = r.Right();
		const float b = r.Bottom();
		const float cx = r.CenterX();
		const float cy = r.CenterY();

		const std::array<std::pair<WbHandleKind, WbVec2>, 8> localPts{ {
			{ WbHandleKind::NW, { l, t } },
			{ WbHandleKind::N,  { cx, t } },
			{ WbHandleKind::NE, { rt, t } },
			{ WbHandleKind::E,  { rt, cy } },
			{ WbHandleKind::SE, { rt, b } },
			{ WbHandleKind::S,  { cx, b } },
			{ WbHandleKind::SW, { l, b } },
			{ WbHandleKind::W,  { l, cy } }
		} };

		for (std::size_t i = 0; i < 8; ++i)
		{
			const WbVec2 wp = box.transform.TransformPoint(localPts[i].second);
			handles[i] = { localPts[i].first, wp, viewport.WorldToScreen(wp) };
		}

		// Outward top normal in world space (respecting negative scaleY flipping).
		const WbVec2 nWorld = handles[1].worldPos;
		const WbVec2 sWorld = handles[5].worldPos;
		WbVec2 upDir = (nWorld - sWorld).Normalized();
		if (upDir.LengthSq() <= kEpsilon)
		{
			upDir = RotateVec({ 0.0f, -1.0f }, box.transform.rotationRad);
		}
		const float rotWorldOffset = rotateHandleOffsetPx / SafeZoom(viewport.zoom);
		const WbVec2 rotWorld = nWorld + upDir * rotWorldOffset;
		handles[8] = { WbHandleKind::Rotate, rotWorld, viewport.WorldToScreen(rotWorld) };
		return handles;
	}

	WbHandleKind HitTestTransformHandles(
		const WbOrientedBox& box,
		WbVec2 screenPoint,
		const WbViewport& viewport,
		float handleRadiusPx,
		float rotateHandleOffsetPx) noexcept
	{
		if (!box.valid)
		{
			return WbHandleKind::None;
		}
		const auto handles = GetTransformHandles(box, viewport, rotateHandleOffsetPx);
		const float radiusSq = handleRadiusPx * handleRadiusPx;

		WbHandleKind bestKind = WbHandleKind::None;
		float bestDistSq = radiusSq + 1.0f;
		// Pick the closest handle within radius (preferring Rotate on ties via iteration order starting at 8).
		for (std::size_t k = 0; k < handles.size(); ++k)
		{
			const std::size_t idx = (k == 0) ? 8u : (k - 1u);
			const float dSq = (screenPoint - handles[idx].screenPos).LengthSq();
			if (dSq <= radiusSq && dSq < bestDistSq)
			{
				bestDistSq = dSq;
				bestKind = handles[idx].kind;
			}
		}
		return bestKind;
	}

	// ---------------- Smart snap guides ----------------

	WbSnapResult ComputeSmartSnap(
		WbRect movingBounds,
		const std::vector<WbRect>& candidateBounds,
		float zoom,
		const WbSnapOptions& options)
	{
		WbSnapResult result;
		if (!options.enabled)
		{
			return result;
		}
		const WbRect m = movingBounds.Normalized();
		const float thresholdWorld = std::max(options.thresholdPx, 0.0f) / SafeZoom(zoom);

		if (options.snapToObjects && !candidateBounds.empty())
		{
			result.snappedX = ShouldSnapAxis(
				m.Left(), m.CenterX(), m.Right(),
				m.Top(), m.Bottom(),
				candidateBounds, true, thresholdWorld,
				result.snappedDelta.x, result.guides);

			result.snappedY = ShouldSnapAxis(
				m.Top(), m.CenterY(), m.Bottom(),
				m.Left(), m.Right(),
				candidateBounds, false, thresholdWorld,
				result.snappedDelta.y, result.guides);
		}

		if (options.snapToGrid && options.gridStep > kEpsilon)
		{
			const float step = options.gridStep;
			if (!result.snappedX)
			{
				const float gx = std::round(m.Left() / step) * step;
				const float diffX = gx - m.Left();
				if (std::fabs(diffX) <= thresholdWorld)
				{
					result.snappedX = true;
					result.snappedDelta.x = diffX;
					result.guides.push_back({ true, gx, m.Top() - step, m.Bottom() + step, true });
				}
			}
			if (!result.snappedY)
			{
				const float gy = std::round(m.Top() / step) * step;
				const float diffY = gy - m.Top();
				if (std::fabs(diffY) <= thresholdWorld)
				{
					result.snappedY = true;
					result.snappedDelta.y = diffY;
					result.guides.push_back({ false, gy, m.Left() - step, m.Right() + step, true });
				}
			}
		}

		// Shift guide spans along the orthogonal snapped delta so guides visually align with final box.
		for (WbSnapGuide& g : result.guides)
		{
			if (!g.isGrid)
			{
				if (g.vertical && result.snappedY)
				{
					g.spanStart = std::min(g.spanStart, m.Top() + result.snappedDelta.y);
					g.spanEnd = std::max(g.spanEnd, m.Bottom() + result.snappedDelta.y);
				}
				else if (!g.vertical && result.snappedX)
				{
					g.spanStart = std::min(g.spanStart, m.Left() + result.snappedDelta.x);
					g.spanEnd = std::max(g.spanEnd, m.Right() + result.snappedDelta.x);
				}
			}
		}

		return result;
	}

	// ---------------- WbInteractionController ----------------

	void WbInteractionController::SetTool(WbToolMode mode) noexcept
	{
		if (tool_ != mode)
		{
			tool_ = mode;
			activeSnapGuides_.clear();
		}
	}

	void WbInteractionController::FitAll(
		const WbDocumentStore& store,
		float viewWidth,
		float viewHeight,
		float paddingPx)
	{
		const WbPage* page = store.ActivePage();
		if (page == nullptr)
		{
			viewport_.Reset100(true);
			return;
		}
		WbRect bounds{};
		bool any = false;
		for (const WbObject& obj : page->objects)
		{
			if (obj.hidden)
			{
				continue;
			}
			const WbRect wb = obj.WorldBounds();
			bounds = any ? bounds.Union(wb) : wb;
			any = true;
		}
		if (!any)
		{
			viewport_.Reset100Centered({ 0.0f, 0.0f }, viewWidth, viewHeight);
			return;
		}
		viewport_.FitBounds(bounds, viewWidth, viewHeight, paddingPx);
	}

	bool WbInteractionController::OnTouchDown(std::uint32_t touchId, WbVec2 screenPos)
	{
		return multiTouch_.PointerDown(touchId, screenPos);
	}

	bool WbInteractionController::OnTouchMove(std::uint32_t touchId, WbVec2 screenPos)
	{
		return multiTouch_.PointerMove(touchId, screenPos, viewport_);
	}

	bool WbInteractionController::OnTouchUp(std::uint32_t touchId)
	{
		return multiTouch_.PointerUp(touchId);
	}

	WbInteractionEvent WbInteractionController::OnPointerDown(WbDocumentStore& store, const WbPointerInput& input)
	{
		WbInteractionEvent evt;
		const WbVec2 worldPos = viewport_.ScreenToWorld(input.screenPos);
		evt.worldPos = worldPos;

		PruneMissingSelection(store);

		// Pan override (Pan tool, Space-pan, or middle mouse button).
		if (tool_ == WbToolMode::Pan || spacePanActive_ || input.middleButton)
		{
			ClearDragState();
			dragMode_ = WbDragMode::Pan;
			dragStartScreen_ = input.screenPos;
			lastPanScreen_ = input.screenPos;
			dragStartWorld_ = worldPos;
			evt.handled = true;
			return evt;
		}

		// Freehand lasso selection.
		if (tool_ == WbToolMode::Lasso)
		{
			ClearDragState();
			dragMode_ = WbDragMode::Lasso;
			dragStartScreen_ = input.screenPos;
			dragStartWorld_ = worldPos;
			lassoBaseSelection_ = (input.mods.shift || input.mods.ctrl) ? selectedIds_ : std::vector<WbId>{};
			lassoPolygon_.clear();
			lassoPolygon_.push_back(worldPos);
			evt.handled = true;
			return evt;
		}

		// Non-select tools delegate to drawing / tool subsystems.
		if (tool_ != WbToolMode::Select)
		{
			evt.kind = WbInteractionEventKind::ToolActionRequested;
			evt.handled = false;
			return evt;
		}

		const WbPage* page = store.ActivePage();
		if (page == nullptr)
		{
			return evt;
		}

		// 1. Check transform handles on current selection first (only when unlocked objects exist).
		if (!selectedIds_.empty())
		{
			const WbOrientedBox selBox = GetSelectionOrientedBox(store);
			const auto unlocked = UnlockedSelectedIds(store);
			if (selBox.valid && !unlocked.empty())
			{
				const WbHandleKind hitHandle = HitTestTransformHandles(
					selBox, input.screenPos, viewport_, handleHitRadiusPx_, rotateHandleOffsetPx_);
				if (hitHandle != WbHandleKind::None)
				{
					ClearDragState();
					activeHandle_ = hitHandle;
					dragMode_ = (hitHandle == WbHandleKind::Rotate) ? WbDragMode::Rotate : WbDragMode::Resize;
					dragStartScreen_ = input.screenPos;
					dragStartWorld_ = worldPos;
					initialSelectionBox_ = selBox;
					initialSelectionWorldBounds_ = GetSelectionWorldBounds(store);
					dragInitialSnapshots_.clear();
					for (WbId id : unlocked)
					{
						if (const WbObject* obj = store.GetObjectOnActivePage(id))
						{
							dragInitialSnapshots_.push_back(*obj);
						}
					}
					store.BeginTransaction(dragMode_ == WbDragMode::Rotate ? "Rotate" : "Resize");
					transactionStarted_ = true;
					evt.handled = true;
					return evt;
				}
			}
		}

		// 2. Hit-test objects top-down (include locked so user can select locked objects to unlock).
		WbHitTestOptions hitOpts;
		hitOpts.includeLocked = true;
		hitOpts.includeHidden = false;
		hitOpts.tolerancePx = hitTestTolerancePx_;
		const WbHitResult hit = HitTestPage(*page, worldPos, viewport_.zoom, hitOpts);

		if (hit.Hit())
		{
			const WbObject* hitObj = store.GetObjectOnActivePage(hit.objectId);
			const bool toggleMod = input.mods.shift || input.mods.ctrl;
			const bool wasSelected = IsSelected(hit.objectId);

			// Double-click detection (for inline editing on Text, StickyNote, MindMap).
			const bool isDoubleClick = !toggleMod &&
				IsDoubleClick(input.timeSec, input.screenPos, hit.objectId, hit.mindMapNodeId);
			RecordClick(input.timeSec, input.screenPos, hit.objectId, hit.mindMapNodeId);

			if (toggleMod)
			{
				ToggleSelect(hit.objectId, &store);
				evt.kind = WbInteractionEventKind::SelectionChanged;
				evt.objectId = hit.objectId;
				evt.mindMapNodeId = hit.mindMapNodeId;
				evt.handled = true;
				return evt;
			}

			if (!wasSelected)
			{
				SelectSingle(hit.objectId, &store);
			}

			if (isDoubleClick && hitObj != nullptr &&
				(hitObj->kind == WbObjectKind::Text ||
				 hitObj->kind == WbObjectKind::StickyNote ||
				 hitObj->kind == WbObjectKind::MindMap))
			{
				ClearDragState();
				evt.kind = WbInteractionEventKind::RequestInlineEdit;
				evt.objectId = hit.objectId;
				evt.mindMapNodeId = hit.mindMapNodeId;
				evt.handled = true;
				return evt;
			}

			// Prepare move or infinite-clone spawn on drag threshold.
			ClearDragState();
			pressedObjectId_ = hit.objectId;
			pressedMindMapNodeId_ = hit.mindMapNodeId;
			pressedWasAlreadySelected_ = wasSelected;
			dragStartScreen_ = input.screenPos;
			dragStartWorld_ = worldPos;

			if (hitObj != nullptr && !hitObj->locked)
			{
				dragMode_ = WbDragMode::Move;
				if (hitObj->infiniteClone)
				{
					// Defer spawning until pointer moves past dragThresholdPx so simple click selects template.
					pendingInfiniteCloneSourceId_ = hitObj->id;
				}
				else
				{
					const auto unlocked = UnlockedSelectedIds(store);
					BeginMoveSnapshots(store, unlocked);
				}
			}

			evt.kind = wasSelected ? WbInteractionEventKind::None : WbInteractionEventKind::SelectionChanged;
			evt.objectId = hit.objectId;
			evt.mindMapNodeId = hit.mindMapNodeId;
			evt.handled = true;
			return evt;
		}

		// 3. Empty canvas click: start marquee box selection.
		hasLastClick_ = false;
		ClearDragState();
		dragMode_ = WbDragMode::Marquee;
		dragStartScreen_ = input.screenPos;
		dragStartWorld_ = worldPos;
		marqueeWorldRect_ = { worldPos.x, worldPos.y, 0.0f, 0.0f };
		if (input.mods.shift || input.mods.ctrl)
		{
			marqueeBaseSelection_ = selectedIds_;
		}
		else
		{
			marqueeBaseSelection_.clear();
			if (!selectedIds_.empty())
			{
				ClearSelection();
				evt.kind = WbInteractionEventKind::SelectionChanged;
			}
		}
		evt.handled = true;
		return evt;
	}

	WbInteractionEvent WbInteractionController::OnPointerMove(WbDocumentStore& store, const WbPointerInput& input)
	{
		WbInteractionEvent evt;
		const WbVec2 worldPos = viewport_.ScreenToWorld(input.screenPos);
		evt.worldPos = worldPos;

		if (dragMode_ == WbDragMode::None)
		{
			return evt;
		}

		if (dragMode_ == WbDragMode::Pan)
		{
			const double dx = static_cast<double>(input.screenPos.x - lastPanScreen_.x);
			const double dy = static_cast<double>(input.screenPos.y - lastPanScreen_.y);
			lastPanScreen_ = input.screenPos;
			viewport_.PanBy(dx, dy);
			evt.kind = WbInteractionEventKind::ViewportChanged;
			evt.handled = true;
			return evt;
		}

		const float moveDistPx = WbVec2::Distance(input.screenPos, dragStartScreen_);
		if (!dragThresholdPassed_ && moveDistPx >= dragThresholdPx_)
		{
			dragThresholdPassed_ = true;
		}

		if (dragMode_ == WbDragMode::Marquee)
		{
			marqueeWorldRect_ = WbRect::FromLTRB(dragStartWorld_.x, dragStartWorld_.y, worldPos.x, worldPos.y);
			evt.handled = true;
			return evt;
		}

		if (dragMode_ == WbDragMode::Lasso)
		{
			const float minStep = 3.0f / SafeZoom(viewport_.zoom);
			if (lassoPolygon_.empty() || WbVec2::Distance(lassoPolygon_.back(), worldPos) >= minStep)
			{
				lassoPolygon_.push_back(worldPos);
			}
			evt.handled = true;
			return evt;
		}

		if (dragMode_ == WbDragMode::Move)
		{
			if (!dragThresholdPassed_)
			{
				evt.handled = true;
				return evt;
			}

			// Spawn concrete non-infinite copy lazily on first drag exceeding threshold.
			if (pendingInfiniteCloneSourceId_ != kWbInvalidId)
			{
				const WbId templateId = pendingInfiniteCloneSourceId_;
				pendingInfiniteCloneSourceId_ = kWbInvalidId;
				store.BeginTransaction("Infinite Clone");
				transactionStarted_ = true;
				const WbId cloneId = store.SpawnInfiniteClone(templateId, { 0.0f, 0.0f }, false);
				if (cloneId == kWbInvalidId)
				{
					store.CancelTransaction();
					transactionStarted_ = false;
					ClearDragState();
					return evt;
				}
				selectedIds_ = { cloneId };
				BeginMoveSnapshots(store, { cloneId });
				dragModified_ = true;
				UpdateMoveDrag(store, worldPos, input.mods.alt);
				evt.kind = WbInteractionEventKind::InfiniteCloneSpawned;
				evt.objectId = cloneId;
				evt.handled = true;
				return evt;
			}

			if (!transactionStarted_ && !dragInitialSnapshots_.empty())
			{
				store.BeginTransaction("Move");
				transactionStarted_ = true;
			}
			if (!dragInitialSnapshots_.empty())
			{
				UpdateMoveDrag(store, worldPos, input.mods.alt);
				dragModified_ = true;
				evt.kind = WbInteractionEventKind::ObjectsChanged;
				evt.handled = true;
			}
			return evt;
		}

		if (dragMode_ == WbDragMode::Resize)
		{
			if (!dragInitialSnapshots_.empty())
			{
				UpdateResizeDrag(store, worldPos, input.mods);
				dragModified_ = true;
				evt.kind = WbInteractionEventKind::ObjectsChanged;
				evt.handled = true;
			}
			return evt;
		}

		if (dragMode_ == WbDragMode::Rotate)
		{
			if (!dragInitialSnapshots_.empty())
			{
				UpdateRotateDrag(store, worldPos, input.mods);
				dragModified_ = true;
				evt.kind = WbInteractionEventKind::ObjectsChanged;
				evt.handled = true;
			}
			return evt;
		}

		return evt;
	}

	WbInteractionEvent WbInteractionController::OnPointerUp(WbDocumentStore& store, const WbPointerInput& input)
	{
		WbInteractionEvent evt;
		const WbVec2 worldPos = viewport_.ScreenToWorld(input.screenPos);
		evt.worldPos = worldPos;

		if (dragMode_ == WbDragMode::None)
		{
			return evt;
		}

		const WbDragMode finishedMode = dragMode_;
		if (finishedMode == WbDragMode::Marquee)
		{
			marqueeWorldRect_ = WbRect::FromLTRB(dragStartWorld_.x, dragStartWorld_.y, worldPos.x, worldPos.y);
			if (dragThresholdPassed_)
			{
				CommitMarqueeSelection(store, input.mods);
			}
			evt.kind = WbInteractionEventKind::SelectionChanged;
			evt.handled = true;
			ClearDragState();
			return evt;
		}

		if (finishedMode == WbDragMode::Lasso)
		{
			if (lassoPolygon_.size() >= 3)
			{
				CommitLassoSelection(store, input.mods);
				evt.kind = WbInteractionEventKind::SelectionChanged;
			}
			evt.handled = true;
			ClearDragState();
			return evt;
		}

		if (finishedMode == WbDragMode::Pan)
		{
			evt.kind = WbInteractionEventKind::ViewportChanged;
			evt.handled = true;
			ClearDragState();
			return evt;
		}

		// Move / Resize / Rotate completion.
		if (transactionStarted_)
		{
			if (dragModified_)
			{
				store.CommitTransaction();
				evt.kind = WbInteractionEventKind::ObjectsChanged;
			}
			else
			{
				store.CancelTransaction();
			}
		}
		evt.handled = true;
		ClearDragState();
		return evt;
	}

	void WbInteractionController::CancelActiveGesture(WbDocumentStore& store)
	{
		if (transactionStarted_)
		{
			store.CancelTransaction();
		}
		ClearDragState();
	}

	// ---------------- Selection API ----------------

	bool WbInteractionController::IsSelected(WbId id) const noexcept
	{
		return std::find(selectedIds_.begin(), selectedIds_.end(), id) != selectedIds_.end();
	}

	bool WbInteractionController::SelectionContainsLocked(const WbDocumentStore& store) const
	{
		for (WbId id : selectedIds_)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id); obj != nullptr && obj->locked)
			{
				return true;
			}
		}
		return false;
	}

	bool WbInteractionController::SelectionIsSingleInfiniteClone(const WbDocumentStore& store) const
	{
		if (selectedIds_.size() != 1)
		{
			return false;
		}
		const WbObject* obj = store.GetObjectOnActivePage(selectedIds_[0]);
		return obj != nullptr && obj->infiniteClone;
	}

	bool WbInteractionController::SelectionIsGrouped(const WbDocumentStore& store) const
	{
		for (WbId id : selectedIds_)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id); obj != nullptr && obj->groupId != kWbInvalidId)
			{
				return true;
			}
		}
		return false;
	}

	void WbInteractionController::SelectSingle(WbId id, const WbDocumentStore* store)
	{
		selectedIds_.clear();
		if (id != kWbInvalidId)
		{
			selectedIds_.push_back(id);
			if (store != nullptr && expandGroupsOnSelect_)
			{
				ExpandSelectionWithGroups(selectedIds_, *store);
			}
		}
	}

	void WbInteractionController::ToggleSelect(WbId id, const WbDocumentStore* store)
	{
		if (id == kWbInvalidId)
		{
			return;
		}
		std::vector<WbId> target{ id };
		if (store != nullptr && expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(target, *store);
		}
		const bool alreadySelected = IsSelected(id);
		if (alreadySelected)
		{
			for (WbId tid : target)
			{
				selectedIds_.erase(std::remove(selectedIds_.begin(), selectedIds_.end(), tid), selectedIds_.end());
			}
		}
		else
		{
			for (WbId tid : target)
			{
				selectedIds_.push_back(tid);
			}
			DeduplicateIds(selectedIds_);
		}
	}

	void WbInteractionController::AddToSelection(WbId id, const WbDocumentStore* store)
	{
		if (id == kWbInvalidId)
		{
			return;
		}
		selectedIds_.push_back(id);
		if (store != nullptr && expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(selectedIds_, *store);
		}
		DeduplicateIds(selectedIds_);
	}

	void WbInteractionController::RemoveFromSelection(WbId id, const WbDocumentStore* store)
	{
		std::vector<WbId> target{ id };
		if (store != nullptr && expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(target, *store);
		}
		for (WbId tid : target)
		{
			selectedIds_.erase(std::remove(selectedIds_.begin(), selectedIds_.end(), tid), selectedIds_.end());
		}
	}

	void WbInteractionController::SetSelection(std::vector<WbId> ids, const WbDocumentStore* store)
	{
		selectedIds_ = std::move(ids);
		if (store != nullptr && expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(selectedIds_, *store);
		}
		DeduplicateIds(selectedIds_);
	}

	void WbInteractionController::SelectAll(const WbDocumentStore& store, bool includeLocked)
	{
		selectedIds_.clear();
		const WbPage* page = store.ActivePage();
		if (page == nullptr)
		{
			return;
		}
		for (const WbObject& obj : page->objects)
		{
			if (obj.hidden)
			{
				continue;
			}
			if (obj.locked && !includeLocked)
			{
				continue;
			}
			selectedIds_.push_back(obj.id);
		}
	}

	void WbInteractionController::ClearSelection() noexcept
	{
		selectedIds_.clear();
	}

	void WbInteractionController::PruneMissingSelection(const WbDocumentStore& store)
	{
		selectedIds_.erase(
			std::remove_if(selectedIds_.begin(), selectedIds_.end(), [&store](WbId id)
			{
				const WbObject* obj = store.GetObjectOnActivePage(id);
				return obj == nullptr || obj->hidden;
			}),
			selectedIds_.end());
	}

	WbRect WbInteractionController::GetSelectionWorldBounds(const WbDocumentStore& store) const
	{
		WbRect bounds{};
		bool any = false;
		for (WbId id : selectedIds_)
		{
			const WbObject* obj = store.GetObjectOnActivePage(id);
			if (obj == nullptr || obj->hidden)
			{
				continue;
			}
			const WbRect wb = obj->WorldBounds();
			bounds = any ? bounds.Union(wb) : wb;
			any = true;
		}
		return bounds;
	}

	WbOrientedBox WbInteractionController::GetSelectionOrientedBox(const WbDocumentStore& store) const
	{
		WbOrientedBox box;
		std::vector<const WbObject*> objs;
		objs.reserve(selectedIds_.size());
		for (WbId id : selectedIds_)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id); obj != nullptr && !obj->hidden)
			{
				objs.push_back(obj);
			}
		}
		if (objs.empty())
		{
			return box;
		}
		if (objs.size() == 1)
		{
			box.localBounds = objs[0]->localBounds.Normalized();
			box.transform = objs[0]->transform;
			box.corners = objs[0]->WorldCorners();
			box.valid = true;
			return box;
		}

		WbRect unionRect = objs[0]->WorldBounds();
		for (std::size_t i = 1; i < objs.size(); ++i)
		{
			unionRect = unionRect.Union(objs[i]->WorldBounds());
		}
		box.localBounds = unionRect;
		box.transform = WbTransform::Identity();
		box.corners = {
			WbVec2{ unionRect.Left(), unionRect.Top() },
			WbVec2{ unionRect.Right(), unionRect.Top() },
			WbVec2{ unionRect.Right(), unionRect.Bottom() },
			WbVec2{ unionRect.Left(), unionRect.Bottom() }
		};
		box.valid = true;
		return box;
	}

	std::array<WbHandleInfo, 9> WbInteractionController::GetActiveHandles(const WbDocumentStore& store) const
	{
		const WbOrientedBox box = GetSelectionOrientedBox(store);
		if (!box.valid)
		{
			return {};
		}
		return GetTransformHandles(box, viewport_, rotateHandleOffsetPx_);
	}

	// ---------------- Clipboard & object actions ----------------

	std::size_t WbInteractionController::CopySelection(const WbDocumentStore& store)
	{
		clipboard_.clear();
		pasteCount_ = 0;
		for (WbId id : selectedIds_)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id); obj != nullptr && !obj->hidden)
			{
				clipboard_.push_back(*obj);
			}
		}
		return clipboard_.size();
	}

	std::size_t WbInteractionController::CutSelection(WbDocumentStore& store)
	{
		const std::size_t copied = CopySelection(store);
		if (copied > 0)
		{
			DeleteSelection(store);
		}
		return copied;
	}

	std::vector<WbId> WbInteractionController::PasteClipboard(WbDocumentStore& store, WbVec2 offsetStep)
	{
		std::vector<WbId> pastedIds;
		if (clipboard_.empty() || store.ActivePage() == nullptr)
		{
			return pastedIds;
		}
		++pasteCount_;
		const WbVec2 offset = offsetStep * static_cast<float>(pasteCount_);

		std::unordered_map<WbId, WbId> groupRemap;
		store.BeginTransaction("Paste");
		for (const WbObject& src : clipboard_)
		{
			WbObject copy = src;
			copy.id = store.AllocateId();
			copy.infiniteClone = false;
			copy.locked = false;
			copy.hidden = false;
			copy.transform.tx += offset.x;
			copy.transform.ty += offset.y;
			if (copy.groupId != kWbInvalidId)
			{
				auto it = groupRemap.find(copy.groupId);
				if (it == groupRemap.end())
				{
					const WbId newGroup = store.AllocateId();
					groupRemap.emplace(copy.groupId, newGroup);
					copy.groupId = newGroup;
				}
				else
				{
					copy.groupId = it->second;
				}
			}
			const WbId added = store.AddObject(std::move(copy), false);
			if (added != kWbInvalidId)
			{
				pastedIds.push_back(added);
			}
		}
		if (!pastedIds.empty())
		{
			store.CommitTransaction();
			selectedIds_ = pastedIds;
		}
		else
		{
			store.CancelTransaction();
		}
		return pastedIds;
	}

	std::vector<WbId> WbInteractionController::DuplicateSelection(WbDocumentStore& store, WbVec2 offset)
	{
		PruneMissingSelection(store);
		if (selectedIds_.empty())
		{
			return {};
		}
		const std::vector<WbId> cloned = store.CloneObjects(selectedIds_, offset, true, true);
		if (!cloned.empty())
		{
			selectedIds_ = cloned;
		}
		return cloned;
	}

	bool WbInteractionController::DeleteSelection(WbDocumentStore& store)
	{
		const std::vector<WbId> unlocked = UnlockedSelectedIds(store);
		if (unlocked.empty())
		{
			return false;
		}
		const bool removed = store.RemoveObjects(unlocked, true);
		if (removed)
		{
			PruneMissingSelection(store);
		}
		return removed;
	}

	bool WbInteractionController::NudgeSelection(WbDocumentStore& store, WbVec2 deltaWorld)
	{
		if (deltaWorld.LengthSq() <= 0.0f)
		{
			return false;
		}
		const std::vector<WbId> unlocked = UnlockedSelectedIds(store);
		if (unlocked.empty())
		{
			return false;
		}
		std::vector<WbObject> updated;
		updated.reserve(unlocked.size());
		for (WbId id : unlocked)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id))
			{
				WbObject copy = *obj;
				copy.transform.tx += deltaWorld.x;
				copy.transform.ty += deltaWorld.y;
				updated.push_back(std::move(copy));
			}
		}
		return !updated.empty() && store.ReplaceObjects(updated, true);
	}

	bool WbInteractionController::NudgeByArrowKey(WbDocumentStore& store, int dxSign, int dySign, bool shiftHeld)
	{
		const float step = shiftHeld ? 10.0f : 1.0f;
		const float dx = static_cast<float>(std::clamp(dxSign, -1, 1)) * step;
		const float dy = static_cast<float>(std::clamp(dySign, -1, 1)) * step;
		return NudgeSelection(store, { dx, dy });
	}

	bool WbInteractionController::SetSelectionZOrder(WbDocumentStore& store, WbZOrderOp op)
	{
		PruneMissingSelection(store);
		return !selectedIds_.empty() && store.SetZOrder(selectedIds_, op, true);
	}

	WbId WbInteractionController::GroupSelection(WbDocumentStore& store)
	{
		PruneMissingSelection(store);
		if (selectedIds_.size() < 2)
		{
			return kWbInvalidId;
		}
		return store.GroupObjects(selectedIds_, true);
	}

	bool WbInteractionController::UngroupSelection(WbDocumentStore& store)
	{
		PruneMissingSelection(store);
		return !selectedIds_.empty() && store.UngroupObjects(selectedIds_, true);
	}

	bool WbInteractionController::SetSelectionLocked(WbDocumentStore& store, bool locked)
	{
		PruneMissingSelection(store);
		return !selectedIds_.empty() && store.SetLocked(selectedIds_, locked, true);
	}

	bool WbInteractionController::SetSelectionHidden(WbDocumentStore& store, bool hidden)
	{
		PruneMissingSelection(store);
		const bool ok = !selectedIds_.empty() && store.SetHidden(selectedIds_, hidden, true);
		if (ok && hidden)
		{
			PruneMissingSelection(store);
		}
		return ok;
	}

	bool WbInteractionController::ToggleSelectionInfiniteClone(WbDocumentStore& store)
	{
		PruneMissingSelection(store);
		if (selectedIds_.empty())
		{
			return false;
		}
		bool allEnabled = true;
		for (WbId id : selectedIds_)
		{
			const WbObject* obj = store.GetObjectOnActivePage(id);
			if (obj != nullptr && !obj->infiniteClone)
			{
				allEnabled = false;
				break;
			}
		}
		return store.SetInfiniteClone(selectedIds_, !allEnabled, true);
	}

	bool WbInteractionController::AlignSelection(WbDocumentStore& store, WbAlignOp op)
	{
		PruneMissingSelection(store);
		return selectedIds_.size() >= 2 && store.AlignObjects(selectedIds_, op, true);
	}

	bool WbInteractionController::DistributeSelection(WbDocumentStore& store, WbDistributeAxis axis)
	{
		PruneMissingSelection(store);
		return selectedIds_.size() >= 3 && store.DistributeObjects(selectedIds_, axis, true);
	}

	// ---------------- Internal state helpers ----------------

	void WbInteractionController::ExpandSelectionWithGroups(std::vector<WbId>& ids, const WbDocumentStore& store) const
	{
		const std::size_t activeIdx = store.ActivePageIndex();
		std::unordered_set<WbId> groupIds;
		for (WbId id : ids)
		{
			const WbObject* obj = store.GetObjectOnActivePage(id);
			if (obj != nullptr && obj->groupId != kWbInvalidId)
			{
				groupIds.insert(obj->groupId);
			}
		}
		for (WbId gid : groupIds)
		{
			const std::vector<WbId> members = store.GetGroupMemberIds(gid, activeIdx);
			for (WbId mid : members)
			{
				const WbObject* obj = store.GetObjectOnActivePage(mid);
				if (obj != nullptr && !obj->hidden)
				{
					ids.push_back(mid);
				}
			}
		}
		DeduplicateIds(ids);
	}

	void WbInteractionController::DeduplicateIds(std::vector<WbId>& ids) const
	{
		std::unordered_set<WbId> seen;
		std::vector<WbId> out;
		out.reserve(ids.size());
		for (WbId id : ids)
		{
			if (id != kWbInvalidId && seen.insert(id).second)
			{
				out.push_back(id);
			}
		}
		ids = std::move(out);
	}

	std::vector<WbId> WbInteractionController::UnlockedSelectedIds(const WbDocumentStore& store) const
	{
		std::vector<WbId> out;
		out.reserve(selectedIds_.size());
		for (WbId id : selectedIds_)
		{
			const WbObject* obj = store.GetObjectOnActivePage(id);
			if (obj != nullptr && !obj->hidden && !obj->locked)
			{
				out.push_back(id);
			}
		}
		return out;
	}

	void WbInteractionController::BeginMoveSnapshots(const WbDocumentStore& store, const std::vector<WbId>& ids)
	{
		dragInitialSnapshots_.clear();
		snapCandidateBounds_.clear();
		activeSnapGuides_.clear();
		initialSelectionWorldBounds_ = {};
		bool anyBounds = false;
		std::unordered_set<WbId> movingSet(ids.begin(), ids.end());

		for (WbId id : ids)
		{
			if (const WbObject* obj = store.GetObjectOnActivePage(id))
			{
				dragInitialSnapshots_.push_back(*obj);
				const WbRect wb = obj->WorldBounds();
				initialSelectionWorldBounds_ = anyBounds ? initialSelectionWorldBounds_.Union(wb) : wb;
				anyBounds = true;
			}
		}

		if (const WbPage* page = store.ActivePage())
		{
			for (const WbObject& obj : page->objects)
			{
				if (obj.hidden || movingSet.find(obj.id) != movingSet.end())
				{
					continue;
				}
				snapCandidateBounds_.push_back(obj.WorldBounds());
			}
		}
	}

	void WbInteractionController::UpdateMoveDrag(WbDocumentStore& store, WbVec2 pointerWorld, bool disableSnap)
	{
		WbVec2 delta = pointerWorld - dragStartWorld_;
		activeSnapGuides_.clear();

		if (snapOptions_.enabled && !disableSnap)
		{
			const WbRect movedBox{
				initialSelectionWorldBounds_.x + delta.x,
				initialSelectionWorldBounds_.y + delta.y,
				initialSelectionWorldBounds_.width,
				initialSelectionWorldBounds_.height
			};
			const WbSnapResult snap = ComputeSmartSnap(movedBox, snapCandidateBounds_, viewport_.zoom, snapOptions_);
			delta += snap.snappedDelta;
			activeSnapGuides_ = snap.guides;
		}

		std::vector<WbObject> updated;
		updated.reserve(dragInitialSnapshots_.size());
		for (const WbObject& initObj : dragInitialSnapshots_)
		{
			WbObject copy = initObj;
			copy.transform.tx += delta.x;
			copy.transform.ty += delta.y;
			updated.push_back(std::move(copy));
		}
		store.ReplaceObjects(updated, false);
	}

	void WbInteractionController::UpdateResizeDrag(
		WbDocumentStore& store,
		WbVec2 pointerWorld,
		const WbPointerModifiers& mods)
	{
		const bool hasL = activeHandle_ == WbHandleKind::NW || activeHandle_ == WbHandleKind::W || activeHandle_ == WbHandleKind::SW;
		const bool hasR = activeHandle_ == WbHandleKind::NE || activeHandle_ == WbHandleKind::E || activeHandle_ == WbHandleKind::SE;
		const bool hasT = activeHandle_ == WbHandleKind::NW || activeHandle_ == WbHandleKind::N || activeHandle_ == WbHandleKind::NE;
		const bool hasB = activeHandle_ == WbHandleKind::SW || activeHandle_ == WbHandleKind::S || activeHandle_ == WbHandleKind::SE;
		if (!hasL && !hasR && !hasT && !hasB)
		{
			return;
		}

		const bool single = dragInitialSnapshots_.size() == 1;
		const float rot = single ? dragInitialSnapshots_[0].transform.rotationRad : 0.0f;
		const WbVec2 ux{ std::cos(rot), std::sin(rot) };
		const WbVec2 uy{ -std::sin(rot), std::cos(rot) };

		const WbRect initLocal = single ? dragInitialSnapshots_[0].localBounds.Normalized() : initialSelectionWorldBounds_.Normalized();
		const WbTransform initFrameT = single ? dragInitialSnapshots_[0].transform : WbTransform::Identity();
		const float initScaleX = single ? initFrameT.scaleX : 1.0f;
		const float initScaleY = single ? initFrameT.scaleY : 1.0f;
		const float signX = initScaleX < 0.0f ? -1.0f : 1.0f;
		const float signY = initScaleY < 0.0f ? -1.0f : 1.0f;

		const float initW = std::fabs(initLocal.width * initScaleX);
		const float initH = std::fabs(initLocal.height * initScaleY);
		const float halfW = initW * 0.5f;
		const float halfH = initH * 0.5f;
		const WbVec2 initWorldCenter = initFrameT.TransformPoint(initLocal.Center());

		const WbVec2 deltaWorld = pointerWorld - dragStartWorld_;
		const float dlx = WbVec2::Dot(deltaWorld, ux);
		const float dly = WbVec2::Dot(deltaWorld, uy);

		float left = -halfW;
		float right = halfW;
		float top = -halfH;
		float bottom = halfH;

		if (mods.alt)
		{
			if (hasR) { right = std::max(halfW + dlx, kMinResizeSizeWorld * 0.5f); left = -right; }
			else if (hasL) { left = std::min(-halfW + dlx, -kMinResizeSizeWorld * 0.5f); right = -left; }

			if (hasB) { bottom = std::max(halfH + dly, kMinResizeSizeWorld * 0.5f); top = -bottom; }
			else if (hasT) { top = std::min(-halfH + dly, -kMinResizeSizeWorld * 0.5f); bottom = -top; }
		}
		else
		{
			if (hasR) { right = std::max(halfW + dlx, left + kMinResizeSizeWorld); }
			else if (hasL) { left = std::min(-halfW + dlx, right - kMinResizeSizeWorld); }

			if (hasB) { bottom = std::max(halfH + dly, top + kMinResizeSizeWorld); }
			else if (hasT) { top = std::min(-halfH + dly, bottom - kMinResizeSizeWorld); }
		}

		// Shift: preserve aspect ratio.
		if (mods.shift && initW > kEpsilon && initH > kEpsilon)
		{
			const float aspect = initW / initH;
			float newW = right - left;
			float newH = bottom - top;
			const bool isCorner = (hasL || hasR) && (hasT || hasB);

			if (isCorner)
			{
				const float rx = newW / initW;
				const float ry = newH / initH;
				float factor = (std::fabs(rx - 1.0f) >= std::fabs(ry - 1.0f)) ? rx : ry;
				const float minFactor = std::max(kMinResizeSizeWorld / initW, kMinResizeSizeWorld / initH);
				factor = std::max(factor, minFactor);
				newW = initW * factor;
				newH = initH * factor;
			}
			else if (hasL || hasR)
			{
				newW = std::max(newW, kMinResizeSizeWorld);
				newH = newW / aspect;
				if (newH < kMinResizeSizeWorld)
				{
					newH = kMinResizeSizeWorld;
					newW = newH * aspect;
				}
			}
			else
			{
				newH = std::max(newH, kMinResizeSizeWorld);
				newW = newH * aspect;
				if (newW < kMinResizeSizeWorld)
				{
					newW = kMinResizeSizeWorld;
					newH = newW / aspect;
				}
			}

			if (mods.alt || !isCorner)
			{
				if (mods.alt || (!hasL && !hasR))
				{
					left = -newW * 0.5f;
					right = newW * 0.5f;
				}
				else if (hasR)
				{
					right = left + newW;
				}
				else if (hasL)
				{
					left = right - newW;
				}

				if (mods.alt || (!hasT && !hasB))
				{
					top = -newH * 0.5f;
					bottom = newH * 0.5f;
				}
				else if (hasB)
				{
					bottom = top + newH;
				}
				else if (hasT)
				{
					top = bottom - newH;
				}
			}
			else
			{
				if (hasR) { right = left + newW; }
				else if (hasL) { left = right - newW; }
				if (hasB) { bottom = top + newH; }
				else if (hasT) { top = bottom - newH; }
			}
		}

		const float newW = std::max(right - left, kMinResizeSizeWorld);
		const float newH = std::max(bottom - top, kMinResizeSizeWorld);

		if (single)
		{
			const WbObject& initObj = dragInitialSnapshots_[0];
			const WbVec2 localOffset{ (left + right) * 0.5f, (top + bottom) * 0.5f };
			const WbVec2 newWorldCenter = initWorldCenter + ux * localOffset.x + uy * localOffset.y;
			const float newScaleX = initLocal.width > kEpsilon ? (signX * newW / initLocal.width) : initObj.transform.scaleX;
			const float newScaleY = initLocal.height > kEpsilon ? (signY * newH / initLocal.height) : initObj.transform.scaleY;

			WbObject updated = initObj;
			updated.transform = MakeTransformForWorldCenter(initLocal.Center(), newWorldCenter, newScaleX, newScaleY, rot);
			store.ReplaceObject(updated, false);
			return;
		}

		// Multi-object proportional resize across the initial selection AABB.
		const WbRect oldBox = initialSelectionWorldBounds_.Normalized();
		const WbRect newBox{
			initWorldCenter.x + left,
			initWorldCenter.y + top,
			newW,
			newH
		};
		const float ratioX = oldBox.width > kEpsilon ? (newBox.width / oldBox.width) : 1.0f;
		const float ratioY = oldBox.height > kEpsilon ? (newBox.height / oldBox.height) : 1.0f;

		std::vector<WbObject> updated;
		updated.reserve(dragInitialSnapshots_.size());
		for (const WbObject& initObj : dragInitialSnapshots_)
		{
			const WbRect lb = initObj.localBounds.Normalized();
			const WbVec2 objCenter = initObj.transform.TransformPoint(lb.Center());
			const WbVec2 newObjCenter{
				newBox.Left() + (objCenter.x - oldBox.Left()) * ratioX,
				newBox.Top() + (objCenter.y - oldBox.Top()) * ratioY
			};
			const float r = initObj.transform.rotationRad;
			const float c = std::cos(r);
			const float s = std::sin(r);
			const float sxFactor = std::hypot(c * ratioX, s * ratioY);
			const float syFactor = std::hypot(-s * ratioX, c * ratioY);
			const float newScaleX = initObj.transform.scaleX * sxFactor;
			const float newScaleY = initObj.transform.scaleY * syFactor;

			WbObject copy = initObj;
			copy.transform = MakeTransformForWorldCenter(lb.Center(), newObjCenter, newScaleX, newScaleY, r);
			updated.push_back(std::move(copy));
		}
		store.ReplaceObjects(updated, false);
	}

	void WbInteractionController::UpdateRotateDrag(
		WbDocumentStore& store,
		WbVec2 pointerWorld,
		const WbPointerModifiers& mods)
	{
		const WbVec2 pivot = initialSelectionBox_.transform.TransformPoint(initialSelectionBox_.localBounds.Normalized().Center());
		const float startAngle = std::atan2(dragStartWorld_.y - pivot.y, dragStartWorld_.x - pivot.x);
		const float curAngle = std::atan2(pointerWorld.y - pivot.y, pointerWorld.x - pivot.x);
		float deltaAngle = curAngle - startAngle;

		const bool single = dragInitialSnapshots_.size() == 1;
		if (mods.shift)
		{
			if (single)
			{
				const float initRot = dragInitialSnapshots_[0].transform.rotationRad;
				const float snapped = std::round((initRot + deltaAngle) / kRotationSnapRadians) * kRotationSnapRadians;
				deltaAngle = snapped - initRot;
			}
			else
			{
				deltaAngle = std::round(deltaAngle / kRotationSnapRadians) * kRotationSnapRadians;
			}
		}

		std::vector<WbObject> updated;
		updated.reserve(dragInitialSnapshots_.size());
		for (const WbObject& initObj : dragInitialSnapshots_)
		{
			const WbRect lb = initObj.localBounds.Normalized();
			const WbVec2 objCenter = initObj.transform.TransformPoint(lb.Center());
			const WbVec2 rel = objCenter - pivot;
			const WbVec2 rotatedCenter = pivot + RotateVec(rel, deltaAngle);
			const float newRot = initObj.transform.rotationRad + deltaAngle;

			WbObject copy = initObj;
			copy.transform = MakeTransformForWorldCenter(
				lb.Center(), rotatedCenter, initObj.transform.scaleX, initObj.transform.scaleY, newRot);
			updated.push_back(std::move(copy));
		}
		store.ReplaceObjects(updated, false);
	}

	void WbInteractionController::CommitMarqueeSelection(WbDocumentStore& store, const WbPointerModifiers& mods)
	{
		const WbPage* page = store.ActivePage();
		if (page == nullptr)
		{
			return;
		}
		std::vector<WbId> matched;
		for (const WbObject& obj : page->objects)
		{
			if (obj.hidden || obj.locked)
			{
				continue;
			}
			const bool hit = (marqueeMode_ == WbMarqueeMode::Enclose)
				? ObjectContainsWorldRect(obj, marqueeWorldRect_)
				: RectIntersectsQuad(marqueeWorldRect_, obj.WorldCorners());
			if (hit)
			{
				matched.push_back(obj.id);
			}
		}

		if (mods.shift || mods.ctrl)
		{
			selectedIds_ = marqueeBaseSelection_;
			for (WbId id : matched)
			{
				selectedIds_.push_back(id);
			}
		}
		else
		{
			selectedIds_ = std::move(matched);
		}
		if (expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(selectedIds_, store);
		}
		DeduplicateIds(selectedIds_);
	}

	void WbInteractionController::CommitLassoSelection(WbDocumentStore& store, const WbPointerModifiers& mods)
	{
		const WbPage* page = store.ActivePage();
		if (page == nullptr || lassoPolygon_.size() < 3)
		{
			return;
		}
		std::vector<WbId> matched;
		for (const WbObject& obj : page->objects)
		{
			if (obj.hidden || obj.locked)
			{
				continue;
			}
			if (PolygonIntersectsObject(lassoPolygon_, obj))
			{
				matched.push_back(obj.id);
			}
		}

		if (mods.shift || mods.ctrl)
		{
			selectedIds_ = lassoBaseSelection_;
			for (WbId id : matched)
			{
				selectedIds_.push_back(id);
			}
		}
		else
		{
			selectedIds_ = std::move(matched);
		}
		if (expandGroupsOnSelect_)
		{
			ExpandSelectionWithGroups(selectedIds_, store);
		}
		DeduplicateIds(selectedIds_);
	}

	void WbInteractionController::ClearDragState() noexcept
	{
		dragMode_ = WbDragMode::None;
		activeHandle_ = WbHandleKind::None;
		dragThresholdPassed_ = false;
		transactionStarted_ = false;
		dragModified_ = false;
		pendingInfiniteCloneSourceId_ = kWbInvalidId;
		pressedObjectId_ = kWbInvalidId;
		pressedMindMapNodeId_ = kWbInvalidId;
		pressedWasAlreadySelected_ = false;
		initialSelectionBox_ = {};
		initialSelectionWorldBounds_ = {};
		dragInitialSnapshots_.clear();
		snapCandidateBounds_.clear();
		activeSnapGuides_.clear();
		marqueeWorldRect_ = {};
		marqueeBaseSelection_.clear();
		lassoPolygon_.clear();
		lassoBaseSelection_.clear();
	}

	void WbInteractionController::RecordClick(
		double timeSec,
		WbVec2 screenPos,
		WbId objectId,
		WbId mindMapNodeId) noexcept
	{
		hasLastClick_ = true;
		lastClickTimeSec_ = timeSec;
		lastClickScreenPos_ = screenPos;
		lastClickObjectId_ = objectId;
		lastClickMindMapNodeId_ = mindMapNodeId;
	}

	bool WbInteractionController::IsDoubleClick(
		double timeSec,
		WbVec2 screenPos,
		WbId objectId,
		WbId mindMapNodeId) const noexcept
	{
		if (!hasLastClick_ || objectId == kWbInvalidId)
		{
			return false;
		}
		if (objectId != lastClickObjectId_ || mindMapNodeId != lastClickMindMapNodeId_)
		{
			return false;
		}
		const double dt = timeSec - lastClickTimeSec_;
		if (dt < 0.0 || dt > kDefaultDoubleClickTimeSec)
		{
			return false;
		}
		return WbVec2::Distance(screenPos, lastClickScreenPos_) <= kDefaultDoubleClickDistPx;
	}
}

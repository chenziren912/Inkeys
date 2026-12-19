#include "WhiteboardPro.SubjectTools.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <map>
#include <sstream>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		constexpr float kPiF = static_cast<float>(kWbPi);
		constexpr float kTwoPiF = static_cast<float>(kWbPi * 2.0);
		constexpr float kRadToDeg = 180.0f / kPiF;
		constexpr float kDegToRad = kPiF / 180.0f;
		constexpr float kInvSqrt3 = 0.57735026918962576f;

		[[nodiscard]] float ClampF(float v, float lo, float hi) noexcept
		{
			return std::clamp(v, lo, hi);
		}

		[[nodiscard]] float NormalizeDegrees360(float deg) noexcept
		{
			float out = std::fmod(deg, 360.0f);
			if (out < 0.0f) out += 360.0f;
			if (out >= 360.0f) out = 0.0f;
			return out;
		}

		[[nodiscard]] WbVec2 RotateVec(const WbVec2& v, float angleRad) noexcept
		{
			const float c = std::cos(angleRad);
			const float s = std::sin(angleRad);
			return { v.x * c - v.y * s, v.x * s + v.y * c };
		}

		[[nodiscard]] WbEdgeSnapResult ProjectOntoSegment(
			const WbVec2& p,
			const WbVec2& a,
			const WbVec2& b,
			const WbVec2& outwardNormal,
			int edgeIndex,
			bool clampToSegment) noexcept
		{
			const WbVec2 ab = b - a;
			const float lenSq = ab.LengthSq();
			if (lenSq <= 1e-8f)
			{
				return {};
			}
			float t = WbVec2::Dot(p - a, ab) / lenSq;
			if (clampToSegment)
			{
				t = ClampF(t, 0.0f, 1.0f);
			}
			const WbVec2 proj = a + ab * t;
			WbEdgeSnapResult res;
			res.snapped = true;
			res.point = proj;
			res.tangent = ab.Normalized();
			res.normal = outwardNormal.Normalized();
			res.distance = WbVec2::Distance(p, proj);
			res.edgeIndex = edgeIndex;
			return res;
		}

		[[nodiscard]] std::string FormatCompactDouble(double v)
		{
			if (std::fabs(v) < 1e-9) v = 0.0;
			std::ostringstream oss;
			oss << std::setprecision(3) << std::defaultfloat << v;
			return oss.str();
		}

		[[nodiscard]] std::pair<float, float> LocalTriangleLegs(WbSetSquareKind kind, float legLengthPx) noexcept
		{
			const float clamped = ClampF(legLengthPx, 100.0f, 1200.0f);
			if (kind == WbSetSquareKind::Deg30_60_90)
			{
				return { clamped, clamped * kInvSqrt3 };
			}
			return { clamped, clamped };
		}

		void AddUnitEdge(std::vector<std::array<int, 2>>& edges, int a, int b)
		{
			edges.push_back({ a, b });
		}

		[[nodiscard]] std::pair<int, int> CanonicalEdgeKey(int a, int b) noexcept
		{
			return a < b ? std::pair<int, int>{ a, b } : std::pair<int, int>{ b, a };
		}

		void EnsureOutwardFaces(WbSolidMesh3D& mesh)
		{
			if (mesh.vertices.empty() || mesh.faces.empty())
			{
				return;
			}
			WbVec3 centroid{};
			for (const auto& v : mesh.vertices)
			{
				centroid = centroid + v;
			}
			centroid = centroid * (1.0f / static_cast<float>(mesh.vertices.size()));

			for (auto& face : mesh.faces)
			{
				if (face.size() < 3) continue;
				const WbVec3& v0 = mesh.vertices[static_cast<std::size_t>(face[0])];
				const WbVec3& v1 = mesh.vertices[static_cast<std::size_t>(face[1])];
				const WbVec3& v2 = mesh.vertices[static_cast<std::size_t>(face[2])];
				WbVec3 fc{};
				for (int idx : face)
				{
					fc = fc + mesh.vertices[static_cast<std::size_t>(idx)];
				}
				fc = fc * (1.0f / static_cast<float>(face.size()));
				const WbVec3 n = WbVec3::Cross(v1 - v0, v2 - v0);
				if (WbVec3::Dot(n, fc - centroid) < 0.0f)
				{
					std::reverse(face.begin(), face.end());
				}
			}
		}

		void BuildUniqueEdgesFromFaces(WbSolidMesh3D& mesh)
		{
			std::map<std::pair<int, int>, bool> seen;
			mesh.edges.clear();
			for (const auto& face : mesh.faces)
			{
				const std::size_t count = face.size();
				for (std::size_t i = 0; i < count; ++i)
				{
					const int a = face[i];
					const int b = face[(i + 1) % count];
					const auto key = CanonicalEdgeKey(a, b);
					if (seen.emplace(key, true).second)
					{
						mesh.edges.push_back({ a, b });
					}
				}
			}
		}

		void DouglasPeuckerRecurse(
			const std::vector<WbVec2>& pts,
			std::size_t start,
			std::size_t end,
			float epsilon,
			std::vector<std::uint8_t>& keep)
		{
			if (end <= start + 1)
			{
				return;
			}
			float maxDist = -1.0f;
			std::size_t splitIdx = start;
			for (std::size_t i = start + 1; i < end; ++i)
			{
				const float d = ComputePointToSegmentDistance(pts[i], pts[start], pts[end]);
				if (d > maxDist)
				{
					maxDist = d;
					splitIdx = i;
				}
			}
			if (maxDist > epsilon)
			{
				keep[splitIdx] = 1;
				DouglasPeuckerRecurse(pts, start, splitIdx, epsilon, keep);
				DouglasPeuckerRecurse(pts, splitIdx, end, epsilon, keep);
			}
		}

		[[nodiscard]] float PolylineLength(const std::vector<WbVec2>& pts) noexcept
		{
			float total = 0.0f;
			for (std::size_t i = 1; i < pts.size(); ++i)
			{
				total += WbVec2::Distance(pts[i - 1], pts[i]);
			}
			return total;
		}

		[[nodiscard]] WbRect ComputePointBounds(const std::vector<WbVec2>& pts) noexcept
		{
			if (pts.empty()) return {};
			float minX = pts[0].x;
			float maxX = pts[0].x;
			float minY = pts[0].y;
			float maxY = pts[0].y;
			for (std::size_t i = 1; i < pts.size(); ++i)
			{
				minX = (std::min)(minX, pts[i].x);
				maxX = (std::max)(maxX, pts[i].x);
				minY = (std::min)(minY, pts[i].y);
				maxY = (std::max)(maxY, pts[i].y);
			}
			return { minX, minY, maxX - minX, maxY - minY };
		}

		[[nodiscard]] std::vector<WbVec2> ResampleClosedPolyline(const std::vector<WbVec2>& pts, std::size_t targetCount)
		{
			std::vector<WbVec2> closed = pts;
			if (closed.size() >= 2 && WbVec2::Distance(closed.front(), closed.back()) > 1e-3f)
			{
				closed.push_back(closed.front());
			}
			const float totalLen = PolylineLength(closed);
			std::vector<WbVec2> out;
			if (closed.size() < 2 || totalLen <= 1e-5f || targetCount == 0)
			{
				return out;
			}
			out.reserve(targetCount);
			const float step = totalLen / static_cast<float>(targetCount);
			float accum = 0.0f;
			std::size_t seg = 0;
			out.push_back(closed[0]);
			for (std::size_t i = 1; i < targetCount; ++i)
			{
				const float targetDist = step * static_cast<float>(i);
				while (seg + 1 < closed.size())
				{
					const float segLen = WbVec2::Distance(closed[seg], closed[seg + 1]);
					if (accum + segLen >= targetDist || seg + 2 >= closed.size())
					{
						const float t = segLen > 1e-6f ? ClampF((targetDist - accum) / segLen, 0.0f, 1.0f) : 0.0f;
						out.push_back(closed[seg] + (closed[seg + 1] - closed[seg]) * t);
						break;
					}
					accum += segLen;
					++seg;
				}
			}
			return out;
		}

		[[nodiscard]] float AverageDistanceToPolygon(const std::vector<WbVec2>& samples, const std::vector<WbVec2>& poly) noexcept
		{
			if (samples.empty() || poly.size() < 2) return 1e6f;
			float sum = 0.0f;
			for (const auto& s : samples)
			{
				float best = std::numeric_limits<float>::max();
				for (std::size_t i = 0; i < poly.size(); ++i)
				{
					const float d = ComputePointToSegmentDistance(s, poly[i], poly[(i + 1) % poly.size()]);
					if (d < best) best = d;
				}
				sum += best;
			}
			return sum / static_cast<float>(samples.size());
		}

		[[nodiscard]] float AngleBetweenUnitVecsDeg(const WbVec2& a, const WbVec2& b) noexcept
		{
			const float d = ClampF(WbVec2::Dot(a, b), -1.0f, 1.0f);
			return std::acos(d) * kRadToDeg;
		}

		[[nodiscard]] std::vector<WbVec2> ExtractClosedCorners(const std::vector<WbVec2>& pts, float epsilon)
		{
			if (pts.size() < 4) return {};
			// Rotate starting point to the point farthest from the centroid so DP never splits awkwardly on a straight side.
			WbVec2 mean{};
			for (const auto& p : pts) mean += p;
			mean = mean * (1.0f / static_cast<float>(pts.size()));
			std::size_t startIdx = 0;
			float maxR = -1.0f;
			for (std::size_t i = 0; i < pts.size(); ++i)
			{
				const float r = (pts[i] - mean).LengthSq();
				if (r > maxR)
				{
					maxR = r;
					startIdx = i;
				}
			}
			std::vector<WbVec2> rotated;
			rotated.reserve(pts.size() + 1);
			for (std::size_t i = 0; i < pts.size(); ++i)
			{
				rotated.push_back(pts[(startIdx + i) % pts.size()]);
			}
			rotated.push_back(rotated.front());

			std::vector<WbVec2> simp = DouglasPeuckerSimplify(rotated, epsilon);
			if (simp.size() >= 2 && WbVec2::Distance(simp.front(), simp.back()) <= epsilon * 1.2f)
			{
				simp.pop_back();
			}

			// Iteratively remove vertices whose exterior turn angle is shallow (< 28 deg) or too close together.
			bool changed = true;
			while (changed && simp.size() > 3)
			{
				changed = false;
				const std::size_t n = simp.size();
				for (std::size_t i = 0; i < n; ++i)
				{
					const WbVec2 prev = simp[(i + n - 1) % n];
					const WbVec2 curr = simp[i];
					const WbVec2 next = simp[(i + 1) % n];
					const WbVec2 d1 = (curr - prev).Normalized();
					const WbVec2 d2 = (next - curr).Normalized();
					const float turnDeg = AngleBetweenUnitVecsDeg(d1, d2);
					if (turnDeg < 28.0f || WbVec2::Distance(prev, curr) < epsilon * 1.15f)
					{
						simp.erase(simp.begin() + static_cast<std::ptrdiff_t>(i));
						changed = true;
						break;
					}
				}
			}
			return simp;
		}
	}

	// ============================================================
	// Ruler
	// ============================================================
	WbVec2 WbRuler::Direction() const noexcept
	{
		return { std::cos(angleRad), std::sin(angleRad) };
	}

	WbVec2 WbRuler::Normal() const noexcept
	{
		return { -std::sin(angleRad), std::cos(angleRad) };
	}

	WbVec2 WbRuler::LocalToWorld(const WbVec2& local) const noexcept
	{
		return origin + RotateVec(local, angleRad);
	}

	WbVec2 WbRuler::WorldToLocal(const WbVec2& world) const noexcept
	{
		return RotateVec(world - origin, -angleRad);
	}

	std::array<WbVec2, 4> WbRuler::Corners() const noexcept
	{
		return {
			LocalToWorld({ 0.0f, 0.0f }),
			LocalToWorld({ lengthPx, 0.0f }),
			LocalToWorld({ lengthPx, thicknessPx }),
			LocalToWorld({ 0.0f, thicknessPx })
		};
	}

	WbVec2 WbRuler::Center() const noexcept
	{
		return LocalToWorld({ lengthPx * 0.5f, thicknessPx * 0.5f });
	}

	bool WbRuler::ContainsPoint(const WbVec2& worldPt) const noexcept
	{
		const WbVec2 local = WorldToLocal(worldPt);
		return local.x >= 0.0f && local.x <= lengthPx &&
			local.y >= 0.0f && local.y <= thicknessPx;
	}

	void WbRuler::MoveBy(const WbVec2& delta) noexcept
	{
		origin += delta;
	}

	void WbRuler::RotateAroundOrigin(float deltaRad) noexcept
	{
		angleRad += deltaRad;
	}

	void WbRuler::RotateAroundCenter(float deltaRad) noexcept
	{
		const WbVec2 c = Center();
		angleRad += deltaRad;
		const WbVec2 half = RotateVec({ lengthPx * 0.5f, thicknessPx * 0.5f }, angleRad);
		origin = c - half;
	}

	void WbRuler::SetLength(float newLengthPx) noexcept
	{
		lengthPx = ClampF(newLengthPx, 120.0f, 2400.0f);
	}

	void WbRuler::SetScale(float newPixelsPerCm) noexcept
	{
		pixelsPerCm = ClampF(newPixelsPerCm, 10.0f, 200.0f);
	}

	std::vector<WbTickMark> WbRuler::GenerateTicks(bool bothEdges) const
	{
		std::vector<WbTickMark> ticks;
		const float pxPerCm = ClampF(pixelsPerCm, 10.0f, 200.0f);
		const float mmStep = pxPerCm * 0.1f;
		const int maxMm = static_cast<int>(std::floor(lengthPx / mmStep + 1e-4f));
		ticks.reserve(static_cast<std::size_t>(maxMm + 1) * (bothEdges ? 2u : 1u));

		for (int mm = 0; mm <= maxMm; ++mm)
		{
			const float x = static_cast<float>(mm) * mmStep;
			const bool isMajor = (mm % 10) == 0;
			const bool isMedium = !isMajor && (mm % 5) == 0;
			const float len = isMajor ? 22.0f : (isMedium ? 14.0f : 8.0f);

			WbTickMark top;
			top.a = LocalToWorld({ x, 0.0f });
			top.b = LocalToWorld({ x, len });
			top.major = isMajor;
			top.medium = isMedium;
			if (isMajor)
			{
				top.label = std::to_string(mm / 10);
			}
			ticks.push_back(std::move(top));

			if (bothEdges)
			{
				WbTickMark bot;
				bot.a = LocalToWorld({ x, thicknessPx });
				bot.b = LocalToWorld({ x, thicknessPx - len * 0.75f });
				bot.major = isMajor;
				bot.medium = isMedium;
				ticks.push_back(std::move(bot));
			}
		}
		return ticks;
	}

	WbEdgeSnapResult WbRuler::SnapPointToEdge(
		const WbVec2& worldPt,
		float snapDistancePx,
		bool clampToLength) const noexcept
	{
		const auto corners = Corners();
		const WbVec2 n = Normal();
		const WbEdgeSnapResult top = ProjectOntoSegment(worldPt, corners[0], corners[1], -n, 0, clampToLength);
		const WbEdgeSnapResult bot = ProjectOntoSegment(worldPt, corners[3], corners[2], n, 1, clampToLength);

		const WbEdgeSnapResult& best = (top.distance <= bot.distance) ? top : bot;
		if (!best.snapped || best.distance > snapDistancePx)
		{
			return {};
		}
		return best;
	}

	// ============================================================
	// SetSquare
	// ============================================================
	WbVec2 WbSetSquare::LocalToWorld(const WbVec2& local) const noexcept
	{
		return origin + RotateVec(local, angleRad);
	}

	WbVec2 WbSetSquare::WorldToLocal(const WbVec2& world) const noexcept
	{
		return RotateVec(world - origin, -angleRad);
	}

	std::array<WbVec2, 3> WbSetSquare::Vertices() const noexcept
	{
		const auto [legX, legY] = LocalTriangleLegs(kind, legLengthPx);
		return {
			LocalToWorld({ 0.0f, 0.0f }),
			LocalToWorld({ legX, 0.0f }),
			LocalToWorld({ 0.0f, -legY })
		};
	}

	std::array<WbVec2, 3> WbSetSquare::InnerCutoutVertices() const noexcept
	{
		const auto [legX, legY] = LocalTriangleLegs(kind, legLengthPx);
		const float hyp = std::hypot(legX, legY);
		const float maxMargin = (legX * legY) / (legX + legY + hyp) * 0.65f;
		const float m = ClampF(cutoutMarginPx, 4.0f, maxMargin);
		// Exact incircle-offset vertices for uniform border width m.
		const float x0 = m;
		const float y0 = -m;
		const float x1 = legX - m * (legX + hyp) / legY;
		const float y1 = -m;
		const float x2 = m;
		const float y2 = -(legY - m * (legY + hyp) / legX);
		return {
			LocalToWorld({ x0, y0 }),
			LocalToWorld({ (std::max)(x0 + 4.0f, x1), y1 }),
			LocalToWorld({ x2, (std::min)(y0 - 4.0f, y2) })
		};
	}

	std::array<float, 3> WbSetSquare::AngleDegreesAtVertices() const noexcept
	{
		if (kind == WbSetSquareKind::Deg30_60_90)
		{
			return { 90.0f, 30.0f, 60.0f };
		}
		return { 90.0f, 45.0f, 45.0f };
	}

	WbVec2 WbSetSquare::Center() const noexcept
	{
		const auto v = Vertices();
		return (v[0] + v[1] + v[2]) * (1.0f / 3.0f);
	}

	bool WbSetSquare::ContainsPoint(const WbVec2& worldPt) const noexcept
	{
		const auto v = Vertices();
		const float d0 = WbVec2::Cross(v[1] - v[0], worldPt - v[0]);
		const float d1 = WbVec2::Cross(v[2] - v[1], worldPt - v[1]);
		const float d2 = WbVec2::Cross(v[0] - v[2], worldPt - v[2]);
		const bool hasNeg = (d0 < -1e-4f) || (d1 < -1e-4f) || (d2 < -1e-4f);
		const bool hasPos = (d0 > 1e-4f) || (d1 > 1e-4f) || (d2 > 1e-4f);
		return !(hasNeg && hasPos);
	}

	void WbSetSquare::MoveBy(const WbVec2& delta) noexcept
	{
		origin += delta;
	}

	void WbSetSquare::RotateAroundCenter(float deltaRad) noexcept
	{
		const WbVec2 c = Center();
		const auto [legX, legY] = LocalTriangleLegs(kind, legLengthPx);
		angleRad += deltaRad;
		const WbVec2 localCentroid{ legX / 3.0f, -legY / 3.0f };
		origin = c - RotateVec(localCentroid, angleRad);
	}

	void WbSetSquare::SetLegLength(float newLegLengthPx) noexcept
	{
		legLengthPx = ClampF(newLegLengthPx, 100.0f, 1200.0f);
	}

	void WbSetSquare::ToggleKind() noexcept
	{
		kind = (kind == WbSetSquareKind::Deg45_45_90)
			? WbSetSquareKind::Deg30_60_90
			: WbSetSquareKind::Deg45_45_90;
	}

	std::vector<WbTickMark> WbSetSquare::GenerateTicks() const
	{
		std::vector<WbTickMark> ticks;
		const auto [legX, legY] = LocalTriangleLegs(kind, legLengthPx);
		const float pxPerCm = ClampF(pixelsPerCm, 10.0f, 200.0f);
		const float mmStep = pxPerCm * 0.1f;

		const int maxMmX = static_cast<int>(std::floor(legX / mmStep + 1e-4f));
		for (int mm = 0; mm <= maxMmX; ++mm)
		{
			const float x = static_cast<float>(mm) * mmStep;
			const bool isMajor = (mm % 10) == 0;
			const bool isMedium = !isMajor && (mm % 5) == 0;
			const float len = isMajor ? 16.0f : (isMedium ? 10.0f : 6.0f);
			WbTickMark t;
			t.a = LocalToWorld({ x, 0.0f });
			t.b = LocalToWorld({ x, -len });
			t.major = isMajor;
			t.medium = isMedium;
			if (isMajor && mm > 0) t.label = std::to_string(mm / 10);
			ticks.push_back(std::move(t));
		}

		const int maxMmY = static_cast<int>(std::floor(legY / mmStep + 1e-4f));
		for (int mm = 1; mm <= maxMmY; ++mm)
		{
			const float y = -static_cast<float>(mm) * mmStep;
			const bool isMajor = (mm % 10) == 0;
			const bool isMedium = !isMajor && (mm % 5) == 0;
			const float len = isMajor ? 16.0f : (isMedium ? 10.0f : 6.0f);
			WbTickMark t;
			t.a = LocalToWorld({ 0.0f, y });
			t.b = LocalToWorld({ len, y });
			t.major = isMajor;
			t.medium = isMedium;
			if (isMajor) t.label = std::to_string(mm / 10);
			ticks.push_back(std::move(t));
		}
		return ticks;
	}

	WbEdgeSnapResult WbSetSquare::SnapPointToEdge(
		const WbVec2& worldPt,
		float snapDistancePx) const noexcept
	{
		const auto v = Vertices();
		const WbVec2 c = (v[0] + v[1] + v[2]) * (1.0f / 3.0f);
		WbEdgeSnapResult best;
		best.distance = std::numeric_limits<float>::max();

		for (int i = 0; i < 3; ++i)
		{
			const WbVec2 a = v[static_cast<std::size_t>(i)];
			const WbVec2 b = v[static_cast<std::size_t>((i + 1) % 3)];
			const WbVec2 dir = (b - a).Normalized();
			WbVec2 normal{ -dir.y, dir.x };
			const WbVec2 mid = (a + b) * 0.5f;
			if (WbVec2::Dot(normal, mid - c) < 0.0f)
			{
				normal = -normal;
			}
			const WbEdgeSnapResult cand = ProjectOntoSegment(worldPt, a, b, normal, i, true);
			if (cand.snapped && cand.distance < best.distance)
			{
				best = cand;
			}
		}

		if (!best.snapped || best.distance > snapDistancePx)
		{
			return {};
		}
		return best;
	}

	// ============================================================
	// Protractor
	// ============================================================
	WbVec2 WbProtractor::LocalToWorld(const WbVec2& local) const noexcept
	{
		return center + RotateVec(local, angleRad);
	}

	WbVec2 WbProtractor::WorldToLocal(const WbVec2& world) const noexcept
	{
		return RotateVec(world - center, -angleRad);
	}

	std::pair<WbVec2, WbVec2> WbProtractor::BaselineEndpoints() const noexcept
	{
		return { LocalToWorld({ -radiusPx, 0.0f }), LocalToWorld({ radiusPx, 0.0f }) };
	}

	std::vector<WbVec2> WbProtractor::ArcPoints(int segments) const
	{
		const int count = std::clamp(segments, 12, 360);
		std::vector<WbVec2> pts;
		pts.reserve(static_cast<std::size_t>(count + 1));
		for (int i = 0; i <= count; ++i)
		{
			const float theta = kPiF * static_cast<float>(i) / static_cast<float>(count);
			pts.push_back(LocalToWorld({ std::cos(theta) * radiusPx, -std::sin(theta) * radiusPx }));
		}
		return pts;
	}

	std::vector<WbTickMark> WbProtractor::GenerateDegreeTicks() const
	{
		std::vector<WbTickMark> ticks;
		ticks.reserve(181);
		for (int deg = 0; deg <= 180; ++deg)
		{
			const float rad = static_cast<float>(deg) * kDegToRad;
			const WbVec2 dir{ std::cos(rad), -std::sin(rad) };
			const bool isMajor = (deg % 10) == 0;
			const bool isMedium = !isMajor && (deg % 5) == 0;
			const float tickLen = isMajor ? 18.0f : (isMedium ? 12.0f : 7.0f);

			WbTickMark t;
			t.a = LocalToWorld(dir * radiusPx);
			t.b = LocalToWorld(dir * (radiusPx - tickLen));
			t.major = isMajor;
			t.medium = isMedium;
			if (isMajor)
			{
				t.label = std::to_string(deg);
			}
			ticks.push_back(std::move(t));
		}
		return ticks;
	}

	bool WbProtractor::ContainsPoint(const WbVec2& worldPt) const noexcept
	{
		const WbVec2 local = WorldToLocal(worldPt);
		if (local.y > 12.0f) return false;
		return local.Length() <= radiusPx + 4.0f;
	}

	void WbProtractor::MoveBy(const WbVec2& delta) noexcept
	{
		center += delta;
	}

	void WbProtractor::RotateBy(float deltaRad) noexcept
	{
		angleRad += deltaRad;
	}

	void WbProtractor::SetRadius(float newRadiusPx) noexcept
	{
		radiusPx = ClampF(newRadiusPx, 60.0f, 800.0f);
	}

	void WbProtractor::SetRayAToWorldPoint(const WbVec2& worldPt) noexcept
	{
		const WbVec2 local = WorldToLocal(worldPt);
		if (local.LengthSq() > 1e-6f)
		{
			rayAngleADeg = NormalizeDegrees360(std::atan2(-local.y, local.x) * kRadToDeg);
		}
	}

	void WbProtractor::SetRayBToWorldPoint(const WbVec2& worldPt) noexcept
	{
		const WbVec2 local = WorldToLocal(worldPt);
		if (local.LengthSq() > 1e-6f)
		{
			rayAngleBDeg = NormalizeDegrees360(std::atan2(-local.y, local.x) * kRadToDeg);
		}
	}

	WbVec2 WbProtractor::RayEndpointA() const noexcept
	{
		const float rad = rayAngleADeg * kDegToRad;
		return LocalToWorld({ std::cos(rad) * radiusPx, -std::sin(rad) * radiusPx });
	}

	WbVec2 WbProtractor::RayEndpointB() const noexcept
	{
		const float rad = rayAngleBDeg * kDegToRad;
		return LocalToWorld({ std::cos(rad) * radiusPx, -std::sin(rad) * radiusPx });
	}

	WbAngleMeasurement WbProtractor::ClassifyDegrees(float degrees) noexcept
	{
		const float sweep = NormalizeDegrees360(degrees);
		WbAngleMeasurement m;
		m.signedSweepDeg = sweep;
		if (sweep <= 180.0f)
		{
			m.acuteOrObtuseDeg = sweep;
			m.reflexDeg = (sweep < 1e-3f) ? 360.0f : (360.0f - sweep);
		}
		else
		{
			m.acuteOrObtuseDeg = 360.0f - sweep;
			m.reflexDeg = sweep;
		}

		const float eps = 0.05f;
		if (sweep <= eps || sweep >= 360.0f - eps)
		{
			m.classification = (std::fabs(degrees) >= 359.0f) ? WbAngleClassification::Full : WbAngleClassification::Zero;
			m.acuteOrObtuseDeg = 0.0f;
			m.reflexDeg = (m.classification == WbAngleClassification::Full) ? 360.0f : 0.0f;
		}
		else if (std::fabs(sweep - 90.0f) <= eps || std::fabs(m.acuteOrObtuseDeg - 90.0f) <= eps)
		{
			m.classification = (sweep > 180.0f + eps) ? WbAngleClassification::Reflex : WbAngleClassification::Right;
		}
		else if (std::fabs(sweep - 180.0f) <= eps)
		{
			m.classification = WbAngleClassification::Straight;
			m.acuteOrObtuseDeg = 180.0f;
			m.reflexDeg = 180.0f;
		}
		else if (sweep > 180.0f + eps)
		{
			m.classification = WbAngleClassification::Reflex;
		}
		else if (sweep < 90.0f)
		{
			m.classification = WbAngleClassification::Acute;
		}
		else
		{
			m.classification = WbAngleClassification::Obtuse;
		}
		return m;
	}

	WbAngleMeasurement WbProtractor::MeasureCurrentRays() const noexcept
	{
		return ClassifyDegrees(rayAngleBDeg - rayAngleADeg);
	}

	WbAngleMeasurement WbProtractor::MeasureTwoRays(
		const WbVec2& vertex,
		const WbVec2& rayAPt,
		const WbVec2& rayBPt) noexcept
	{
		const WbVec2 va = rayAPt - vertex;
		const WbVec2 vb = rayBPt - vertex;
		if (va.LengthSq() <= 1e-8f || vb.LengthSq() <= 1e-8f)
		{
			return ClassifyDegrees(0.0f);
		}
		// Screen coords (+Y down): convert to math CCW (+Y up) for intuitive angle sweep.
		const float angA = std::atan2(-va.y, va.x) * kRadToDeg;
		const float angB = std::atan2(-vb.y, vb.x) * kRadToDeg;
		return ClassifyDegrees(angB - angA);
	}

	// ============================================================
	// Compass
	// ============================================================
	WbVec2 WbCompass::StylusPoint() const noexcept
	{
		return pivot + WbVec2{ std::cos(stylusAngleRad) * radiusPx, std::sin(stylusAngleRad) * radiusPx };
	}

	float WbCompass::RadiusCm(float pixelsPerCm) const noexcept
	{
		const float scale = pixelsPerCm > 1e-3f ? pixelsPerCm : kWbDefaultPixelsPerCm;
		return radiusPx / scale;
	}

	bool WbCompass::HitTestPivot(const WbVec2& worldPt, float hitRadiusPx) const noexcept
	{
		return WbVec2::Distance(worldPt, pivot) <= hitRadiusPx;
	}

	bool WbCompass::HitTestStylus(const WbVec2& worldPt, float hitRadiusPx) const noexcept
	{
		return WbVec2::Distance(worldPt, StylusPoint()) <= hitRadiusPx;
	}

	void WbCompass::MoveBy(const WbVec2& delta) noexcept
	{
		pivot += delta;
	}

	void WbCompass::SetPivot(const WbVec2& newPivot) noexcept
	{
		pivot = newPivot;
	}

	void WbCompass::SetRadius(float newRadiusPx) noexcept
	{
		radiusPx = ClampF(newRadiusPx, 8.0f, 1200.0f);
	}

	void WbCompass::SetStylusAngle(float angleRad) noexcept
	{
		stylusAngleRad = angleRad;
	}

	void WbCompass::SetStylusFromPoint(const WbVec2& worldPt) noexcept
	{
		const WbVec2 d = worldPt - pivot;
		if (d.LengthSq() > 1e-6f)
		{
			SetRadius(d.Length());
			stylusAngleRad = std::atan2(d.y, d.x);
		}
	}

	std::vector<WbVec2> WbCompass::GenerateArcPolyline(
		const WbVec2& center,
		float radiusPx,
		float startAngleRad,
		float sweepAngleRad,
		int segments)
	{
		const float r = (std::max)(radiusPx, 1.0f);
		const float absSweep = std::fabs(sweepAngleRad);
		if (absSweep < 1e-5f)
		{
			return { center + WbVec2{ std::cos(startAngleRad) * r, std::sin(startAngleRad) * r } };
		}
		int segCount = segments;
		if (segCount <= 0)
		{
			const float arcLen = absSweep * r;
			segCount = std::clamp(static_cast<int>(std::ceil(arcLen / 8.0f)), 12, 256);
			if (absSweep >= kTwoPiF - 1e-3f)
			{
				segCount = (std::max)(segCount, 48);
			}
		}
		segCount = std::clamp(segCount, 4, 512);

		std::vector<WbVec2> pts;
		pts.reserve(static_cast<std::size_t>(segCount + 1));
		const bool fullCircle = absSweep >= kTwoPiF - 1e-4f;
		const float effectiveSweep = fullCircle ? (sweepAngleRad >= 0.0f ? kTwoPiF : -kTwoPiF) : sweepAngleRad;
		for (int i = 0; i <= segCount; ++i)
		{
			const float t = static_cast<float>(i) / static_cast<float>(segCount);
			const float ang = startAngleRad + effectiveSweep * t;
			if (fullCircle && i == segCount)
			{
				pts.push_back(pts.front());
			}
			else
			{
				pts.push_back(center + WbVec2{ std::cos(ang) * r, std::sin(ang) * r });
			}
		}
		return pts;
	}

	std::vector<WbVec2> WbCompass::GenerateArcFromAngles(
		float startAngleRad,
		float sweepAngleRad,
		int segments) const
	{
		return GenerateArcPolyline(pivot, radiusPx, startAngleRad, sweepAngleRad, segments);
	}

	std::vector<WbVec2> WbCompass::GenerateFullCircle(int segments) const
	{
		return GenerateArcPolyline(pivot, radiusPx, 0.0f, kTwoPiF, segments);
	}

	// ============================================================
	// 2D Function Plotter
	// ============================================================
	WbFunctionEvalResult EvaluateFunction(
		WbFunctionKind kind,
		double x,
		double a,
		double b,
		double c) noexcept
	{
		double y = 0.0;
		switch (kind)
		{
		case WbFunctionKind::Linear:
			y = a * x + b;
			break;
		case WbFunctionKind::Quadratic:
			y = a * x * x + b * x + c;
			break;
		case WbFunctionKind::Cubic:
			y = a * x * x * x + b * x * x + c * x;
			break;
		case WbFunctionKind::Sine:
			y = a * std::sin(b * x + c);
			break;
		case WbFunctionKind::Cosine:
			y = a * std::cos(b * x + c);
			break;
		case WbFunctionKind::Tangent:
		{
			const double arg = b * x + c;
			if (std::fabs(std::cos(arg)) < 1e-4)
			{
				return { false, 0.0 };
			}
			y = a * std::tan(arg);
			break;
		}
		case WbFunctionKind::Reciprocal:
		{
			const double denom = x - b;
			if (std::fabs(denom) < 1e-6)
			{
				return { false, 0.0 };
			}
			y = a / denom + c;
			break;
		}
		case WbFunctionKind::Exponential:
			y = a * std::exp(std::clamp(b * x, -50.0, 50.0)) + c;
			break;
		case WbFunctionKind::Logarithm:
		{
			const double arg = x - b;
			if (arg <= 1e-7)
			{
				return { false, 0.0 };
			}
			y = a * std::log(arg) + c;
			break;
		}
		default:
			return { false, 0.0 };
		}

		if (!std::isfinite(y))
		{
			return { false, 0.0 };
		}
		return { true, y };
	}

	std::string FormatFunctionFormula(WbFunctionKind kind, double a, double b, double c)
	{
		const std::string sa = FormatCompactDouble(a);
		const std::string sb = FormatCompactDouble(b);
		const std::string sc = FormatCompactDouble(c);
		switch (kind)
		{
		case WbFunctionKind::Linear: return "y = " + sa + "x + " + sb;
		case WbFunctionKind::Quadratic: return "y = " + sa + "x^2 + " + sb + "x + " + sc;
		case WbFunctionKind::Cubic: return "y = " + sa + "x^3 + " + sb + "x^2 + " + sc + "x";
		case WbFunctionKind::Sine: return "y = " + sa + "sin(" + sb + "x + " + sc + ")";
		case WbFunctionKind::Cosine: return "y = " + sa + "cos(" + sb + "x + " + sc + ")";
		case WbFunctionKind::Tangent: return "y = " + sa + "tan(" + sb + "x + " + sc + ")";
		case WbFunctionKind::Reciprocal:
			return (std::fabs(b) < 1e-9 && std::fabs(c) < 1e-9)
				? ("y = " + sa + "/x")
				: ("y = " + sa + "/(x - " + sb + ") + " + sc);
		case WbFunctionKind::Exponential: return "y = " + sa + "e^(" + sb + "x) + " + sc;
		case WbFunctionKind::Logarithm:
			return (std::fabs(b) < 1e-9 && std::fabs(c) < 1e-9)
				? ("y = " + sa + "ln(x)")
				: ("y = " + sa + "ln(x - " + sb + ") + " + sc);
		default: return "y = f(x)";
		}
	}

	WbFunctionPlotResult PlotFunction(const WbFunctionPlotParams& params, const WbRect& targetRect)
	{
		WbFunctionPlotResult out;
		out.targetRect = targetRect.Normalized();
		out.xMin = params.domainMin;
		out.xMax = params.domainMax;
		if (out.xMax <= out.xMin)
		{
			out.xMax = out.xMin + 10.0;
		}
		out.yMin = params.rangeMin;
		out.yMax = params.rangeMax;
		if (out.yMax <= out.yMin)
		{
			out.yMax = out.yMin + 10.0;
		}
		out.formulaLabel = FormatFunctionFormula(params.kind, params.a, params.b, params.c);

		if (out.targetRect.Empty())
		{
			return out;
		}

		const int n = std::clamp(params.samples, 32, 4096);
		const double xSpan = out.xMax - out.xMin;
		const double ySpan = out.yMax - out.yMin;
		const double clipPad = ySpan * 0.25;
		const double jumpLimit = ySpan * 0.65;

		auto mapToRect = [&](double x, double y) -> WbVec2
		{
			const float nx = static_cast<float>((x - out.xMin) / xSpan);
			const float ny = static_cast<float>((y - out.yMin) / ySpan);
			return {
				out.targetRect.x + nx * out.targetRect.width,
				out.targetRect.Bottom() - ny * out.targetRect.height
			};
		};

		WbPolyline current;
		auto flush = [&]()
		{
			if (current.points.size() >= 2)
			{
				out.segments.push_back(std::move(current));
			}
			current = {};
		};

		bool hasPrev = false;
		double prevX = 0.0;
		double prevY = 0.0;

		for (int i = 0; i <= n; ++i)
		{
			const double x = out.xMin + xSpan * (static_cast<double>(i) / static_cast<double>(n));
			const WbFunctionEvalResult eval = EvaluateFunction(params.kind, x, params.a, params.b, params.c);

			if (!eval.valid || eval.y < out.yMin - clipPad || eval.y > out.yMax + clipPad)
			{
				flush();
				hasPrev = false;
				continue;
			}

			bool discontinuity = false;
			if (hasPrev)
			{
				if (params.kind == WbFunctionKind::Reciprocal)
				{
					const double d0 = prevX - params.b;
					const double d1 = x - params.b;
					if ((d0 < 0.0 && d1 > 0.0) || (d0 > 0.0 && d1 < 0.0))
					{
						discontinuity = true;
					}
				}
				else if (params.kind == WbFunctionKind::Tangent)
				{
					const double c0 = std::cos(params.b * prevX + params.c);
					const double c1 = std::cos(params.b * x + params.c);
					if ((c0 < 0.0 && c1 > 0.0) || (c0 > 0.0 && c1 < 0.0) || std::fabs(eval.y - prevY) > jumpLimit)
					{
						discontinuity = true;
					}
				}
				else if (std::fabs(eval.y - prevY) > ySpan * 1.1)
				{
					discontinuity = true;
				}
			}

			if (discontinuity)
			{
				flush();
			}

			const double clampedY = std::clamp(eval.y, out.yMin, out.yMax);
			const bool wasOutOfBox = (eval.y != clampedY);
			if (wasOutOfBox && params.kind != WbFunctionKind::Tangent && params.kind != WbFunctionKind::Reciprocal)
			{
				// Keep endpoints flush with box boundary without dragging flat horizontal segments across overflow regions.
				if (hasPrev && prevY >= out.yMin && prevY <= out.yMax)
				{
					current.points.push_back(mapToRect(x, clampedY));
				}
				flush();
				hasPrev = false;
				continue;
			}
			if (wasOutOfBox)
			{
				flush();
				hasPrev = false;
				continue;
			}

			current.points.push_back(mapToRect(x, eval.y));
			prevX = x;
			prevY = eval.y;
			hasPrev = true;
		}
		flush();
		return out;
	}

	WbFunctionPlotResult PlotFunctionInRect(const WbShapeData& shape, const WbRect& localBounds, int samples)
	{
		WbFunctionPlotParams p;
		p.kind = shape.functionKind;
		p.a = static_cast<double>(shape.fnA);
		p.b = static_cast<double>(shape.fnB);
		p.c = static_cast<double>(shape.fnC);
		p.domainMin = static_cast<double>(shape.domainMin);
		p.domainMax = static_cast<double>(shape.domainMax);
		if (p.domainMax <= p.domainMin)
		{
			p.domainMin = -5.0;
			p.domainMax = 5.0;
		}
		// Match natural vertical range for standard plotting.
		const double halfSpan = (p.domainMax - p.domainMin) * 0.5;
		const double aspect = (localBounds.height > 1.0f && localBounds.width > 1.0f)
			? static_cast<double>(localBounds.height / localBounds.width)
			: 0.75;
		const double yHalf = (std::max)(halfSpan * aspect, 2.5);
		p.rangeMin = -yHalf;
		p.rangeMax = yHalf;
		p.samples = samples;
		return PlotFunction(p, localBounds);
	}

	// ============================================================
	// 3D Solid Wireframe & Projection
	// ============================================================
	bool IsSolidShape(WbShapeKind kind) noexcept
	{
		switch (kind)
		{
		case WbShapeKind::SolidCube:
		case WbShapeKind::SolidCuboid:
		case WbShapeKind::SolidCylinder:
		case WbShapeKind::SolidCone:
		case WbShapeKind::SolidPyramid:
		case WbShapeKind::SolidPrism:
		case WbShapeKind::SolidSphere:
			return true;
		default:
			return false;
		}
	}

	WbSolidMesh3D BuildSolidMesh(WbShapeKind kind, int sides)
	{
		WbSolidMesh3D mesh;
		const int nSides = std::clamp(sides, 3, 48);

		switch (kind)
		{
		case WbShapeKind::SolidCube:
		case WbShapeKind::SolidCuboid:
		{
			const float hx = (kind == WbShapeKind::SolidCuboid) ? 1.15f : 0.85f;
			const float hy = (kind == WbShapeKind::SolidCuboid) ? 0.68f : 0.85f;
			const float hz = (kind == WbShapeKind::SolidCuboid) ? 0.78f : 0.85f;
			mesh.vertices = {
				{ -hx, -hy, -hz }, {  hx, -hy, -hz }, {  hx,  hy, -hz }, { -hx,  hy, -hz },
				{ -hx, -hy,  hz }, {  hx, -hy,  hz }, {  hx,  hy,  hz }, { -hx,  hy,  hz }
			};
			mesh.faces = {
				{ 0, 3, 2, 1 }, // back
				{ 4, 5, 6, 7 }, // front
				{ 0, 4, 7, 3 }, // left
				{ 1, 2, 6, 5 }, // right
				{ 3, 7, 6, 2 }, // top
				{ 0, 1, 5, 4 }  // bottom
			};
			EnsureOutwardFaces(mesh);
			BuildUniqueEdgesFromFaces(mesh);
			break;
		}
		case WbShapeKind::SolidPyramid:
		{
			const int baseN = (std::max)(3, (std::min)(nSides, 12));
			const float r = 0.98f;
			const float yBase = -0.75f;
			const float yApex = 0.95f;
			for (int i = 0; i < baseN; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(baseN) + kPiF * 0.25f;
				mesh.vertices.push_back({ std::cos(ang) * r, yBase, std::sin(ang) * r });
			}
			const int apexIdx = baseN;
			mesh.vertices.push_back({ 0.0f, yApex, 0.0f });
			const int baseCenterIdx = baseN + 1;
			mesh.vertices.push_back({ 0.0f, yBase, 0.0f });
			mesh.heightAxisPair = { apexIdx, baseCenterIdx };

			std::vector<int> baseFace;
			baseFace.reserve(static_cast<std::size_t>(baseN));
			for (int i = 0; i < baseN; ++i)
			{
				baseFace.push_back(i);
				mesh.faces.push_back({ i, (i + 1) % baseN, apexIdx });
			}
			mesh.faces.push_back(std::move(baseFace));
			EnsureOutwardFaces(mesh);
			BuildUniqueEdgesFromFaces(mesh);
			break;
		}
		case WbShapeKind::SolidPrism:
		{
			const int baseN = (std::max)(3, (std::min)(nSides, 12));
			const float r = 0.88f;
			const float hy = 0.82f;
			for (int i = 0; i < baseN; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(baseN);
				mesh.vertices.push_back({ std::cos(ang) * r, -hy, std::sin(ang) * r });
			}
			for (int i = 0; i < baseN; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(baseN);
				mesh.vertices.push_back({ std::cos(ang) * r, hy, std::sin(ang) * r });
			}
			const int botCenter = baseN * 2;
			const int topCenter = baseN * 2 + 1;
			mesh.vertices.push_back({ 0.0f, -hy, 0.0f });
			mesh.vertices.push_back({ 0.0f, hy, 0.0f });
			mesh.heightAxisPair = { topCenter, botCenter };

			std::vector<int> botFace;
			std::vector<int> topFace;
			for (int i = 0; i < baseN; ++i)
			{
				const int next = (i + 1) % baseN;
				botFace.push_back(i);
				topFace.push_back(baseN + i);
				mesh.faces.push_back({ i, next, baseN + next, baseN + i });
			}
			mesh.faces.push_back(std::move(botFace));
			mesh.faces.push_back(std::move(topFace));
			EnsureOutwardFaces(mesh);
			BuildUniqueEdgesFromFaces(mesh);
			break;
		}
		case WbShapeKind::SolidCylinder:
		{
			const int seg = 28;
			const float r = 0.78f;
			const float hy = 0.88f;
			for (int i = 0; i < seg; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(seg);
				mesh.vertices.push_back({ std::cos(ang) * r, -hy, std::sin(ang) * r });
			}
			for (int i = 0; i < seg; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(seg);
				mesh.vertices.push_back({ std::cos(ang) * r, hy, std::sin(ang) * r });
			}
			const int botCenter = seg * 2;
			const int topCenter = seg * 2 + 1;
			mesh.vertices.push_back({ 0.0f, -hy, 0.0f });
			mesh.vertices.push_back({ 0.0f, hy, 0.0f });
			mesh.heightAxisPair = { topCenter, botCenter };
			for (int i = 0; i < seg; ++i)
			{
				const int next = (i + 1) % seg;
				AddUnitEdge(mesh.edges, i, next);
				AddUnitEdge(mesh.edges, seg + i, seg + next);
				mesh.faces.push_back({ i, next, seg + next, seg + i });
			}
			std::vector<int> botFace;
			std::vector<int> topFace;
			for (int i = 0; i < seg; ++i)
			{
				botFace.push_back(i);
				topFace.push_back(seg + i);
			}
			mesh.faces.push_back(std::move(botFace));
			mesh.faces.push_back(std::move(topFace));
			EnsureOutwardFaces(mesh);
			break;
		}
		case WbShapeKind::SolidCone:
		{
			const int seg = 28;
			const float r = 0.85f;
			const float yBase = -0.82f;
			const float yApex = 0.96f;
			for (int i = 0; i < seg; ++i)
			{
				const float ang = kTwoPiF * static_cast<float>(i) / static_cast<float>(seg);
				mesh.vertices.push_back({ std::cos(ang) * r, yBase, std::sin(ang) * r });
			}
			const int apexIdx = seg;
			const int baseCenterIdx = seg + 1;
			mesh.vertices.push_back({ 0.0f, yApex, 0.0f });
			mesh.vertices.push_back({ 0.0f, yBase, 0.0f });
			mesh.heightAxisPair = { apexIdx, baseCenterIdx };
			std::vector<int> baseFace;
			for (int i = 0; i < seg; ++i)
			{
				const int next = (i + 1) % seg;
				AddUnitEdge(mesh.edges, i, next);
				baseFace.push_back(i);
				mesh.faces.push_back({ i, next, apexIdx });
			}
			mesh.faces.push_back(std::move(baseFace));
			EnsureOutwardFaces(mesh);
			break;
		}
		case WbShapeKind::SolidSphere:
		default:
		{
			const float r = 0.92f;
			const int latRings = 5;
			const int lonSegs = 24;
			const int meridianCount = 6;

			// Latitude rings (skip poles)
			for (int ring = 1; ring <= latRings; ++ring)
			{
				const float phi = -kPiF * 0.5f + kPiF * static_cast<float>(ring) / static_cast<float>(latRings + 1);
				const float yr = std::sin(phi) * r;
				const float rr = std::cos(phi) * r;
				const int startIdx = static_cast<int>(mesh.vertices.size());
				for (int j = 0; j < lonSegs; ++j)
				{
					const float theta = kTwoPiF * static_cast<float>(j) / static_cast<float>(lonSegs);
					mesh.vertices.push_back({ std::cos(theta) * rr, yr, std::sin(theta) * rr });
				}
				for (int j = 0; j < lonSegs; ++j)
				{
					AddUnitEdge(mesh.edges, startIdx + j, startIdx + ((j + 1) % lonSegs));
				}
			}

			// Longitude meridians
			const int latSteps = 24;
			for (int m = 0; m < meridianCount; ++m)
			{
				const float theta = kPiF * static_cast<float>(m) / static_cast<float>(meridianCount);
				const float ct = std::cos(theta);
				const float st = std::sin(theta);
				const int startIdx = static_cast<int>(mesh.vertices.size());
				for (int k = 0; k < latSteps; ++k)
				{
					const float phi = kTwoPiF * static_cast<float>(k) / static_cast<float>(latSteps);
					const float cp = std::cos(phi);
					mesh.vertices.push_back({ cp * ct * r, std::sin(phi) * r, cp * st * r });
				}
				for (int k = 0; k < latSteps; ++k)
				{
					AddUnitEdge(mesh.edges, startIdx + k, startIdx + ((k + 1) % latSteps));
				}
			}
			break;
		}
		}
		return mesh;
	}

	WbVec3 RotateEulerYPR(const WbVec3& v, float yawRad, float pitchRad, float rollRad) noexcept
	{
		// 1. Yaw around Y
		const float cy = std::cos(yawRad);
		const float sy = std::sin(yawRad);
		const WbVec3 v1{ v.x * cy + v.z * sy, v.y, -v.x * sy + v.z * cy };

		// 2. Pitch around X
		const float cp = std::cos(pitchRad);
		const float sp = std::sin(pitchRad);
		const WbVec3 v2{ v1.x, v1.y * cp - v1.z * sp, v1.y * sp + v1.z * cp };

		// 3. Roll around Z
		const float cr = std::cos(rollRad);
		const float sr = std::sin(rollRad);
		return { v2.x * cr - v2.y * sr, v2.x * sr + v2.y * cr, v2.z };
	}

	WbProjectedSolid ProjectSolid(
		WbShapeKind kind,
		const WbRect& targetRect,
		float yawRad,
		float pitchRad,
		float rollRad,
		bool perspective,
		int sides,
		bool showHeightLine,
		float perspectiveDistance)
	{
		WbProjectedSolid out;
		const WbRect rect = targetRect.Normalized();
		out.center2D = rect.Center();
		if (rect.Empty())
		{
			return out;
		}

		const WbSolidMesh3D mesh = BuildSolidMesh(kind, sides);
		const float camDist = (std::max)(perspectiveDistance, 2.2f);
		const WbVec3 camPos{ 0.0f, 0.0f, camDist };
		const float scale = (std::min)(rect.width, rect.height) * 0.38f;

		std::vector<WbVec3> rotVerts;
		rotVerts.reserve(mesh.vertices.size());
		out.vertices2D.reserve(mesh.vertices.size());
		out.depths.reserve(mesh.vertices.size());

		for (const auto& v : mesh.vertices)
		{
			const WbVec3 rv = RotateEulerYPR(v, yawRad, pitchRad, rollRad);
			rotVerts.push_back(rv);
			const float factor = perspective ? (camDist / (std::max)(camDist - rv.z, 0.4f)) : 1.0f;
			out.vertices2D.push_back({
				out.center2D.x + rv.x * scale * factor,
				out.center2D.y - rv.y * scale * factor
			});
			out.depths.push_back(rv.z);
		}

		// Sphere uses camera-space hemisphere hidden-edge classification.
		if (kind == WbShapeKind::SolidSphere)
		{
			for (const auto& e : mesh.edges)
			{
				const WbVec3& p0 = rotVerts[static_cast<std::size_t>(e[0])];
				const WbVec3& p1 = rotVerts[static_cast<std::size_t>(e[1])];
				const WbVec3 mid = (p0 + p1) * 0.5f;
				const WbVec3 viewDir = perspective ? (camPos - mid) : WbVec3{ 0.0f, 0.0f, 1.0f };
				const bool hidden = WbVec3::Dot(mid, viewDir) < 0.0f;
				out.edges.push_back({
					out.vertices2D[static_cast<std::size_t>(e[0])],
					out.vertices2D[static_cast<std::size_t>(e[1])],
					hidden,
					false
				});
			}
			return out;
		}

		// Compute face front-facing state.
		std::vector<bool> faceFront(mesh.faces.size(), true);
		std::map<std::pair<int, int>, std::vector<std::size_t>> edgeToFaces;
		for (std::size_t fi = 0; fi < mesh.faces.size(); ++fi)
		{
			const auto& face = mesh.faces[fi];
			if (face.size() < 3) continue;
			const WbVec3& v0 = rotVerts[static_cast<std::size_t>(face[0])];
			const WbVec3& v1 = rotVerts[static_cast<std::size_t>(face[1])];
			const WbVec3& v2 = rotVerts[static_cast<std::size_t>(face[2])];
			const WbVec3 normal = WbVec3::Cross(v1 - v0, v2 - v0);
			WbVec3 fc{};
			for (int idx : face) fc = fc + rotVerts[static_cast<std::size_t>(idx)];
			fc = fc * (1.0f / static_cast<float>(face.size()));
			const WbVec3 viewDir = perspective ? (camPos - fc) : WbVec3{ 0.0f, 0.0f, 1.0f };
			faceFront[fi] = WbVec3::Dot(normal, viewDir) >= 0.0f;

			for (std::size_t i = 0; i < face.size(); ++i)
			{
				const auto key = CanonicalEdgeKey(face[i], face[(i + 1) % face.size()]);
				edgeToFaces[key].push_back(fi);
			}
		}

		for (const auto& e : mesh.edges)
		{
			const auto key = CanonicalEdgeKey(e[0], e[1]);
			bool anyFront = false;
			if (const auto it = edgeToFaces.find(key); it != edgeToFaces.end())
			{
				for (std::size_t fi : it->second)
				{
					if (faceFront[fi]) { anyFront = true; break; }
				}
			}
			else
			{
				anyFront = true;
			}
			out.edges.push_back({
				out.vertices2D[static_cast<std::size_t>(e[0])],
				out.vertices2D[static_cast<std::size_t>(e[1])],
				!anyFront,
				false
			});
		}

		// For cylinder/cone, add the two lateral silhouette generator lines where adjacent side faces flip visibility.
		if (kind == WbShapeKind::SolidCylinder || kind == WbShapeKind::SolidCone)
		{
			const std::size_t sideFaceCount = 28;
			for (std::size_t i = 0; i < sideFaceCount; ++i)
			{
				const std::size_t nextFace = (i + 1) % sideFaceCount;
				if (faceFront[i] != faceFront[nextFace])
				{
					const int botIdx = static_cast<int>(nextFace);
					const int topIdx = (kind == WbShapeKind::SolidCylinder)
						? static_cast<int>(sideFaceCount + nextFace)
						: static_cast<int>(sideFaceCount);
					out.edges.push_back({
						out.vertices2D[static_cast<std::size_t>(botIdx)],
						out.vertices2D[static_cast<std::size_t>(topIdx)],
						false,
						false
					});
				}
			}
		}

		if (showHeightLine && mesh.heightAxisPair.size() == 2)
		{
			const std::size_t a = static_cast<std::size_t>(mesh.heightAxisPair[0]);
			const std::size_t b = static_cast<std::size_t>(mesh.heightAxisPair[1]);
			if (a < out.vertices2D.size() && b < out.vertices2D.size())
			{
				out.edges.push_back({ out.vertices2D[a], out.vertices2D[b], true, true });
			}
		}

		return out;
	}

	WbProjectedSolid ProjectSolid(const WbShapeData& shape, const WbRect& localBounds)
	{
		const bool persp = (shape.auxiliaryFlags & static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::Perspective3D)) != 0;
		const bool heightLine = (shape.auxiliaryFlags & static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowHeightLine)) != 0;
		return ProjectSolid(shape.kind, localBounds, shape.yaw, shape.pitch, shape.roll, persp, shape.sides, heightLine);
	}

	// ============================================================
	// Smart Pen Recognizer
	// ============================================================
	float ComputePointToSegmentDistance(const WbVec2& p, const WbVec2& a, const WbVec2& b) noexcept
	{
		const WbVec2 ab = b - a;
		const float lenSq = ab.LengthSq();
		if (lenSq <= 1e-8f)
		{
			return WbVec2::Distance(p, a);
		}
		const float t = ClampF(WbVec2::Dot(p - a, ab) / lenSq, 0.0f, 1.0f);
		return WbVec2::Distance(p, a + ab * t);
	}

	std::vector<WbVec2> DouglasPeuckerSimplify(const std::vector<WbVec2>& points, float epsilon)
	{
		if (points.size() <= 2 || epsilon <= 0.0f)
		{
			return points;
		}
		std::vector<std::uint8_t> keep(points.size(), 0);
		keep.front() = 1;
		keep.back() = 1;
		DouglasPeuckerRecurse(points, 0, points.size() - 1, epsilon, keep);

		std::vector<WbVec2> out;
		out.reserve(points.size());
		for (std::size_t i = 0; i < points.size(); ++i)
		{
			if (keep[i]) out.push_back(points[i]);
		}
		return out;
	}

	WbRecognizedShape RecognizeSmartStroke(
		const std::vector<WbVec2>& rawPoints,
		WbColor strokeColor,
		float strokeWidth)
	{
		WbRecognizedShape result;
		result.suggestedShape.strokeColor = strokeColor;
		result.suggestedShape.strokeWidth = strokeWidth;

		// Deduplicate consecutive identical points.
		std::vector<WbVec2> pts;
		pts.reserve(rawPoints.size());
		for (const auto& p : rawPoints)
		{
			if (pts.empty() || WbVec2::Distance(pts.back(), p) > 0.5f)
			{
				pts.push_back(p);
			}
		}
		if (pts.size() < 2)
		{
			return result;
		}

		const WbRect bounds = ComputePointBounds(pts);
		const float diag = std::hypot(bounds.width, bounds.height);
		const float pathLen = PolylineLength(pts);
		if (diag < 12.0f || pathLen < 12.0f)
		{
			return result;
		}

		const float endDist = WbVec2::Distance(pts.front(), pts.back());
		const float closureRatio = endDist / pathLen;

		// 1. Straight line check.
		if (endDist > 12.0f)
		{
			float maxErr = 0.0f;
			for (const auto& p : pts)
			{
				maxErr = (std::max)(maxErr, ComputePointToSegmentDistance(p, pts.front(), pts.back()));
			}
			const float colErr = maxErr / endDist;
			const float stretchRatio = pathLen / endDist;
			if (colErr <= 0.075f && stretchRatio <= 1.25f)
			{
				result.kind = WbRecognizedShapeKind::Line;
				result.confidence = ClampF(1.0f - colErr * 6.0f, 0.5f, 1.0f);
				result.startPoint = pts.front();
				result.endPoint = pts.back();
				result.localBounds = WbRect::FromLTRB(
					(std::min)(pts.front().x, pts.back().x),
					(std::min)(pts.front().y, pts.back().y),
					(std::max)(pts.front().x, pts.back().x),
					(std::max)(pts.front().y, pts.back().y));
				result.suggestedShape.kind = WbShapeKind::Line;
				result.vertices = { pts.front(), pts.back() };
				return result;
			}
		}

		// 2. Single-stroke arrow check (shaft + 1 or 2 barbs turning backward at 15..78 deg near end).
		if (pts.size() >= 4 && closureRatio > 0.22f)
		{
			const std::vector<WbVec2> simp = DouglasPeuckerSimplify(pts, (std::max)(6.0f, diag * 0.055f));
			if (simp.size() == 3 || simp.size() == 4 || simp.size() == 5)
			{
				const WbVec2 shaftStart = simp[0];
				const WbVec2 shaftTip = simp[1];
				const WbVec2 barb1 = simp[2];
				const float shaftLen = WbVec2::Distance(shaftStart, shaftTip);
				const float barb1Len = WbVec2::Distance(shaftTip, barb1);
				if (shaftLen >= diag * 0.55f && barb1Len >= shaftLen * 0.08f && barb1Len <= shaftLen * 0.55f)
				{
					const WbVec2 backDir = (shaftStart - shaftTip).Normalized();
					const WbVec2 b1Dir = (barb1 - shaftTip).Normalized();
					const float b1Angle = AngleBetweenUnitVecsDeg(backDir, b1Dir);
					bool barbOk = (b1Angle >= 15.0f && b1Angle <= 78.0f);
					if (barbOk && simp.size() == 4)
					{
						const float b2Len = WbVec2::Distance(barb1, simp[3]);
						if (b2Len > shaftLen * 0.65f) barbOk = false;
					}
					if (barbOk && simp.size() == 5)
					{
						const float returnErr = WbVec2::Distance(simp[3], shaftTip);
						const float b2Len = WbVec2::Distance(shaftTip, simp[4]);
						const WbVec2 b2Dir = (simp[4] - shaftTip).Normalized();
						const float b2Angle = AngleBetweenUnitVecsDeg(backDir, b2Dir);
						if (returnErr > shaftLen * 0.20f || b2Len < shaftLen * 0.06f || b2Len > shaftLen * 0.55f ||
							b2Angle < 15.0f || b2Angle > 78.0f)
						{
							barbOk = false;
						}
					}
					if (barbOk)
					{
						// Verify actual shaft segment stays collinear.
						float shaftErr = 0.0f;
						const WbVec2 tipRef = shaftTip;
						bool reachedTip = false;
						for (const auto& p : pts)
						{
							if (WbVec2::Distance(p, tipRef) < (std::max)(8.0f, diag * 0.06f)) reachedTip = true;
							if (!reachedTip)
							{
								shaftErr = (std::max)(shaftErr, ComputePointToSegmentDistance(p, shaftStart, tipRef));
							}
						}
						if (shaftErr / shaftLen <= 0.10f)
						{
							result.kind = WbRecognizedShapeKind::Arrow;
							result.confidence = ClampF(0.92f - (shaftErr / shaftLen) * 3.0f, 0.55f, 0.96f);
							result.startPoint = shaftStart;
							result.endPoint = shaftTip;
							result.localBounds = WbRect::FromLTRB(
								(std::min)(shaftStart.x, shaftTip.x),
								(std::min)(shaftStart.y, shaftTip.y),
								(std::max)(shaftStart.x, shaftTip.x),
								(std::max)(shaftStart.y, shaftTip.y));
							result.suggestedShape.kind = WbShapeKind::Arrow;
							result.vertices = { shaftStart, shaftTip };
							return result;
						}
					}
				}
			}
		}

		// 3. Closed shapes.
		const bool isClosed = (closureRatio <= 0.28f) || (endDist <= diag * 0.24f);
		if (!isClosed || pts.size() < 5 || bounds.width < 8.0f || bounds.height < 8.0f)
		{
			return result;
		}

		const std::vector<WbVec2> samples = ResampleClosedPolyline(pts, 64);
		if (samples.size() < 16)
		{
			return result;
		}

		WbVec2 center{};
		for (const auto& s : samples) center += s;
		center = center * (1.0f / static_cast<float>(samples.size()));

		// Radial variance (Circle) & normalized ellipse error (Ellipse).
		float meanR = 0.0f;
		for (const auto& s : samples) meanR += WbVec2::Distance(s, center);
		meanR /= static_cast<float>(samples.size());
		float varR = 0.0f;
		for (const auto& s : samples)
		{
			const float d = WbVec2::Distance(s, center) - meanR;
			varR += d * d;
		}
		const float circleStdRatio = meanR > 1e-4f ? std::sqrt(varR / static_cast<float>(samples.size())) / meanR : 1.0f;

		const float rx = (std::max)(bounds.width * 0.5f, 1.0f);
		const float ry = (std::max)(bounds.height * 0.5f, 1.0f);
		const WbVec2 bCenter = bounds.Center();
		float ellipseErrSum = 0.0f;
		for (const auto& s : samples)
		{
			const float nx = (s.x - bCenter.x) / rx;
			const float ny = (s.y - bCenter.y) / ry;
			ellipseErrSum += std::fabs(std::sqrt(nx * nx + ny * ny) - 1.0f);
		}
		const float ellipseErr = ellipseErrSum / static_cast<float>(samples.size());

		// Try polygon corner extraction with a mild adaptive epsilon sweep.
		std::vector<WbVec2> bestCorners;
		float bestPolyErr = 1e6f;
		for (float epsFrac : { 0.06f, 0.08f, 0.045f })
		{
			std::vector<WbVec2> corners = ExtractClosedCorners(pts, diag * epsFrac);
			if (corners.size() == 3 || corners.size() == 4)
			{
				const float err = AverageDistanceToPolygon(samples, corners) / diag;
				if (err < bestPolyErr || (bestCorners.size() != 3 && bestCorners.size() != 4))
				{
					bestPolyErr = err;
					bestCorners = std::move(corners);
				}
			}
		}

		// Measure sharpness of corners for distinguishing crisp square/diamond vs smooth circle/ellipse.
		float minCornerInteriorDeg = 180.0f;
		if (bestCorners.size() == 3 || bestCorners.size() == 4)
		{
			const std::size_t n = bestCorners.size();
			for (std::size_t i = 0; i < n; ++i)
			{
				const WbVec2 v1 = (bestCorners[(i + n - 1) % n] - bestCorners[i]).Normalized();
				const WbVec2 v2 = (bestCorners[(i + 1) % n] - bestCorners[i]).Normalized();
				minCornerInteriorDeg = (std::min)(minCornerInteriorDeg, AngleBetweenUnitVecsDeg(v1, v2));
			}
		}

		const float aspect = (std::min)(bounds.width, bounds.height) / (std::max)(bounds.width, bounds.height);

		// Prefer Triangle/Rect/Diamond when polygon fit is tight with clear corners.
		if (bestCorners.size() == 3 && bestPolyErr <= 0.055f && bestPolyErr < ellipseErr * 0.75f)
		{
			result.kind = WbRecognizedShapeKind::Triangle;
			result.confidence = ClampF(1.0f - bestPolyErr * 10.0f, 0.55f, 0.98f);
			result.localBounds = bounds;
			result.suggestedShape.kind = WbShapeKind::Triangle;
			result.vertices = bestCorners;
			return result;
		}

		if (bestCorners.size() == 4 && bestPolyErr <= 0.055f && minCornerInteriorDeg <= 125.0f)
		{
			// Check whether vertices sit near bbox edge midpoints (Diamond) vs corners (Rect).
			int axisAlignedEdges = 0;
			for (std::size_t i = 0; i < 4; ++i)
			{
				const WbVec2 e = bestCorners[(i + 1) % 4] - bestCorners[i];
				const float ang = std::fabs(std::atan2(e.y, e.x) * kRadToDeg);
				if (ang <= 22.0f || std::fabs(ang - 90.0f) <= 22.0f || std::fabs(ang - 180.0f) <= 22.0f)
				{
					++axisAlignedEdges;
				}
			}

			int nearMidEdgeCount = 0;
			for (const auto& v : bestCorners)
			{
				const bool nearVertMid = std::fabs(v.x - bCenter.x) <= bounds.width * 0.22f &&
					(std::fabs(v.y - bounds.Top()) <= bounds.height * 0.22f || std::fabs(v.y - bounds.Bottom()) <= bounds.height * 0.22f);
				const bool nearHorizMid = std::fabs(v.y - bCenter.y) <= bounds.height * 0.22f &&
					(std::fabs(v.x - bounds.Left()) <= bounds.width * 0.22f || std::fabs(v.x - bounds.Right()) <= bounds.width * 0.22f);
				if (nearVertMid || nearHorizMid) ++nearMidEdgeCount;
			}

			// Compute polygon error against canonical diamond vs canonical rect for crisp disambiguation.
			const std::vector<WbVec2> canonDiamond = {
				{ bCenter.x, bounds.Top() },
				{ bounds.Right(), bCenter.y },
				{ bCenter.x, bounds.Bottom() },
				{ bounds.Left(), bCenter.y }
			};
			const std::vector<WbVec2> canonRect = {
				{ bounds.Left(), bounds.Top() },
				{ bounds.Right(), bounds.Top() },
				{ bounds.Right(), bounds.Bottom() },
				{ bounds.Left(), bounds.Bottom() }
			};
			const float diamondErr = AverageDistanceToPolygon(samples, canonDiamond) / diag;
			const float rectErr = AverageDistanceToPolygon(samples, canonRect) / diag;

			if (((diamondErr < rectErr * 0.78f && nearMidEdgeCount >= 3) ||
				(axisAlignedEdges <= 1 && diamondErr <= 0.065f)) &&
				diamondErr < ellipseErr * 0.72f)
			{
				result.kind = WbRecognizedShapeKind::Diamond;
				result.confidence = ClampF(1.0f - diamondErr * 8.0f, 0.55f, 0.97f);
				result.localBounds = bounds;
				result.suggestedShape.kind = WbShapeKind::Diamond;
				result.vertices = canonDiamond;
				return result;
			}
			if (rectErr <= 0.065f || axisAlignedEdges >= 3)
			{
				const float effErr = (std::min)(rectErr, bestPolyErr);
				if (effErr < ellipseErr * 0.75f)
				{
					result.kind = WbRecognizedShapeKind::Rect;
					result.confidence = ClampF(1.0f - effErr * 8.0f, 0.55f, 0.98f);
					result.localBounds = bounds;
					result.suggestedShape.kind = WbShapeKind::Rect;
					result.vertices = canonRect;
					return result;
				}
			}
		}

		// Circle vs Ellipse fallback.
		if (circleStdRatio <= 0.145f && aspect >= 0.76f)
		{
			const float r = (bounds.width + bounds.height) * 0.25f;
			result.kind = WbRecognizedShapeKind::Circle;
			result.confidence = ClampF(1.0f - circleStdRatio * 4.0f, 0.55f, 0.99f);
			result.localBounds = { bCenter.x - r, bCenter.y - r, r * 2.0f, r * 2.0f };
			result.suggestedShape.kind = WbShapeKind::Circle;
			return result;
		}

		if (ellipseErr <= 0.16f)
		{
			result.kind = WbRecognizedShapeKind::Ellipse;
			result.confidence = ClampF(1.0f - ellipseErr * 3.5f, 0.50f, 0.96f);
			result.localBounds = bounds;
			result.suggestedShape.kind = WbShapeKind::Ellipse;
			return result;
		}

		return result;
	}

	WbRecognizedShape RecognizeSmartStroke(const WbStrokeData& stroke)
	{
		std::vector<WbVec2> pts;
		pts.reserve(stroke.points.size());
		for (const auto& sp : stroke.points)
		{
			pts.push_back({ sp.x, sp.y });
		}
		return RecognizeSmartStroke(pts, stroke.color, stroke.baseWidth);
	}
}

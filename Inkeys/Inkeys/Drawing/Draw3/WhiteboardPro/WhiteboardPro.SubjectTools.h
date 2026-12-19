#pragma once

#include "WhiteboardPro.Types.h"

#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace Inkeys::WhiteboardPro
{
	inline constexpr float kWbDefaultPixelsPerCm = 37.79527559f; // 96 DPI: 96 / 2.54

	struct WbTickMark
	{
		WbVec2 a;
		WbVec2 b;
		bool major = false;
		bool medium = false;
		std::string label;
	};

	struct WbEdgeSnapResult
	{
		bool snapped = false;
		WbVec2 point;
		WbVec2 tangent;
		WbVec2 normal;
		float distance = 0.0f;
		int edgeIndex = -1;
	};

	struct WbPolyline
	{
		std::vector<WbVec2> points;
	};

	// ---------------- Ruler ----------------
	struct WbRuler
	{
		bool visible = false;
		WbVec2 origin{ 200.0f, 360.0f };
		float angleRad = 0.0f;
		float lengthPx = 560.0f;
		float thicknessPx = 76.0f;
		float pixelsPerCm = kWbDefaultPixelsPerCm;

		[[nodiscard]] WbVec2 Direction() const noexcept;
		[[nodiscard]] WbVec2 Normal() const noexcept;
		[[nodiscard]] WbVec2 LocalToWorld(const WbVec2& local) const noexcept;
		[[nodiscard]] WbVec2 WorldToLocal(const WbVec2& world) const noexcept;
		[[nodiscard]] std::array<WbVec2, 4> Corners() const noexcept;
		[[nodiscard]] WbVec2 Center() const noexcept;
		[[nodiscard]] bool ContainsPoint(const WbVec2& worldPt) const noexcept;

		void MoveBy(const WbVec2& delta) noexcept;
		void RotateAroundOrigin(float deltaRad) noexcept;
		void RotateAroundCenter(float deltaRad) noexcept;
		void SetLength(float newLengthPx) noexcept;
		void SetScale(float newPixelsPerCm) noexcept;

		[[nodiscard]] std::vector<WbTickMark> GenerateTicks(bool bothEdges = true) const;
		[[nodiscard]] WbEdgeSnapResult SnapPointToEdge(
			const WbVec2& worldPt,
			float snapDistancePx = 22.0f,
			bool clampToLength = true) const noexcept;
	};

	// ---------------- SetSquare (45-45-90 & 30-60-90) ----------------
	enum class WbSetSquareKind : std::uint8_t
	{
		Deg45_45_90 = 0,
		Deg30_60_90 = 1
	};

	struct WbSetSquare
	{
		bool visible = false;
		WbSetSquareKind kind = WbSetSquareKind::Deg45_45_90;
		WbVec2 origin{ 320.0f, 440.0f };
		float angleRad = 0.0f;
		float legLengthPx = 300.0f;
		float pixelsPerCm = kWbDefaultPixelsPerCm;
		float cutoutMarginPx = 36.0f;

		[[nodiscard]] WbVec2 LocalToWorld(const WbVec2& local) const noexcept;
		[[nodiscard]] WbVec2 WorldToLocal(const WbVec2& world) const noexcept;
		[[nodiscard]] std::array<WbVec2, 3> Vertices() const noexcept;
		[[nodiscard]] std::array<WbVec2, 3> InnerCutoutVertices() const noexcept;
		[[nodiscard]] std::array<float, 3> AngleDegreesAtVertices() const noexcept;
		[[nodiscard]] WbVec2 Center() const noexcept;
		[[nodiscard]] bool ContainsPoint(const WbVec2& worldPt) const noexcept;

		void MoveBy(const WbVec2& delta) noexcept;
		void RotateAroundCenter(float deltaRad) noexcept;
		void SetLegLength(float newLegLengthPx) noexcept;
		void ToggleKind() noexcept;

		[[nodiscard]] std::vector<WbTickMark> GenerateTicks() const;
		[[nodiscard]] WbEdgeSnapResult SnapPointToEdge(
			const WbVec2& worldPt,
			float snapDistancePx = 22.0f) const noexcept;
	};

	// ---------------- Protractor ----------------
	enum class WbAngleClassification : std::uint8_t
	{
		Zero = 0,
		Acute,
		Right,
		Obtuse,
		Straight,
		Reflex,
		Full
	};

	struct WbAngleMeasurement
	{
		float acuteOrObtuseDeg = 0.0f; // [0, 180]
		float reflexDeg = 0.0f;        // [180, 360] when angle not 0/180
		float signedSweepDeg = 0.0f;   // CCW sweep from ray A to ray B in [0, 360)
		WbAngleClassification classification = WbAngleClassification::Zero;
	};

	struct WbProtractor
	{
		bool visible = false;
		WbVec2 center{ 540.0f, 440.0f };
		float radiusPx = 190.0f;
		float angleRad = 0.0f;
		// Angles relative to protractor baseline (+X in local coords, CCW positive in math coordinates).
		float rayAngleADeg = 0.0f;
		float rayAngleBDeg = 60.0f;

		[[nodiscard]] WbVec2 LocalToWorld(const WbVec2& local) const noexcept;
		[[nodiscard]] WbVec2 WorldToLocal(const WbVec2& world) const noexcept;
		[[nodiscard]] std::pair<WbVec2, WbVec2> BaselineEndpoints() const noexcept;
		[[nodiscard]] std::vector<WbVec2> ArcPoints(int segments = 72) const;
		[[nodiscard]] std::vector<WbTickMark> GenerateDegreeTicks() const;
		[[nodiscard]] bool ContainsPoint(const WbVec2& worldPt) const noexcept;

		void MoveBy(const WbVec2& delta) noexcept;
		void RotateBy(float deltaRad) noexcept;
		void SetRadius(float newRadiusPx) noexcept;

		void SetRayAToWorldPoint(const WbVec2& worldPt) noexcept;
		void SetRayBToWorldPoint(const WbVec2& worldPt) noexcept;
		[[nodiscard]] WbVec2 RayEndpointA() const noexcept;
		[[nodiscard]] WbVec2 RayEndpointB() const noexcept;
		[[nodiscard]] WbAngleMeasurement MeasureCurrentRays() const noexcept;

		[[nodiscard]] static WbAngleMeasurement ClassifyDegrees(float degrees) noexcept;
		[[nodiscard]] static WbAngleMeasurement MeasureTwoRays(
			const WbVec2& vertex,
			const WbVec2& rayAPt,
			const WbVec2& rayBPt) noexcept;
	};

	// ---------------- Compass ----------------
	struct WbCompass
	{
		bool visible = false;
		WbVec2 pivot{ 640.0f, 380.0f };
		float radiusPx = 150.0f;
		float stylusAngleRad = 0.0f;

		[[nodiscard]] WbVec2 StylusPoint() const noexcept;
		[[nodiscard]] float RadiusCm(float pixelsPerCm = kWbDefaultPixelsPerCm) const noexcept;
		[[nodiscard]] bool HitTestPivot(const WbVec2& worldPt, float hitRadiusPx = 18.0f) const noexcept;
		[[nodiscard]] bool HitTestStylus(const WbVec2& worldPt, float hitRadiusPx = 18.0f) const noexcept;

		void MoveBy(const WbVec2& delta) noexcept;
		void SetPivot(const WbVec2& newPivot) noexcept;
		void SetRadius(float newRadiusPx) noexcept;
		void SetStylusAngle(float angleRad) noexcept;
		void SetStylusFromPoint(const WbVec2& worldPt) noexcept;

		[[nodiscard]] static std::vector<WbVec2> GenerateArcPolyline(
			const WbVec2& center,
			float radiusPx,
			float startAngleRad,
			float sweepAngleRad,
			int segments = 0);
		[[nodiscard]] std::vector<WbVec2> GenerateArcFromAngles(
			float startAngleRad,
			float sweepAngleRad,
			int segments = 0) const;
		[[nodiscard]] std::vector<WbVec2> GenerateFullCircle(int segments = 0) const;
	};

	// ---------------- 2D Function Plotter ----------------
	// Formulas:
	//   Linear:      a * x + b
	//   Quadratic:   a * x^2 + b * x + c
	//   Cubic:       a * x^3 + b * x^2 + c * x
	//   Sine:        a * sin(b * x + c)
	//   Cosine:      a * cos(b * x + c)
	//   Tangent:     a * tan(b * x + c)          (splits across vertical asymptotes)
	//   Reciprocal:  a / (x - b) + c             (splits across x = b; default b=0,c=0 -> a/x)
	//   Exponential: a * exp(b * x) + c
	//   Logarithm:   a * ln(x - b) + c (x > b)   (valid only when x > b; default b=0,c=0 -> a*ln(x))
	struct WbFunctionEvalResult
	{
		bool valid = false;
		double y = 0.0;
	};

	struct WbFunctionPlotParams
	{
		WbFunctionKind kind = WbFunctionKind::Linear;
		double a = 1.0;
		double b = 0.0;
		double c = 0.0;
		double domainMin = -5.0;
		double domainMax = 5.0;
		double rangeMin = -5.0;
		double rangeMax = 5.0;
		int samples = 400;
	};

	struct WbFunctionPlotResult
	{
		std::vector<WbPolyline> segments;
		WbRect targetRect;
		double xMin = -5.0;
		double xMax = 5.0;
		double yMin = -5.0;
		double yMax = 5.0;
		std::string formulaLabel;
	};

	[[nodiscard]] WbFunctionEvalResult EvaluateFunction(
		WbFunctionKind kind,
		double x,
		double a,
		double b,
		double c) noexcept;

	[[nodiscard]] std::string FormatFunctionFormula(
		WbFunctionKind kind,
		double a,
		double b,
		double c);

	[[nodiscard]] WbFunctionPlotResult PlotFunction(
		const WbFunctionPlotParams& params,
		const WbRect& targetRect);

	[[nodiscard]] WbFunctionPlotResult PlotFunctionInRect(
		const WbShapeData& shape,
		const WbRect& localBounds,
		int samples = 400);

	// ---------------- 3D Solid Wireframe & Projection ----------------
	struct WbVec3
	{
		float x = 0.0f;
		float y = 0.0f;
		float z = 0.0f;

		[[nodiscard]] constexpr WbVec3 operator+(const WbVec3& rhs) const noexcept { return { x + rhs.x, y + rhs.y, z + rhs.z }; }
		[[nodiscard]] constexpr WbVec3 operator-(const WbVec3& rhs) const noexcept { return { x - rhs.x, y - rhs.y, z - rhs.z }; }
		[[nodiscard]] constexpr WbVec3 operator*(float s) const noexcept { return { x * s, y * s, z * s }; }
		[[nodiscard]] static constexpr float Dot(const WbVec3& a, const WbVec3& b) noexcept { return a.x * b.x + a.y * b.y + a.z * b.z; }
		[[nodiscard]] static constexpr WbVec3 Cross(const WbVec3& a, const WbVec3& b) noexcept
		{
			return {
				a.y * b.z - a.z * b.y,
				a.z * b.x - a.x * b.z,
				a.x * b.y - a.y * b.x
			};
		}
		[[nodiscard]] float Length() const noexcept { return std::sqrt(x * x + y * y + z * z); }
		[[nodiscard]] WbVec3 Normalized() const noexcept
		{
			const float len = Length();
			return len > 1e-6f ? WbVec3{ x / len, y / len, z / len } : WbVec3{};
		}
	};

	struct WbSolidMesh3D
	{
		std::vector<WbVec3> vertices;
		std::vector<std::array<int, 2>> edges;
		std::vector<std::vector<int>> faces;
		std::vector<int> heightAxisPair; // Optional {topIdx, baseIdx}
	};

	struct WbProjectedEdge
	{
		WbVec2 a;
		WbVec2 b;
		bool hidden = false;
		bool auxiliary = false;
	};

	struct WbProjectedSolid
	{
		std::vector<WbVec2> vertices2D;
		std::vector<float> depths; // Camera-space Z (+Z toward viewer)
		std::vector<WbProjectedEdge> edges;
		WbVec2 center2D;
	};

	[[nodiscard]] bool IsSolidShape(WbShapeKind kind) noexcept;
	[[nodiscard]] WbSolidMesh3D BuildSolidMesh(WbShapeKind kind, int sides = 6);
	[[nodiscard]] WbVec3 RotateEulerYPR(const WbVec3& v, float yawRad, float pitchRad, float rollRad) noexcept;
	[[nodiscard]] WbProjectedSolid ProjectSolid(
		WbShapeKind kind,
		const WbRect& targetRect,
		float yawRad,
		float pitchRad,
		float rollRad,
		bool perspective = true,
		int sides = 6,
		bool showHeightLine = false,
		float perspectiveDistance = 4.2f);
	[[nodiscard]] WbProjectedSolid ProjectSolid(
		const WbShapeData& shape,
		const WbRect& localBounds);

	// ---------------- Smart Pen Recognizer ----------------
	enum class WbRecognizedShapeKind : std::uint8_t
	{
		None = 0,
		Line,
		Arrow,
		Circle,
		Ellipse,
		Triangle,
		Rect,
		Diamond
	};

	struct WbRecognizedShape
	{
		WbRecognizedShapeKind kind = WbRecognizedShapeKind::None;
		float confidence = 0.0f;
		WbShapeData suggestedShape;
		WbRect localBounds;
		WbVec2 startPoint;
		WbVec2 endPoint;
		std::vector<WbVec2> vertices;
	};

	[[nodiscard]] float ComputePointToSegmentDistance(
		const WbVec2& p,
		const WbVec2& a,
		const WbVec2& b) noexcept;

	[[nodiscard]] std::vector<WbVec2> DouglasPeuckerSimplify(
		const std::vector<WbVec2>& points,
		float epsilon);

	[[nodiscard]] WbRecognizedShape RecognizeSmartStroke(
		const std::vector<WbVec2>& points,
		WbColor strokeColor = WbColor::Black(),
		float strokeWidth = 3.0f);

	[[nodiscard]] WbRecognizedShape RecognizeSmartStroke(const WbStrokeData& stroke);
}

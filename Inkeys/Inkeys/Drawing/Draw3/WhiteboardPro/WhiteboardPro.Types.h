#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Inkeys::WhiteboardPro
{
	using WbId = std::uint64_t;
	inline constexpr WbId kWbInvalidId = 0;
	inline constexpr std::uint32_t kWbSchemaVersion = 1;
	inline constexpr double kWbPi = 3.14159265358979323846;

	struct WbVec2
	{
		float x = 0.0f;
		float y = 0.0f;

		[[nodiscard]] constexpr WbVec2 operator+(const WbVec2& rhs) const noexcept { return { x + rhs.x, y + rhs.y }; }
		[[nodiscard]] constexpr WbVec2 operator-(const WbVec2& rhs) const noexcept { return { x - rhs.x, y - rhs.y }; }
		[[nodiscard]] constexpr WbVec2 operator-() const noexcept { return { -x, -y }; }
		[[nodiscard]] constexpr WbVec2 operator*(float s) const noexcept { return { x * s, y * s }; }
		[[nodiscard]] constexpr WbVec2 operator/(float s) const noexcept { return { s != 0.0f ? x / s : 0.0f, s != 0.0f ? y / s : 0.0f }; }
		constexpr WbVec2& operator+=(const WbVec2& rhs) noexcept { x += rhs.x; y += rhs.y; return *this; }
		constexpr WbVec2& operator-=(const WbVec2& rhs) noexcept { x -= rhs.x; y -= rhs.y; return *this; }
		constexpr WbVec2& operator*=(float s) noexcept { x *= s; y *= s; return *this; }
		[[nodiscard]] bool operator==(const WbVec2&) const = default;

		[[nodiscard]] constexpr float LengthSq() const noexcept { return x * x + y * y; }
		[[nodiscard]] float Length() const noexcept { return std::sqrt(LengthSq()); }
		[[nodiscard]] WbVec2 Normalized() const noexcept
		{
			const float len = Length();
			return len > 1e-6f ? WbVec2{ x / len, y / len } : WbVec2{};
		}
		[[nodiscard]] static constexpr float Dot(const WbVec2& a, const WbVec2& b) noexcept { return a.x * b.x + a.y * b.y; }
		[[nodiscard]] static constexpr float Cross(const WbVec2& a, const WbVec2& b) noexcept { return a.x * b.y - a.y * b.x; }
		[[nodiscard]] static float Distance(const WbVec2& a, const WbVec2& b) noexcept { return (b - a).Length(); }
	};

	struct WbRect
	{
		float x = 0.0f;
		float y = 0.0f;
		float width = 0.0f;
		float height = 0.0f;

		[[nodiscard]] constexpr float Left() const noexcept { return x; }
		[[nodiscard]] constexpr float Top() const noexcept { return y; }
		[[nodiscard]] constexpr float Right() const noexcept { return x + width; }
		[[nodiscard]] constexpr float Bottom() const noexcept { return y + height; }
		[[nodiscard]] constexpr float CenterX() const noexcept { return x + width * 0.5f; }
		[[nodiscard]] constexpr float CenterY() const noexcept { return y + height * 0.5f; }
		[[nodiscard]] constexpr WbVec2 Center() const noexcept { return { CenterX(), CenterY() }; }
		[[nodiscard]] constexpr bool Empty() const noexcept { return width <= 0.0f || height <= 0.0f; }

		[[nodiscard]] constexpr WbRect Normalized() const noexcept
		{
			const float nx = width < 0.0f ? x + width : x;
			const float ny = height < 0.0f ? y + height : y;
			return { nx, ny, width < 0.0f ? -width : width, height < 0.0f ? -height : height };
		}

		[[nodiscard]] constexpr bool Contains(const WbVec2& p) const noexcept
		{
			const WbRect r = Normalized();
			return p.x >= r.x && p.x <= r.x + r.width && p.y >= r.y && p.y <= r.y + r.height;
		}

		[[nodiscard]] constexpr bool Intersects(const WbRect& other) const noexcept
		{
			const WbRect a = Normalized();
			const WbRect b = other.Normalized();
			return a.Left() <= b.Right() && a.Right() >= b.Left() &&
				a.Top() <= b.Bottom() && a.Bottom() >= b.Top();
		}

		[[nodiscard]] constexpr bool ContainsRect(const WbRect& other) const noexcept
		{
			const WbRect a = Normalized();
			const WbRect b = other.Normalized();
			return b.Left() >= a.Left() && b.Right() <= a.Right() &&
				b.Top() >= a.Top() && b.Bottom() <= a.Bottom();
		}

		[[nodiscard]] constexpr WbRect Union(const WbRect& other) const noexcept
		{
			if (Empty()) return other.Normalized();
			if (other.Empty()) return Normalized();
			const WbRect a = Normalized();
			const WbRect b = other.Normalized();
			const float l = (std::min)(a.Left(), b.Left());
			const float t = (std::min)(a.Top(), b.Top());
			const float r = (std::max)(a.Right(), b.Right());
			const float bt = (std::max)(a.Bottom(), b.Bottom());
			return { l, t, r - l, bt - t };
		}

		[[nodiscard]] constexpr WbRect Expand(float pad) const noexcept
		{
			const WbRect r = Normalized();
			return { r.x - pad, r.y - pad, r.width + pad * 2.0f, r.height + pad * 2.0f };
		}

		[[nodiscard]] static constexpr WbRect FromLTRB(float l, float t, float r, float b) noexcept
		{
			return WbRect{ l, t, r - l, b - t }.Normalized();
		}

		[[nodiscard]] bool operator==(const WbRect&) const = default;
	};

	struct WbColor
	{
		std::uint8_t r = 0;
		std::uint8_t g = 0;
		std::uint8_t b = 0;
		std::uint8_t a = 255;

		[[nodiscard]] static constexpr WbColor FromRgba(
			std::uint8_t r, std::uint8_t g, std::uint8_t b, std::uint8_t a = 255) noexcept
		{
			return { r, g, b, a };
		}

		[[nodiscard]] static constexpr WbColor FromRgbHex(std::uint32_t rgb, std::uint8_t a = 255) noexcept
		{
			return {
				static_cast<std::uint8_t>((rgb >> 16) & 0xFFu),
				static_cast<std::uint8_t>((rgb >> 8) & 0xFFu),
				static_cast<std::uint8_t>(rgb & 0xFFu),
				a
			};
		}

		[[nodiscard]] static constexpr WbColor FromArgbHex(std::uint32_t argb) noexcept
		{
			return {
				static_cast<std::uint8_t>((argb >> 16) & 0xFFu),
				static_cast<std::uint8_t>((argb >> 8) & 0xFFu),
				static_cast<std::uint8_t>(argb & 0xFFu),
				static_cast<std::uint8_t>((argb >> 24) & 0xFFu)
			};
		}

		[[nodiscard]] constexpr std::uint32_t ToRgbHex() const noexcept
		{
			return (static_cast<std::uint32_t>(r) << 16) |
				(static_cast<std::uint32_t>(g) << 8) |
				static_cast<std::uint32_t>(b);
		}

		[[nodiscard]] constexpr std::uint32_t ToArgbHex() const noexcept
		{
			return (static_cast<std::uint32_t>(a) << 24) | ToRgbHex();
		}

		[[nodiscard]] constexpr std::uint32_t ToRgbaHex() const noexcept
		{
			return (ToRgbHex() << 8) | static_cast<std::uint32_t>(a);
		}

		[[nodiscard]] constexpr WbColor WithAlpha(std::uint8_t newAlpha) const noexcept
		{
			return { r, g, b, newAlpha };
		}

		[[nodiscard]] WbColor WithOpacity(float opacity) const noexcept
		{
			const float clamped = std::clamp(opacity, 0.0f, 1.0f);
			return { r, g, b, static_cast<std::uint8_t>(std::lround(static_cast<float>(a) * clamped)) };
		}

		[[nodiscard]] constexpr bool IsLight() const noexcept
		{
			const float lum = 0.299f * static_cast<float>(r) +
				0.587f * static_cast<float>(g) +
				0.114f * static_cast<float>(b);
			return lum >= 145.0f;
		}

		[[nodiscard]] bool operator==(const WbColor&) const = default;

		[[nodiscard]] static constexpr WbColor Transparent() noexcept { return { 0, 0, 0, 0 }; }
		[[nodiscard]] static constexpr WbColor Black() noexcept { return { 0, 0, 0, 255 }; }
		[[nodiscard]] static constexpr WbColor White() noexcept { return { 255, 255, 255, 255 }; }
		[[nodiscard]] static constexpr WbColor Red() noexcept { return { 229, 57, 53, 255 }; }
		[[nodiscard]] static constexpr WbColor Blue() noexcept { return { 47, 128, 237, 255 }; }
		[[nodiscard]] static constexpr WbColor Green() noexcept { return { 46, 160, 67, 255 }; }
		[[nodiscard]] static constexpr WbColor Yellow() noexcept { return { 250, 204, 21, 255 }; }
		[[nodiscard]] static constexpr WbColor Orange() noexcept { return { 249, 115, 22, 255 }; }
		[[nodiscard]] static constexpr WbColor Purple() noexcept { return { 139, 92, 246, 255 }; }
		[[nodiscard]] static constexpr WbColor Cyan() noexcept { return { 6, 182, 212, 255 }; }
		[[nodiscard]] static constexpr WbColor Magenta() noexcept { return { 236, 72, 153, 255 }; }
		[[nodiscard]] static constexpr WbColor Gray() noexcept { return { 128, 134, 139, 255 }; }
		[[nodiscard]] static constexpr WbColor StickyYellow() noexcept { return { 255, 243, 163, 255 }; }
		[[nodiscard]] static constexpr WbColor DarkBoard() noexcept { return { 30, 56, 45, 255 }; }
	};

	// Affine 2D transform: local -> scale(scaleX, scaleY) -> rotate(rotationRad) -> translate(tx, ty).
	struct WbTransform
	{
		float tx = 0.0f;
		float ty = 0.0f;
		float scaleX = 1.0f;
		float scaleY = 1.0f;
		float rotationRad = 0.0f;

		[[nodiscard]] static constexpr WbTransform Identity() noexcept { return {}; }

		[[nodiscard]] WbVec2 TransformPoint(const WbVec2& local) const noexcept
		{
			const float sx = local.x * scaleX;
			const float sy = local.y * scaleY;
			const float c = std::cos(rotationRad);
			const float s = std::sin(rotationRad);
			return { sx * c - sy * s + tx, sx * s + sy * c + ty };
		}

		[[nodiscard]] WbVec2 InverseTransformPoint(const WbVec2& world) const noexcept
		{
			const float dx = world.x - tx;
			const float dy = world.y - ty;
			const float c = std::cos(rotationRad);
			const float s = std::sin(rotationRad);
			const float rx = dx * c + dy * s;
			const float ry = -dx * s + dy * c;
			const float invX = std::fabs(scaleX) > 1e-6f ? (1.0f / scaleX) : 0.0f;
			const float invY = std::fabs(scaleY) > 1e-6f ? (1.0f / scaleY) : 0.0f;
			return { rx * invX, ry * invY };
		}

		[[nodiscard]] WbVec2 TransformVector(const WbVec2& v) const noexcept
		{
			const float sx = v.x * scaleX;
			const float sy = v.y * scaleY;
			const float c = std::cos(rotationRad);
			const float s = std::sin(rotationRad);
			return { sx * c - sy * s, sx * s + sy * c };
		}

		[[nodiscard]] bool operator==(const WbTransform&) const = default;
	};

	enum class WbObjectKind : std::uint8_t
	{
		StrokeGroup = 0,
		Shape,
		Image,
		Text,
		StickyNote,
		MindMap,
		Mask,
		Group
	};

	enum class WbExtendedPattern : std::uint8_t
	{
		Blank = 0,
		Dots,
		Grid,
		RuledLines,
		TianZiGe,
		MiZiGe,
		PinyinGrid,
		EnglishFourLine,
		MusicStaff,
		CoordinateAxes,
		IsometricDots
	};

	enum class WbPenStyle : std::uint8_t
	{
		Ballpoint = 0,
		Highlighter,
		Brush,
		Dashed,
		SmartPen
	};

	struct WbStrokePoint
	{
		float x = 0.0f;
		float y = 0.0f;
		float pressure = 1.0f;
		float timeSec = 0.0f;

		[[nodiscard]] bool operator==(const WbStrokePoint&) const = default;
	};

	struct WbStrokeData
	{
		WbPenStyle style = WbPenStyle::Ballpoint;
		WbColor color = WbColor::Black();
		float baseWidth = 3.0f;
		float opacity = 1.0f;
		bool smoothed = true;
		std::vector<WbStrokePoint> points;

		[[nodiscard]] bool operator==(const WbStrokeData&) const = default;
	};

	enum class WbShapeKind : std::uint8_t
	{
		Line = 0,
		DashedLine,
		Arrow,
		DoubleArrow,
		Rect,
		RoundRect,
		Circle,
		Ellipse,
		Triangle,
		RightTriangle,
		IsoscelesTriangle,
		Diamond,
		Parallelogram,
		Trapezoid,
		RegularPolygon,
		Star5,
		FunctionPlot,
		SolidCube,
		SolidCuboid,
		SolidCylinder,
		SolidCone,
		SolidPyramid,
		SolidPrism,
		SolidSphere
	};

	enum class WbFunctionKind : std::uint8_t
	{
		Linear = 0,
		Quadratic,
		Cubic,
		Sine,
		Cosine,
		Tangent,
		Reciprocal,
		Exponential,
		Logarithm
	};

	enum class WbShapeAuxiliaryFlag : std::uint32_t
	{
		None = 0,
		ShowAxes = 1u << 0,
		ShowGrid = 1u << 1,
		ShowLabels = 1u << 2,
		ShowHiddenEdges = 1u << 3,
		ShowRightAngleMark = 1u << 4,
		ShowDiagonals = 1u << 5,
		ShowHeightLine = 1u << 6,
		Perspective3D = 1u << 7
	};

	struct WbShapeData
	{
		WbShapeKind kind = WbShapeKind::Rect;
		WbColor fillColor = WbColor::Transparent();
		WbColor strokeColor = WbColor::Black();
		float strokeWidth = 2.0f;
		bool dashed = false;
		float cornerRadius = 12.0f;
		int sides = 6;
		float trapezoidTopRatio = 0.55f;
		float skewRatio = 0.2f;
		WbFunctionKind functionKind = WbFunctionKind::Linear;
		float fnA = 1.0f;
		float fnB = 0.0f;
		float fnC = 0.0f;
		float domainMin = -5.0f;
		float domainMax = 5.0f;
		float yaw = 0.45f;
		float pitch = 0.35f;
		float roll = 0.0f;
		std::uint32_t auxiliaryFlags =
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowAxes) |
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowHiddenEdges);

		[[nodiscard]] bool operator==(const WbShapeData&) const = default;
	};

	struct WbImageData
	{
		WbId assetId = kWbInvalidId;
		int pixelWidth = 0;
		int pixelHeight = 0;
		WbRect cropRect{ 0.0f, 0.0f, 1.0f, 1.0f };
		float opacity = 1.0f;
		bool flipX = false;
		bool flipY = false;

		[[nodiscard]] bool operator==(const WbImageData&) const = default;
	};

	enum class WbTextAlign : std::uint8_t
	{
		Left = 0,
		Center,
		Right
	};

	struct WbTextStyle
	{
		std::string fontFamily = "Microsoft YaHei UI";
		float fontSize = 24.0f;
		bool bold = false;
		bool italic = false;
		bool underline = false;
		WbTextAlign align = WbTextAlign::Left;
		WbColor textColor = WbColor::Black();
		WbColor bgColor = WbColor::Transparent();
		WbColor borderColor = WbColor::Transparent();
		float borderWidth = 0.0f;
		float padding = 8.0f;
		bool wordWrap = true;

		[[nodiscard]] bool operator==(const WbTextStyle&) const = default;
	};

	struct WbTextData
	{
		std::string text;
		WbTextStyle style;

		[[nodiscard]] bool operator==(const WbTextData&) const = default;
	};

	enum class WbMindMapLayout : std::uint8_t
	{
		TreeRight = 0,
		MindMapRadial,
		OrgChartDown
	};

	struct WbMindMapNode
	{
		WbId id = kWbInvalidId;
		WbId parentId = kWbInvalidId;
		std::string text;
		WbColor color = WbColor::Blue();
		WbColor textColor = WbColor::White();
		bool collapsed = false;
		WbRect rect{};

		[[nodiscard]] bool operator==(const WbMindMapNode&) const = default;
	};

	struct WbMindMapData
	{
		WbMindMapLayout layout = WbMindMapLayout::MindMapRadial;
		WbId rootId = kWbInvalidId;
		float hGap = 48.0f;
		float vGap = 18.0f;
		std::vector<WbMindMapNode> nodes;

		[[nodiscard]] bool operator==(const WbMindMapData&) const = default;
	};

	struct WbMaskData
	{
		WbRect bounds{ 0.0f, 0.0f, 320.0f, 180.0f };
		int gridW = 0;
		int gridH = 0;
		// Row-major gridW * gridH; 255 = covered, 0 = revealed.
		std::vector<std::uint8_t> alpha;
		WbColor color = WbColor::FromRgbHex(0x5B6472);
		std::string label;

		[[nodiscard]] bool operator==(const WbMaskData&) const = default;
	};

	struct WbObject
	{
		WbId id = kWbInvalidId;
		WbObjectKind kind = WbObjectKind::Shape;
		std::int32_t zOrder = 0;
		WbId groupId = kWbInvalidId;
		WbId parentId = kWbInvalidId;
		bool locked = false;
		bool hidden = false;
		bool infiniteClone = false;
		float opacity = 1.0f;
		std::string name;
		WbTransform transform;
		WbRect localBounds;

		// Payload fields (active payload determined by kind).
		std::vector<WbStrokeData> strokes;
		WbShapeData shape;
		WbImageData image;
		WbTextData text;
		WbMindMapData mindMap;
		WbMaskData mask;

		[[nodiscard]] std::array<WbVec2, 4> WorldCorners() const noexcept
		{
			const WbRect r = localBounds.Normalized();
			return {
				transform.TransformPoint({ r.Left(), r.Top() }),
				transform.TransformPoint({ r.Right(), r.Top() }),
				transform.TransformPoint({ r.Right(), r.Bottom() }),
				transform.TransformPoint({ r.Left(), r.Bottom() })
			};
		}

		[[nodiscard]] WbRect WorldBounds() const noexcept
		{
			const auto corners = WorldCorners();
			float minX = corners[0].x;
			float maxX = corners[0].x;
			float minY = corners[0].y;
			float maxY = corners[0].y;
			for (std::size_t i = 1; i < corners.size(); ++i)
			{
				minX = (std::min)(minX, corners[i].x);
				maxX = (std::max)(maxX, corners[i].x);
				minY = (std::min)(minY, corners[i].y);
				maxY = (std::max)(maxY, corners[i].y);
			}
			return { minX, minY, maxX - minX, maxY - minY };
		}

		[[nodiscard]] bool operator==(const WbObject&) const = default;
	};

	struct WbPage
	{
		WbId id = kWbInvalidId;
		std::string name;
		WbColor bgColor = WbColor::White();
		WbExtendedPattern pattern = WbExtendedPattern::Blank;
		WbColor patternColor = WbColor::FromRgba(0, 0, 0, 46);
		WbId bgImageAssetId = kWbInvalidId;
		float bgImageOpacity = 1.0f;
		std::vector<WbObject> objects;
		double viewportX = 0.0;
		double viewportY = 0.0;
		float zoom = 1.0f;

		[[nodiscard]] bool operator==(const WbPage&) const = default;
	};

	struct WbAsset
	{
		WbId id = kWbInvalidId;
		std::string mimeType;
		std::string name;
		std::vector<std::uint8_t> bytes;
		std::uint64_t contentHash = 0;

		[[nodiscard]] bool operator==(const WbAsset&) const = default;
	};

	struct WbDocument
	{
		std::uint32_t schemaVersion = kWbSchemaVersion;
		std::string title = "Untitled";
		std::size_t activePageIndex = 0;
		std::vector<WbPage> pages;
		std::vector<WbAsset> assets;
		WbId nextId = 1;

		[[nodiscard]] bool operator==(const WbDocument&) const = default;
	};

	enum class WbZOrderOp : std::uint8_t
	{
		BringToFront = 0,
		SendToBack,
		BringForward,
		SendBackward
	};

	enum class WbAlignOp : std::uint8_t
	{
		Left = 0,
		CenterX,
		Right,
		Top,
		CenterY,
		Bottom
	};

	enum class WbDistributeAxis : std::uint8_t
	{
		Horizontal = 0,
		Vertical
	};
}

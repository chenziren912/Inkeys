#pragma once

#include "WhiteboardPro.Types.h"

#include <cstddef>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace Inkeys::WhiteboardPro
{
	// ---------------- Curtain ----------------
	enum class WbCurtainEdge : std::uint8_t
	{
		None = 0,
		Top,
		Bottom,
		Left,
		Right
	};

	struct WbCurtain
	{
		bool active = false;
		// Fraction [0..1] of the canvas covered inward from each edge.
		float topInset = 0.0f;
		float bottomInset = 0.0f;
		float leftInset = 0.0f;
		float rightInset = 0.0f;
		bool peekMode = false;
		float peekOpacity = 0.45f;
		WbColor color = WbColor::FromRgbHex(0x2B3440);

		void Open() noexcept;   // Fully reveals canvas (all insets = 0)
		void Reset() noexcept;  // Covers full canvas (active = true, topInset = 1.0)
		void TogglePeek() noexcept;
		void SetEdgeInset(WbCurtainEdge edge, float ratio) noexcept;
		void DragEdgeByNormalized(WbCurtainEdge edge, float deltaNorm) noexcept;

		[[nodiscard]] float EffectiveOpacity() const noexcept;
		[[nodiscard]] WbRect ApertureRect(const WbRect& canvasRect) const noexcept;
		[[nodiscard]] std::vector<WbRect> CoveredRects(const WbRect& canvasRect) const;
		[[nodiscard]] WbCurtainEdge HitTestEdge(
			const WbRect& canvasRect,
			const WbVec2& pt,
			float handleThicknessPx = 18.0f) const noexcept;
	};

	// ---------------- Spotlight ----------------
	enum class WbSpotlightShape : std::uint8_t
	{
		Circle = 0,
		Rect = 1
	};

	enum class WbSpotlightHit : std::uint8_t
	{
		None = 0,
		Move,
		ResizeLeft,
		ResizeRight,
		ResizeTop,
		ResizeBottom,
		ResizeRadius
	};

	struct WbSpotlight
	{
		bool active = false;
		WbSpotlightShape shape = WbSpotlightShape::Circle;
		WbVec2 center{ 640.0f, 360.0f };
		float radiusPx = 140.0f;
		float rectWidthPx = 320.0f;
		float rectHeightPx = 200.0f;
		float dimOpacity = 0.72f; // Clamped to [0.2, 0.95]

		void SetDimOpacity(float opacity) noexcept;
		void SetRadius(float newRadiusPx) noexcept;
		void SetRectSize(float widthPx, float heightPx) noexcept;
		void ToggleShape() noexcept;
		void MoveTo(const WbVec2& newCenter) noexcept;

		[[nodiscard]] WbRect ApertureRect() const noexcept;
		[[nodiscard]] bool IsPointInsideAperture(const WbVec2& pt) const noexcept;
		[[nodiscard]] WbSpotlightHit HitTest(const WbVec2& pt, float edgeTolerancePx = 14.0f) const noexcept;
		void ApplyDrag(WbSpotlightHit hit, const WbVec2& delta) noexcept;
	};

	// ---------------- Magnifier ----------------
	enum class WbMagnifierShape : std::uint8_t
	{
		Circle = 0,
		Square = 1
	};

	struct WbMagnifier
	{
		bool active = false;
		WbMagnifierShape shape = WbMagnifierShape::Circle;
		WbVec2 center{ 640.0f, 360.0f };
		float radiusPx = 130.0f;
		float zoom = 2.0f; // Clamped to [1.5, 4.0]

		void SetZoom(float newZoom) noexcept;
		void AdjustZoomByWheel(float wheelSteps, float stepPerNotch = 0.25f) noexcept;
		void SetRadius(float newRadiusPx) noexcept;
		void ToggleShape() noexcept;
		void MoveBy(const WbVec2& delta) noexcept;

		[[nodiscard]] WbRect LensRect() const noexcept;
		[[nodiscard]] WbRect SourceRect() const noexcept;
		[[nodiscard]] bool ContainsPoint(const WbVec2& pt) const noexcept;
	};

	// ---------------- Scratch Mask Helpers ----------------
	namespace WbScratchMask
	{
		void InitMask(
			WbMaskData& mask,
			const WbRect& bounds,
			int gridW = 64,
			int gridH = 36,
			WbColor color = WbColor::FromRgbHex(0x5B6472),
			std::string label = "Scratch");

		bool EraseCircle(
			WbMaskData& mask,
			const WbVec2& worldCenter,
			float radiusWorld,
			bool softEdge = true) noexcept;

		bool RestoreCircle(
			WbMaskData& mask,
			const WbVec2& worldCenter,
			float radiusWorld,
			bool softEdge = true) noexcept;

		void RevealAll(WbMaskData& mask) noexcept;
		void CoverAll(WbMaskData& mask) noexcept;
		[[nodiscard]] float RevealedRatio(const WbMaskData& mask) noexcept;
		[[nodiscard]] std::uint8_t SampleAlphaAt(const WbMaskData& mask, const WbVec2& worldPt) noexcept;
	}

	// ---------------- Board-in-Board (Mini-Blackboard) ----------------
	struct WbMiniBoardPage
	{
		std::vector<WbStrokeData> strokes;
		std::vector<std::vector<WbStrokeData>> undoStack;
		std::vector<std::vector<WbStrokeData>> redoStack;
	};

	enum class WbMiniBoardHit : std::uint8_t
	{
		None = 0,
		TitleBar,
		Canvas,
		ResizeSE,
		CloseButton,
		MinimizeButton,
		AddPageButton,
		PrevPageButton,
		NextPageButton,
		ClearButton,
		StampButton
	};

	struct WbMiniBoard
	{
		WbId id = kWbInvalidId;
		std::string title = "Mini Board";
		WbRect rect{ 120.0f, 120.0f, 460.0f, 320.0f };
		bool minimized = false;
		WbColor bgColor = WbColor::DarkBoard();
		WbExtendedPattern pattern = WbExtendedPattern::Blank;
		std::size_t activePage = 0;
		std::vector<WbMiniBoardPage> pages{ WbMiniBoardPage{} };
		WbColor penColor = WbColor::White();
		float penWidth = 3.0f;
		bool eraserMode = false;

		[[nodiscard]] WbMiniBoardPage& CurrentPage();
		[[nodiscard]] const WbMiniBoardPage& CurrentPage() const;
		std::size_t AddPage();
		bool SwitchPage(std::size_t index) noexcept;
		bool NextPage() noexcept;
		bool PrevPage() noexcept;

		void AddStroke(WbStrokeData stroke);
		void ClearCurrentPage();
		bool Undo();
		bool Redo();
		[[nodiscard]] bool CanUndo() const noexcept;
		[[nodiscard]] bool CanRedo() const noexcept;

		void ToggleMinimized() noexcept;
		void MoveBy(const WbVec2& delta) noexcept;
		void ResizeTo(float widthPx, float heightPx) noexcept;
		[[nodiscard]] WbRect CanvasRect(float titleBarHeightPx = 32.0f) const noexcept;
		[[nodiscard]] WbMiniBoardHit HitTest(const WbVec2& pt, float titleBarHeightPx = 32.0f) const noexcept;

		[[nodiscard]] WbObject ExportStampObject(
			WbId newObjectId,
			const WbVec2& targetWorldPos,
			float targetWidth = 460.0f,
			float titleBarHeightPx = 32.0f) const;
	};

	class WbBoardInBoardManager
	{
	public:
		WbMiniBoard& AddBoard(
			std::string title = "Mini Board",
			const WbRect& rect = { 120.0f, 120.0f, 460.0f, 320.0f },
			WbColor bgColor = WbColor::DarkBoard());
		bool RemoveBoard(WbId id);
		[[nodiscard]] WbMiniBoard* FindBoard(WbId id) noexcept;
		[[nodiscard]] const WbMiniBoard* FindBoard(WbId id) const noexcept;
		bool BringToFront(WbId id);
		void Clear() noexcept;

		[[nodiscard]] const std::vector<WbMiniBoard>& Boards() const noexcept { return boards_; }
		[[nodiscard]] std::vector<WbMiniBoard>& Boards() noexcept { return boards_; }
		[[nodiscard]] WbId ActiveBoardId() const noexcept { return activeBoardId_; }

	private:
		std::vector<WbMiniBoard> boards_;
		WbId nextId_ = 1;
		WbId activeBoardId_ = kWbInvalidId;
	};

	// ---------------- Timer / Stopwatch ----------------
	enum class WbTimerMode : std::uint8_t
	{
		Countdown = 0,
		Stopwatch = 1
	};

	class WbClassroomTimer
	{
	public:
		void SetCountdown(double totalSeconds) noexcept;
		void SetStopwatch() noexcept;
		void Start() noexcept;
		void Pause() noexcept;
		void ToggleStartPause() noexcept;
		void Reset() noexcept;
		// Returns true only on the edge transition when a countdown hits zero.
		bool Tick(double dtSec) noexcept;

		[[nodiscard]] WbTimerMode Mode() const noexcept { return mode_; }
		[[nodiscard]] bool IsRunning() const noexcept { return running_; }
		[[nodiscard]] bool IsAlarmTriggered() const noexcept { return alarmTriggered_; }
		[[nodiscard]] double InitialSeconds() const noexcept { return initialSeconds_; }
		[[nodiscard]] double RemainingSeconds() const noexcept { return remainingSeconds_; }
		[[nodiscard]] double ElapsedSeconds() const noexcept { return elapsedSeconds_; }
		[[nodiscard]] std::string Formatted() const;

	private:
		WbTimerMode mode_ = WbTimerMode::Countdown;
		bool running_ = false;
		bool alarmTriggered_ = false;
		double initialSeconds_ = 300.0;
		double remainingSeconds_ = 300.0;
		double elapsedSeconds_ = 0.0;
	};

	// ---------------- Random Roll Call ----------------
	class WbRandomRollCall
	{
	public:
		WbRandomRollCall();
		void Seed(std::uint64_t seed) noexcept;
		void SetRosterFromText(const std::string& utf8Text);
		void SetRoster(std::vector<std::string> names);
		void ResetPool();

		std::vector<std::string> Draw(std::size_t count = 1);

		[[nodiscard]] const std::vector<std::string>& Roster() const noexcept { return roster_; }
		[[nodiscard]] std::size_t RemainingCount() const noexcept { return pool_.size(); }
		[[nodiscard]] const std::vector<std::string>& RecentHistory() const noexcept { return history_; }
		[[nodiscard]] std::size_t CycleCount() const noexcept { return cycleCount_; }

	private:
		void RefillPool(const std::string& avoidFirst);

		std::mt19937_64 rng_;
		std::vector<std::string> roster_;
		std::vector<std::string> pool_;
		std::vector<std::string> history_;
		std::size_t cycleCount_ = 0;
		std::size_t maxHistory_ = 50;
	};

	// ---------------- Dice & Lot Draw ----------------
	class WbDiceRoller
	{
	public:
		WbDiceRoller();
		void Seed(std::uint64_t seed) noexcept;
		void SetDiceCount(int count) noexcept;
		void SetSides(int sides) noexcept;
		std::vector<int> Roll();

		[[nodiscard]] int DiceCount() const noexcept { return diceCount_; }
		[[nodiscard]] int Sides() const noexcept { return sides_; }
		[[nodiscard]] const std::vector<int>& LastValues() const noexcept { return lastValues_; }
		[[nodiscard]] int LastSum() const noexcept { return lastSum_; }

	private:
		std::mt19937_64 rng_;
		int diceCount_ = 1;
		int sides_ = 6;
		std::vector<int> lastValues_{ 1 };
		int lastSum_ = 1;
	};

	class WbLotDraw
	{
	public:
		WbLotDraw();
		void Seed(std::uint64_t seed) noexcept;
		void SetOptionsFromText(const std::string& utf8Text);
		void SetOptions(std::vector<std::string> options);
		void SetRemoveAfterDraw(bool removeAfterDraw) noexcept;
		void ResetPool();

		std::string DrawOne();

		[[nodiscard]] const std::vector<std::string>& Options() const noexcept { return options_; }
		[[nodiscard]] std::size_t RemainingCount() const noexcept { return removeAfterDraw_ ? pool_.size() : options_.size(); }
		[[nodiscard]] int LastIndex() const noexcept { return lastIndex_; }
		[[nodiscard]] const std::string& LastResult() const noexcept { return lastResult_; }
		[[nodiscard]] const std::vector<std::string>& History() const noexcept { return history_; }
		[[nodiscard]] bool RemoveAfterDraw() const noexcept { return removeAfterDraw_; }

	private:
		std::mt19937_64 rng_;
		std::vector<std::string> options_;
		std::vector<std::size_t> pool_;
		std::vector<std::string> history_;
		bool removeAfterDraw_ = false;
		int lastIndex_ = -1;
		std::string lastResult_;
	};

	// ---------------- MindMap Layout Engine ----------------
	struct WbMindMapEdge
	{
		WbId parentId = kWbInvalidId;
		WbId childId = kWbInvalidId;
		WbVec2 p0;
		WbVec2 c1;
		WbVec2 c2;
		WbVec2 p3;
	};

	struct WbMindMapLayoutResult
	{
		std::vector<WbMindMapEdge> edges;
		std::vector<WbId> visibleNodeIds;
		WbRect boundingBox;
	};

	namespace WbMindMapEngine
	{
		[[nodiscard]] WbId AllocateNodeId(const WbMindMapData& map) noexcept;
		void InitDefaultMap(WbMindMapData& map, const std::string& rootText = "Central Topic", WbId rootId = 1);

		[[nodiscard]] WbMindMapNode* FindNode(WbMindMapData& map, WbId id) noexcept;
		[[nodiscard]] const WbMindMapNode* FindNode(const WbMindMapData& map, WbId id) noexcept;

		WbId AddChild(
			WbMindMapData& map,
			WbId parentId,
			const std::string& text,
			WbId explicitId = kWbInvalidId);
		WbId AddSibling(
			WbMindMapData& map,
			WbId nodeId,
			const std::string& text,
			WbId explicitId = kWbInvalidId);
		std::size_t DeleteSubtree(WbMindMapData& map, WbId nodeId);
		bool ToggleCollapse(WbMindMapData& map, WbId nodeId) noexcept;
		bool MoveNode(WbMindMapData& map, WbId nodeId, WbId newParentId);

		[[nodiscard]] WbMindMapLayoutResult ComputeLayout(
			WbMindMapData& map,
			const WbVec2& rootCenter = { 0.0f, 0.0f },
			float minNodeWidth = 110.0f,
			float nodeHeight = 44.0f);
	}
}

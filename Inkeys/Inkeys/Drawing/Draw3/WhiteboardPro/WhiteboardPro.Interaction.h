#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "WhiteboardPro.Document.h"
#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	enum class WbToolMode : std::uint8_t
	{
		Select = 0,
		Lasso,
		Pan,
		Pen,
		Highlighter,
		Brush,
		EraserPoint,
		EraserArea,
		EraserStroke,
		MaskBrush,
		MaskRect,
		Shape,
		Text,
		StickyNote,
		MindMap,
		Ruler,
		SetSquare,
		Protractor,
		Compass,
		Spotlight,
		Curtain,
		Magnifier
	};

	[[nodiscard]] constexpr bool IsDrawingTool(WbToolMode mode) noexcept
	{
		return mode == WbToolMode::Pen ||
			mode == WbToolMode::Highlighter ||
			mode == WbToolMode::Brush;
	}

	[[nodiscard]] constexpr bool IsEraserTool(WbToolMode mode) noexcept
	{
		return mode == WbToolMode::EraserPoint ||
			mode == WbToolMode::EraserArea ||
			mode == WbToolMode::EraserStroke;
	}

	[[nodiscard]] constexpr bool IsMaskTool(WbToolMode mode) noexcept
	{
		return mode == WbToolMode::MaskBrush ||
			mode == WbToolMode::MaskRect;
	}

	[[nodiscard]] constexpr bool IsSubjectTool(WbToolMode mode) noexcept
	{
		return mode == WbToolMode::Ruler ||
			mode == WbToolMode::SetSquare ||
			mode == WbToolMode::Protractor ||
			mode == WbToolMode::Compass;
	}

	[[nodiscard]] constexpr bool IsClassroomOverlayTool(WbToolMode mode) noexcept
	{
		return mode == WbToolMode::Spotlight ||
			mode == WbToolMode::Curtain ||
			mode == WbToolMode::Magnifier;
	}

	// Screen coordinate mapping: screen = world * zoom + (panX, panY).
	struct WbViewport
	{
		static constexpr float kMinZoom = 0.1f;
		static constexpr float kMaxZoom = 8.0f;

		double panX = 0.0;
		double panY = 0.0;
		float zoom = 1.0f;

		[[nodiscard]] static float ClampZoom(float value) noexcept;

		[[nodiscard]] WbVec2 ScreenToWorld(WbVec2 screen) const noexcept;
		[[nodiscard]] WbVec2 WorldToScreen(WbVec2 world) const noexcept;
		[[nodiscard]] WbRect ScreenRectToWorld(WbRect screenRect) const noexcept;
		[[nodiscard]] WbRect WorldRectToScreen(WbRect worldRect) const noexcept;

		void SetZoom(float newZoom) noexcept;
		void ZoomAtPoint(WbVec2 screenAnchor, float newZoom) noexcept;
		void ZoomBy(WbVec2 screenAnchor, float factor) noexcept;
		void PanBy(double screenDx, double screenDy) noexcept;
		void CenterOnWorld(WbVec2 worldCenter, float viewWidth, float viewHeight) noexcept;
		void FitBounds(WbRect worldBounds, float viewWidth, float viewHeight, float paddingPx = 32.0f) noexcept;
		void Reset100(bool resetPan = true) noexcept;
		void Reset100Centered(WbVec2 worldCenter, float viewWidth, float viewHeight) noexcept;

		void SaveToPage(WbPage& page) const noexcept;
		void LoadFromPage(const WbPage& page) noexcept;

		[[nodiscard]] bool operator==(const WbViewport&) const = default;
	};

	struct WbTouchPoint
	{
		std::uint32_t id = 0;
		WbVec2 screenPos{};
	};

	class WbMultiTouchState
	{
	public:
		bool PointerDown(std::uint32_t id, WbVec2 screenPos);
		// Returns true when a two-finger pinch-zoom / pan gesture updated viewport.
		bool PointerMove(std::uint32_t id, WbVec2 screenPos, WbViewport& viewport);
		bool PointerUp(std::uint32_t id);
		void Reset() noexcept;

		[[nodiscard]] std::size_t ActiveCount() const noexcept { return contacts_.size(); }
		[[nodiscard]] bool IsPinching() const noexcept { return contacts_.size() >= 2; }
		[[nodiscard]] bool HasContact(std::uint32_t id) const noexcept;

	private:
		void RebaselineGesture() noexcept;

		std::vector<WbTouchPoint> contacts_;
		bool gestureActive_ = false;
		WbVec2 lastMidpoint_{};
		float lastDistance_ = 0.0f;
	};

	enum class WbMarqueeMode : std::uint8_t
	{
		Intersect = 0,
		Enclose
	};

	enum class WbHandleKind : std::uint8_t
	{
		None = 0,
		NW,
		N,
		NE,
		E,
		SE,
		S,
		SW,
		W,
		Rotate
	};

	enum class WbDragMode : std::uint8_t
	{
		None = 0,
		Move,
		Resize,
		Rotate,
		Marquee,
		Lasso,
		Pan
	};

	struct WbPointerModifiers
	{
		bool shift = false;
		bool ctrl = false;
		bool alt = false;
	};

	struct WbPointerInput
	{
		WbVec2 screenPos{};
		double timeSec = 0.0;
		WbPointerModifiers mods{};
		bool primaryButton = true;
		bool middleButton = false;
	};

	enum class WbInteractionEventKind : std::uint8_t
	{
		None = 0,
		SelectionChanged,
		ObjectsChanged,
		ViewportChanged,
		RequestInlineEdit,
		ToolActionRequested,
		InfiniteCloneSpawned
	};

	struct WbInteractionEvent
	{
		WbInteractionEventKind kind = WbInteractionEventKind::None;
		WbId objectId = kWbInvalidId;
		WbId mindMapNodeId = kWbInvalidId;
		WbVec2 worldPos{};
		bool handled = false;
	};

	struct WbOrientedBox
	{
		WbRect localBounds{};
		WbTransform transform{};
		std::array<WbVec2, 4> corners{};
		bool valid = false;
	};

	struct WbHandleInfo
	{
		WbHandleKind kind = WbHandleKind::None;
		WbVec2 worldPos{};
		WbVec2 screenPos{};
	};

	struct WbSnapGuide
	{
		bool vertical = true;
		float position = 0.0f;
		float spanStart = 0.0f;
		float spanEnd = 0.0f;
		bool isGrid = false;
	};

	struct WbSnapOptions
	{
		bool enabled = true;
		bool snapToObjects = true;
		bool snapToGrid = false;
		float gridStep = 20.0f;
		float thresholdPx = 6.0f;
	};

	struct WbSnapResult
	{
		WbVec2 snappedDelta{};
		bool snappedX = false;
		bool snappedY = false;
		std::vector<WbSnapGuide> guides;
	};

	struct WbHitTestOptions
	{
		bool includeLocked = false;
		bool includeHidden = false;
		bool hitHollowShapeInterior = true;
		float tolerancePx = 6.0f;
	};

	struct WbHitResult
	{
		WbId objectId = kWbInvalidId;
		WbId mindMapNodeId = kWbInvalidId;
		bool hitLocked = false;
		WbVec2 worldPoint{};

		[[nodiscard]] bool Hit() const noexcept { return objectId != kWbInvalidId; }
	};

	// Geometry helpers.
	[[nodiscard]] float PointToSegmentDistance(WbVec2 p, WbVec2 a, WbVec2 b) noexcept;
	[[nodiscard]] bool SegmentsIntersect(WbVec2 a, WbVec2 b, WbVec2 c, WbVec2 d) noexcept;
	[[nodiscard]] bool PointInPolygon(WbVec2 point, const std::vector<WbVec2>& polygon) noexcept;
	[[nodiscard]] bool PointInPolygon(WbVec2 point, const WbVec2* vertices, std::size_t count) noexcept;
	[[nodiscard]] bool RectIntersectsQuad(WbRect rect, const std::array<WbVec2, 4>& quad) noexcept;
	[[nodiscard]] bool PolygonIntersectsRect(const std::vector<WbVec2>& polygon, WbRect rect) noexcept;
	[[nodiscard]] bool PolygonIntersectsObject(const std::vector<WbVec2>& polygon, const WbObject& obj) noexcept;

	// Shape local vertices (for polygon hit testing / geometry reuse).
	[[nodiscard]] std::vector<WbVec2> BuildShapeLocalPolygon(const WbShapeData& shape, WbRect localBounds);

	// Exact inverse-transform object & page hit testing.
	[[nodiscard]] bool HitTestObject(
		const WbObject& obj,
		WbVec2 worldPoint,
		float zoom,
		const WbHitTestOptions& options = {},
		WbId* outMindMapNodeId = nullptr);

	[[nodiscard]] WbHitResult HitTestPage(
		const WbPage& page,
		WbVec2 worldPoint,
		float zoom,
		const WbHitTestOptions& options = {});

	// Transform handle geometry & hit testing (screen-space zoom-invariant radius).
	[[nodiscard]] std::array<WbHandleInfo, 9> GetTransformHandles(
		const WbOrientedBox& box,
		const WbViewport& viewport,
		float rotateHandleOffsetPx = 28.0f) noexcept;

	[[nodiscard]] WbHandleKind HitTestTransformHandles(
		const WbOrientedBox& box,
		WbVec2 screenPoint,
		const WbViewport& viewport,
		float handleRadiusPx = 10.0f,
		float rotateHandleOffsetPx = 28.0f) noexcept;

	// Smart alignment & optional grid snap guide computation.
	[[nodiscard]] WbSnapResult ComputeSmartSnap(
		WbRect movingBounds,
		const std::vector<WbRect>& candidateBounds,
		float zoom,
		const WbSnapOptions& options = {});

	class WbInteractionController
	{
	public:
		static constexpr float kMinResizeSizeWorld = 4.0f;
		static constexpr float kRotationSnapRadians = static_cast<float>(kWbPi / 12.0); // 15 deg.
		static constexpr float kDefaultDragThresholdPx = 2.0f;
		static constexpr double kDefaultDoubleClickTimeSec = 0.4;
		static constexpr float kDefaultDoubleClickDistPx = 6.0f;
		static constexpr float kDefaultRotateHandleOffsetPx = 28.0f;
		static constexpr float kDefaultHandleHitRadiusPx = 10.0f;

		WbInteractionController() = default;

		// Tool & configuration.
		void SetTool(WbToolMode mode) noexcept;
		[[nodiscard]] WbToolMode Tool() const noexcept { return tool_; }
		void SetSpacePanActive(bool active) noexcept { spacePanActive_ = active; }
		[[nodiscard]] bool IsSpacePanActive() const noexcept { return spacePanActive_; }

		void SetMarqueeMode(WbMarqueeMode mode) noexcept { marqueeMode_ = mode; }
		[[nodiscard]] WbMarqueeMode MarqueeMode() const noexcept { return marqueeMode_; }
		void SetSnapOptions(const WbSnapOptions& options) noexcept { snapOptions_ = options; }
		[[nodiscard]] const WbSnapOptions& SnapOptions() const noexcept { return snapOptions_; }
		void SetHitTestTolerancePx(float px) noexcept { hitTestTolerancePx_ = px; }
		[[nodiscard]] float HitTestTolerancePx() const noexcept { return hitTestTolerancePx_; }
		void SetDragThresholdPx(float px) noexcept { dragThresholdPx_ = px; }
		[[nodiscard]] float DragThresholdPx() const noexcept { return dragThresholdPx_; }
		void SetHandleHitRadiusPx(float px) noexcept { handleHitRadiusPx_ = px; }
		[[nodiscard]] float HandleHitRadiusPx() const noexcept { return handleHitRadiusPx_; }
		void SetRotateHandleOffsetPx(float px) noexcept { rotateHandleOffsetPx_ = px; }
		[[nodiscard]] float RotateHandleOffsetPx() const noexcept { return rotateHandleOffsetPx_; }
		void SetExpandGroupsOnSelect(bool expand) noexcept { expandGroupsOnSelect_ = expand; }
		[[nodiscard]] bool ExpandGroupsOnSelect() const noexcept { return expandGroupsOnSelect_; }

		// Viewport access.
		[[nodiscard]] const WbViewport& Viewport() const noexcept { return viewport_; }
		[[nodiscard]] WbViewport& Viewport() noexcept { return viewport_; }
		void FitAll(const WbDocumentStore& store, float viewWidth, float viewHeight, float paddingPx = 40.0f);
		void ResetViewport100(bool resetPan = true) noexcept { viewport_.Reset100(resetPan); }

		// Multi-touch pinch-zoom + two-finger pan.
		bool OnTouchDown(std::uint32_t touchId, WbVec2 screenPos);
		bool OnTouchMove(std::uint32_t touchId, WbVec2 screenPos);
		bool OnTouchUp(std::uint32_t touchId);
		void CancelTouches() noexcept { multiTouch_.Reset(); }
		[[nodiscard]] const WbMultiTouchState& MultiTouchState() const noexcept { return multiTouch_; }

		// Pointer interaction state machine.
		WbInteractionEvent OnPointerDown(WbDocumentStore& store, const WbPointerInput& input);
		WbInteractionEvent OnPointerMove(WbDocumentStore& store, const WbPointerInput& input);
		WbInteractionEvent OnPointerUp(WbDocumentStore& store, const WbPointerInput& input);
		void CancelActiveGesture(WbDocumentStore& store);

		// Selection API.
		[[nodiscard]] const std::vector<WbId>& SelectedIds() const noexcept { return selectedIds_; }
		[[nodiscard]] bool HasSelection() const noexcept { return !selectedIds_.empty(); }
		[[nodiscard]] bool IsSelected(WbId id) const noexcept;
		[[nodiscard]] bool SelectionContainsLocked(const WbDocumentStore& store) const;
		[[nodiscard]] bool SelectionIsSingleInfiniteClone(const WbDocumentStore& store) const;
		[[nodiscard]] bool SelectionIsGrouped(const WbDocumentStore& store) const;

		void SelectSingle(WbId id, const WbDocumentStore* store = nullptr);
		void ToggleSelect(WbId id, const WbDocumentStore* store = nullptr);
		void AddToSelection(WbId id, const WbDocumentStore* store = nullptr);
		void RemoveFromSelection(WbId id, const WbDocumentStore* store = nullptr);
		void SetSelection(std::vector<WbId> ids, const WbDocumentStore* store = nullptr);
		void SelectAll(const WbDocumentStore& store, bool includeLocked = false);
		void ClearSelection() noexcept;
		void PruneMissingSelection(const WbDocumentStore& store);

		[[nodiscard]] WbRect GetSelectionWorldBounds(const WbDocumentStore& store) const;
		[[nodiscard]] WbOrientedBox GetSelectionOrientedBox(const WbDocumentStore& store) const;
		[[nodiscard]] std::array<WbHandleInfo, 9> GetActiveHandles(const WbDocumentStore& store) const;

		// Live overlay state for renderer.
		[[nodiscard]] WbDragMode DragMode() const noexcept { return dragMode_; }
		[[nodiscard]] WbHandleKind ActiveHandle() const noexcept { return activeHandle_; }
		[[nodiscard]] bool IsMarqueeActive() const noexcept { return dragMode_ == WbDragMode::Marquee; }
		[[nodiscard]] WbRect MarqueeWorldRect() const noexcept { return marqueeWorldRect_; }
		[[nodiscard]] bool IsLassoActive() const noexcept { return dragMode_ == WbDragMode::Lasso; }
		[[nodiscard]] const std::vector<WbVec2>& LassoWorldPolygon() const noexcept { return lassoPolygon_; }
		[[nodiscard]] const std::vector<WbSnapGuide>& ActiveSnapGuides() const noexcept { return activeSnapGuides_; }

		// Clipboard & object actions (wired to WbDocumentStore, single undo entry each).
		std::size_t CopySelection(const WbDocumentStore& store);
		std::size_t CutSelection(WbDocumentStore& store);
		std::vector<WbId> PasteClipboard(WbDocumentStore& store, WbVec2 offsetStep = { 24.0f, 24.0f });
		[[nodiscard]] bool HasClipboard() const noexcept { return !clipboard_.empty(); }
		[[nodiscard]] std::size_t ClipboardCount() const noexcept { return clipboard_.size(); }

		std::vector<WbId> DuplicateSelection(WbDocumentStore& store, WbVec2 offset = { 24.0f, 24.0f });
		bool DeleteSelection(WbDocumentStore& store);
		bool NudgeSelection(WbDocumentStore& store, WbVec2 deltaWorld);
		bool NudgeByArrowKey(WbDocumentStore& store, int dxSign, int dySign, bool shiftHeld);

		bool SetSelectionZOrder(WbDocumentStore& store, WbZOrderOp op);
		WbId GroupSelection(WbDocumentStore& store);
		bool UngroupSelection(WbDocumentStore& store);
		bool SetSelectionLocked(WbDocumentStore& store, bool locked);
		bool SetSelectionHidden(WbDocumentStore& store, bool hidden);
		bool ToggleSelectionInfiniteClone(WbDocumentStore& store);
		bool AlignSelection(WbDocumentStore& store, WbAlignOp op);
		bool DistributeSelection(WbDocumentStore& store, WbDistributeAxis axis);

	private:
		void ExpandSelectionWithGroups(std::vector<WbId>& ids, const WbDocumentStore& store) const;
		void DeduplicateIds(std::vector<WbId>& ids) const;
		[[nodiscard]] std::vector<WbId> UnlockedSelectedIds(const WbDocumentStore& store) const;
		void BeginMoveSnapshots(const WbDocumentStore& store, const std::vector<WbId>& ids);
		void UpdateMoveDrag(WbDocumentStore& store, WbVec2 pointerWorld, bool disableSnap);
		void UpdateResizeDrag(WbDocumentStore& store, WbVec2 pointerWorld, const WbPointerModifiers& mods);
		void UpdateRotateDrag(WbDocumentStore& store, WbVec2 pointerWorld, const WbPointerModifiers& mods);
		void CommitMarqueeSelection(WbDocumentStore& store, const WbPointerModifiers& mods);
		void CommitLassoSelection(WbDocumentStore& store, const WbPointerModifiers& mods);
		void ClearDragState() noexcept;
		void RecordClick(double timeSec, WbVec2 screenPos, WbId objectId, WbId mindMapNodeId) noexcept;
		[[nodiscard]] bool IsDoubleClick(double timeSec, WbVec2 screenPos, WbId objectId, WbId mindMapNodeId) const noexcept;

		WbToolMode tool_ = WbToolMode::Select;
		bool spacePanActive_ = false;
		WbMarqueeMode marqueeMode_ = WbMarqueeMode::Intersect;
		WbSnapOptions snapOptions_{};
		float hitTestTolerancePx_ = 6.0f;
		float dragThresholdPx_ = kDefaultDragThresholdPx;
		float handleHitRadiusPx_ = kDefaultHandleHitRadiusPx;
		float rotateHandleOffsetPx_ = kDefaultRotateHandleOffsetPx;
		bool expandGroupsOnSelect_ = true;

		WbViewport viewport_{};
		WbMultiTouchState multiTouch_{};

		std::vector<WbId> selectedIds_;
		std::vector<WbObject> clipboard_;
		int pasteCount_ = 0;

		// Double-click tracking.
		bool hasLastClick_ = false;
		double lastClickTimeSec_ = 0.0;
		WbVec2 lastClickScreenPos_{};
		WbId lastClickObjectId_ = kWbInvalidId;
		WbId lastClickMindMapNodeId_ = kWbInvalidId;

		// Active pointer gesture state.
		WbDragMode dragMode_ = WbDragMode::None;
		WbHandleKind activeHandle_ = WbHandleKind::None;
		WbVec2 dragStartScreen_{};
		WbVec2 dragStartWorld_{};
		WbVec2 lastPanScreen_{};
		bool dragThresholdPassed_ = false;
		bool transactionStarted_ = false;
		bool dragModified_ = false;
		WbId pendingInfiniteCloneSourceId_ = kWbInvalidId;
		WbId pressedObjectId_ = kWbInvalidId;
		WbId pressedMindMapNodeId_ = kWbInvalidId;
		bool pressedWasAlreadySelected_ = false;

		WbOrientedBox initialSelectionBox_{};
		WbRect initialSelectionWorldBounds_{};
		std::vector<WbObject> dragInitialSnapshots_;
		std::vector<WbRect> snapCandidateBounds_;
		std::vector<WbSnapGuide> activeSnapGuides_;

		WbRect marqueeWorldRect_{};
		std::vector<WbId> marqueeBaseSelection_;
		std::vector<WbVec2> lassoPolygon_;
		std::vector<WbId> lassoBaseSelection_;
	};
}

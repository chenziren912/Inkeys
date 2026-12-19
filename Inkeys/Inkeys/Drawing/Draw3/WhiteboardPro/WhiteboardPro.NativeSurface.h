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
#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "WhiteboardPro.Classroom.h"
#include "WhiteboardPro.Document.h"
#include "WhiteboardPro.Export.h"
#include "WhiteboardPro.Interaction.h"
#include "WhiteboardPro.NativeTheme.h"
#include "WhiteboardPro.SubjectTools.h"
#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	// Shared UTF-8 / UTF-16 conversion helpers (Win32 CP_UTF8).
	[[nodiscard]] std::wstring WbUtf8ToWide(std::string_view utf8);
	[[nodiscard]] std::string WbWideToUtf8(std::wstring_view wide);

	// 100% in-process native D2D1.1 + DirectWrite + WIC WhiteboardPro surface
	// hosted directly inside Inkeys' WindowRole::Whiteboard (no popup HWND, no hotkey).
	class NativeSurface
	{
	public:
		NativeSurface();
		~NativeSurface();

		NativeSurface(const NativeSurface&) = delete;
		NativeSurface& operator=(const NativeSurface&) = delete;

		// Attaches owner WindowRole::Whiteboard HWND for child EDIT, file dialogs, and drag-drop.
		void SetOwnerWindow(HWND wbHwnd) noexcept;

		// Syncs native Draw3 page/theme/viewport/config state into WhiteboardPro.
		void SyncFromDraw3(
			int pageIndex,
			int totalPages,
			std::uint32_t bgRgb,
			int pattern,
			double panX,
			double panY,
			SIZE client,
			const WbUi3ThemeSnapshot& theme,
			const WbProConfigSnapshot& cfg);

		// Handles all UI::WbNativeAction IDs (100..113, 200..208, 300, 400..405, 500..501).
		bool DispatchAction(std::uint32_t wbNativeAction);

		// True when any WhiteboardPro tool, selection, object overlay, subject tool, HUD, drawer, or editor is active.
		[[nodiscard]] bool HasActiveOverlayOrTool() const noexcept;

		// True only when client point hits an active WhiteboardPro control/HUD/handle/tool/object/capture tool.
		// Standard Draw3 ink/pan passes straight through whenever this returns false.
		[[nodiscard]] bool HitTest(POINT client) const noexcept;

		bool OnPointerDown(
			POINT client,
			bool rightButton,
			bool middleButton,
			bool shift,
			bool ctrl,
			bool alt,
			double timeSec = 0.0);
		bool OnPointerMove(
			POINT client,
			bool shift,
			bool ctrl,
			bool alt,
			double timeSec = 0.0);
		bool OnPointerUp(
			POINT client,
			bool shift,
			bool ctrl,
			bool alt,
			double timeSec = 0.0);
		bool OnWheel(POINT client, int wheelDelta);
		void OnCancel();
		bool OnKeyDown(WPARAM vk, bool ctrl, bool shift, bool alt);
		bool OnDropFiles(HDROP hDrop);
		bool OnDropFilePaths(POINT client, const std::vector<std::wstring>& paths);

		[[nodiscard]] bool IsDirty() const noexcept { return dirty_; }
		void ClearDirty() noexcept { dirty_ = false; }
		[[nodiscard]] bool NeedsContinuousFrames() const noexcept;
		void Tick(double dtSec);

		// Transparently paints WhiteboardPro objects/tools/HUDs over Draw3's native canvas.
		// Never overwrites native background or native ink.
		void Paint(ID2D1DeviceContext* dc, SIZE client, const WbUi3ThemeSnapshot& theme);

		// Offscreen Direct2D + DirectWrite WIC bitmap export (ultra-crisp PDF/PNG/JPG/BMP).
		[[nodiscard]] WbPixelBuffer RenderPageToPixelBuffer(
			const WbDocument& doc,
			std::size_t pageIndex,
			const WbExportOptions& options);

		void CloseInlineEditor(bool cancel = false);
		void ReleaseDeviceResources() noexcept;

		// Direct accessors for integration & tests.
		[[nodiscard]] WbDocumentStore& Store() noexcept { return store_; }
		[[nodiscard]] const WbDocumentStore& Store() const noexcept { return store_; }
		[[nodiscard]] WbInteractionController& Interaction() noexcept { return interaction_; }
		[[nodiscard]] const WbInteractionController& Interaction() const noexcept { return interaction_; }

		bool ExportWithDialog(WbExportFormat fmt);
		bool SaveProjectWithDialog(bool saveAs = false);
		bool OpenProjectWithDialog();
		bool PickImageWithDialog(bool asBackground);

	private:
		enum class PassiveTool : std::uint8_t
		{
			None = 0,       // Pass-through to native Draw3 ink/pan
			Select,
			Lasso,
			SmartPen,
			MaskRect,
			MaskBrush,
			ShapeDraw
		};

		enum class SubStripKind : std::uint8_t
		{
			None = 0,
			Shapes,
			Functions,
			Solids3D,
			MaskTools
		};

		enum class ContextAction : std::uint8_t
		{
			None = 0,
			Clone,
			ToggleInfiniteClone,
			GroupToggle,
			LockToggle,
			BringFront,
			SendBack,
			AlignLeft,
			AlignCenterX,
			AddMask,
			Delete
		};

		enum class DrawerAction : std::uint8_t
		{
			None = 0,
			SelectPage,
			AddPage,
			DuplicatePage,
			DeletePage,
			MoveUp,
			MoveDown,
			Close
		};

		enum class HudButton : std::uint8_t
		{
			None = 0,
			HeaderDrag,
			Close,
			TimerToggle,
			TimerReset,
			TimerAddMinute,
			TimerToggleMode,
			RollDraw1,
			RollDraw3,
			RollReset,
			DiceRoll,
			DiceMinus,
			DicePlus,
			LotDraw
		};

		enum class DragTarget : std::uint8_t
		{
			None = 0,
			Interaction,
			SmartStroke,
			DrawingShape,
			DrawingMaskRect,
			MaskBrushing,
			RulerMove,
			SetSquareMove,
			ProtractorMove,
			ProtractorRayA,
			ProtractorRayB,
			CompassPivot,
			CompassStylus,
			CurtainEdge,
			SpotlightMove,
			SpotlightResize,
			MagnifierMove,
			MiniBoardDrag,
			MiniBoardResize,
			MiniBoardDraw,
			TimerHudDrag,
			RollCallHudDrag,
			DiceHudDrag
		};

		struct FloatingButton
		{
			int cmd = 0;
			D2D1_RECT_F rect{};
			const wchar_t* label = L"";
			bool active = false;
			bool danger = false;
		};

		struct CachedBitmap
		{
			std::uint64_t contentHash = 0;
			Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
		};

		struct CachedMask
		{
			int gridW = 0;
			int gridH = 0;
			WbColor color{};
			std::uint64_t alphaHash = 0;
			Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap;
		};

		struct CacheContext
		{
			ID2D1RenderTarget* rt = nullptr;
			std::unordered_map<WbId, CachedBitmap>* imageCache = nullptr;
			std::unordered_map<WbId, CachedMask>* maskCache = nullptr;
		};

		bool EnsureFactories();
		void MarkDirty() noexcept { dirty_ = true; }
		void ShowToast(std::string utf8Msg, double durationSec = 2.0);
		void ApplyConfigToState(const WbProConfigSnapshot& cfg);
		void SeedDefaultClassroomData();
		[[nodiscard]] WbVec2 CanvasCenterWorld() const noexcept;
		[[nodiscard]] WbVec2 SnapPointToActiveStraightedge(WbVec2 worldPt) const noexcept;
		[[nodiscard]] WbColor ContrastInkColor() const noexcept;

		// Object & asset helpers.
		[[nodiscard]] ID2D1Bitmap* GetOrCreateAssetBitmap(CacheContext& cache, const WbAsset& asset);
		[[nodiscard]] ID2D1Bitmap* GetOrCreateMaskBitmap(CacheContext& cache, WbId objId, const WbMaskData& mask);
		[[nodiscard]] Microsoft::WRL::ComPtr<ID2D1StrokeStyle> CreateStrokeStyle(
			ID2D1RenderTarget* rt, bool dashed, bool roundCaps, float dashLen = 6.0f, float gapLen = 4.0f) const;
		[[nodiscard]] Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateTextFormat(
			const WbTextStyle& style, float dpiScale = 1.0f) const;
		[[nodiscard]] Microsoft::WRL::ComPtr<IDWriteTextFormat> CreateUiFormat(
			float sizePx, bool bold = false,
			DWRITE_TEXT_ALIGNMENT align = DWRITE_TEXT_ALIGNMENT_CENTER,
			DWRITE_PARAGRAPH_ALIGNMENT valign = DWRITE_PARAGRAPH_ALIGNMENT_CENTER,
			const wchar_t* fontName = L"Microsoft YaHei UI") const;

		// Rendering primitives.
		void DrawStroke(ID2D1RenderTarget* rt, const WbStrokeData& stroke, float opacityMul);
		void DrawShape(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul);
		void DrawFunctionPlot(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul);
		void DrawSolidShape(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul);
		void DrawImageObject(CacheContext& cache, const WbDocument& doc, const WbObject& obj);
		void DrawTextObject(ID2D1RenderTarget* rt, const WbObject& obj, bool isSticky, bool suppressText);
		void DrawMindMapObject(ID2D1RenderTarget* rt, const WbObject& obj, WbId hideNodeId);
		void DrawMaskObject(CacheContext& cache, const WbObject& obj);
		void DrawObject(CacheContext& cache, const WbDocument& doc, const WbObject& obj,
			WbId hideTextObjectId, WbId hideMindMapNodeId);
		void RenderPageObjects(ID2D1RenderTarget* rt, const WbDocument& doc, std::size_t pageIndex,
			D2D1_RECT_F targetRect, const WbViewport& vp, bool drawBgImage,
			WbId hideTextObjectId = kWbInvalidId, WbId hideMindMapNodeId = kWbInvalidId);

		// UI3-styled overlays & floating HUDs.
		void DrawPanelChrome(ID2D1RenderTarget* rt, D2D1_RECT_F rect, float radius, const WbUi3Palette& pal) const;
		void DrawUiButton(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, IDWriteTextFormat* fmt,
			D2D1_RECT_F rect, const wchar_t* label, const WbUi3Palette& pal,
			bool active = false, bool danger = false, bool filledAccent = false) const;

		[[nodiscard]] std::vector<FloatingButton> BuildSubStripButtons(const WbUi3Palette& pal) const;
		[[nodiscard]] std::vector<FloatingButton> BuildContextBarButtons(const WbUi3Palette& pal) const;
		[[nodiscard]] D2D1_RECT_F ComputeDrawerRect(const WbUi3Palette& pal) const noexcept;
		[[nodiscard]] D2D1_RECT_F ComputeTimerHudRect(const WbUi3Palette& pal) const noexcept;
		[[nodiscard]] D2D1_RECT_F ComputeRollCallHudRect(const WbUi3Palette& pal) const noexcept;
		[[nodiscard]] D2D1_RECT_F ComputeDiceHudRect(const WbUi3Palette& pal) const noexcept;

		[[nodiscard]] DrawerAction HitTestDrawer(WbVec2 pt, const WbUi3Palette& pal, std::size_t* outPageIdx = nullptr) const noexcept;
		[[nodiscard]] HudButton HitTestTimerHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept;
		[[nodiscard]] HudButton HitTestRollCallHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept;
		[[nodiscard]] HudButton HitTestDiceHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept;

		void DrawSelectionAndOverlays(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawSubStrip(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawContextActionBar(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawSubjectTools(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawCurtainOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawSpotlightOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawMagnifierOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawMiniBoards(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawTimerHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawRollCallHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawDiceHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawPageDrawer(ID2D1RenderTarget* rt, const WbUi3Palette& pal);
		void DrawToast(ID2D1RenderTarget* rt, const WbUi3Palette& pal);

		// Actions & inline edit.
		void ExecuteSubStripCommand(int cmd);
		void ExecuteContextAction(ContextAction action);
		void ExecuteDrawerAction(DrawerAction action, std::size_t pageIdx);
		bool InsertDecodedImage(const WbDecodedImage& img, const std::string& name, bool asBackground, WbVec2 screenPos = { -1.0f, -1.0f });
		bool InsertImageFromFile(const std::filesystem::path& path, bool asBackground, WbVec2 screenPos = { -1.0f, -1.0f });
		void ApplyMaskBrushAt(WbVec2 worldPt);
		void PlaceTextObject(bool isSticky);
		void PlaceMindMapObject();
		void PlaceFunctionPlotObject(WbFunctionKind fnKind);
		void PlaceSolid3DObject(WbShapeKind solidKind);
		void StartInlineEdit(WbId objectId, WbId mindMapNodeId = kWbInvalidId);
		void RepositionInlineEdit();
		static LRESULT CALLBACK InlineEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

		HWND ownerHwnd_ = nullptr;
		HWND inlineEditHwnd_ = nullptr;
		WNDPROC origEditProc_ = nullptr;
		HFONT inlineEditFont_ = nullptr;
		WbId inlineEditObjectId_ = kWbInvalidId;
		WbId inlineEditMindMapNodeId_ = kWbInvalidId;
		bool committingEdit_ = false;

		SIZE client_{ 1280, 720 };
		WbUi3ThemeSnapshot theme_{};
		WbProConfigSnapshot cfg_{};
		std::string appliedRoster_;
		std::uint32_t currentBgRgb_ = 0xF5F1E6;
		int currentPattern_ = 0;
		double lastDraw3PanX_ = 0.0;
		double lastDraw3PanY_ = 0.0;
		bool panSynced_ = false;
		bool dirty_ = false;
		std::filesystem::path currentFilePath_;

		WbDocumentStore store_;
		WbInteractionController interaction_;
		PassiveTool passiveTool_ = PassiveTool::None;
		SubStripKind subStrip_ = SubStripKind::None;
		WbShapeKind activeShapeKind_ = WbShapeKind::Rect;

		DragTarget dragTarget_ = DragTarget::None;
		WbVec2 dragStartScreen_{};
		WbVec2 dragLastScreen_{};
		WbVec2 dragStartWorld_{};
		WbStrokeData liveStroke_;
		bool hasLiveShape_ = false;
		WbShapeData liveShape_{};
		WbRect liveShapeBounds_{};
		bool hasLiveMaskRect_ = false;
		WbRect liveMaskRect_{};
		bool maskTransactionOpen_ = false;

		// Subject tools.
		WbRuler ruler_;
		WbSetSquare setSquare_;
		WbProtractor protractor_;
		WbCompass compass_;

		// Classroom overlays & HUDs.
		WbCurtain curtain_;
		WbCurtainEdge activeCurtainEdge_ = WbCurtainEdge::None;
		WbSpotlight spotlight_;
		WbSpotlightHit activeSpotlightHit_ = WbSpotlightHit::None;
		WbMagnifier magnifier_;
		WbBoardInBoardManager miniBoards_;
		WbId activeMiniBoardId_ = kWbInvalidId;

		WbClassroomTimer timer_;
		bool timerHudOpen_ = false;
		WbVec2 timerHudPos_{ 36.0f, 36.0f };

		WbRandomRollCall rollCall_;
		bool rollCallHudOpen_ = false;
		WbVec2 rollCallHudPos_{ 36.0f, 206.0f };

		WbDiceRoller dice_;
		WbLotDraw lotDraw_;
		bool diceHudOpen_ = false;
		bool lotFocusMode_ = false;
		WbVec2 diceHudPos_{ 330.0f, 36.0f };

		bool pageDrawerOpen_ = false;
		float pageDrawerScrollY_ = 0.0f;

		std::string toastText_;
		double toastRemainingSec_ = 0.0;

		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
		Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
		ID2D1RenderTarget* cachedTarget_ = nullptr;
		std::unordered_map<WbId, CachedBitmap> imageCache_;
		std::unordered_map<WbId, CachedMask> maskCache_;
	};
}

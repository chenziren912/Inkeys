#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <d2d1_1.h>
#include <shellapi.h>
#include <wrl/client.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "WhiteboardPro.Classroom.h"
#include "WhiteboardPro.Document.h"
#include "WhiteboardPro.Export.h"
#include "WhiteboardPro.Interaction.h"
#include "WhiteboardPro.Renderer.h"
#include "WhiteboardPro.SubjectTools.h"
#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	using WbThemeCallback = std::function<void(WbColor bgColor, WbExtendedPattern pattern)>;

	class OverlayHost
	{
	public:
		OverlayHost();
		~OverlayHost();

		OverlayHost(const OverlayHost&) = delete;
		OverlayHost& operator=(const OverlayHost&) = delete;

		// Primary lifecycle entry points.
		bool Create(HWND ownerHwnd = nullptr);
		void Show();
		void Hide();
		void Toggle();
		void Close();

		[[nodiscard]] bool IsOpen() const noexcept;
		[[nodiscard]] HWND WindowHandle() const noexcept { return hwnd_; }

		void SetParentOwner(HWND ownerHwnd) noexcept { ownerHwnd_ = ownerHwnd; }
		void SetThemeCallback(WbThemeCallback callback);
		void SetTheme(WbColor bgColor, WbExtendedPattern pattern);

		// Global singleton convenience helpers for minimal host integration.
		static OverlayHost& Instance();
		static bool CreateGlobal(HWND ownerHwnd = nullptr);
		static void ShowGlobal(HWND ownerHwnd = nullptr);
		static void ToggleGlobal(HWND ownerHwnd = nullptr);
		static void CloseGlobal();

		// File & export dialogs (Win32 GetOpenFileNameW / GetSaveFileNameW).
		bool OpenDocumentDialog();
		bool SaveDocumentDialog(bool saveAs = false);
		bool ExportDialog(WbExportFormat defaultFormat = WbExportFormat::Pdf);
		bool InsertImageDialog();
		bool InsertImageFromFile(const std::filesystem::path& path, WbVec2 screenPos = { -1.0f, -1.0f });
		bool InsertDecodedImage(const WbDecodedImage& img, const std::string& name, WbVec2 screenPos = { -1.0f, -1.0f });

		[[nodiscard]] WbDocumentStore& Store() noexcept { return store_; }
		[[nodiscard]] const WbDocumentStore& Store() const noexcept { return store_; }
		[[nodiscard]] WbInteractionController& Interaction() noexcept { return interaction_; }
		[[nodiscard]] WbRenderer& Renderer() noexcept { return renderer_; }

	private:
		enum class ToolbarCmd : std::uint16_t
		{
			None = 0,
			// Row 1: main tools + actions
			ToolSelect,
			ToolLasso,
			ToolPan,
			ToolPen,
			ToolHighlighter,
			ToolBrush,
			ToolSmartPen,
			ToolEraser,
			ToolMask,
			ToolShape,
			ToolText,
			ToolSticky,
			ToolMindMap,
			InsertImage,
			ToggleSubjectBar,
			ToggleClassroomBar,
			ToggleBgBar,
			ToggleDrawer,
			FitAll,
			Undo,
			Redo,
			OpenFile,
			SaveFile,
			ExportFile,
			CloseOverlay,
			// Row 2: sub-bar contextual commands
			ColorSwatch,
			StrokeWidth,
			EraserModePoint,
			EraserModeArea,
			EraserModeStroke,
			MaskModeRect,
			MaskModeBrush,
			MaskRevealAll,
			ShapeKindSelect,
			PatternSelect,
			ThemeBgSelect,
			ToolRuler,
			ToolSetSquare,
			ToolSetSquareToggle,
			ToolProtractor,
			ToolCompass,
			CompassStampCircle,
			ClassroomCurtain,
			CurtainPeek,
			CurtainReset,
			ClassroomSpotlight,
			SpotlightShape,
			ClassroomMagnifier,
			MagnifierShape,
			AddMiniBoard,
			ToggleTimerHud,
			ToggleRollCallHud,
			ToggleDiceHud,
			ZoomOut,
			ZoomIn,
			ZoomReset,
			ClearPage
		};

		enum class SubBarMode : std::uint8_t
		{
			Stroke = 0,
			Eraser,
			Mask,
			Shape,
			Background,
			SubjectTools,
			Classroom
		};

		struct ToolbarButton
		{
			ToolbarCmd cmd = ToolbarCmd::None;
			D2D1_RECT_F rect{};
			std::wstring label;
			bool active = false;
			bool danger = false;
			int payload = 0;
			WbColor swatchColor{};
		};

		enum class ActiveDragTarget : std::uint8_t
		{
			None = 0,
			Interaction,
			DrawingStroke,
			DrawingShape,
			DrawingMaskRect,
			MaskBrushing,
			Erasing,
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

		static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
		static LRESULT CALLBACK InlineEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

		LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
		bool EnsureRenderTarget();
		void DiscardRenderTarget() noexcept;
		void UpdateDpiScale();
		void ResizeToCurrentMonitor();
		void RequestRepaint() const noexcept;
		void ShowToast(std::string utf8Msg, double durationSec = 2.0);

		// Layout & chrome rendering.
		[[nodiscard]] D2D1_RECT_F GetClientRectDip() const noexcept;
		[[nodiscard]] D2D1_RECT_F GetCanvasRect() const noexcept;
		[[nodiscard]] std::vector<ToolbarButton> BuildToolbarButtons() const;
		void DrawToolbar(ID2D1RenderTarget* rt);
		void Render();

		// Command dispatch & helpers.
		void ExecuteToolbarCommand(const ToolbarButton& btn);
		void ExecuteContextAction(WbContextAction action);
		void ExecuteDrawerAction(const WbDrawerHit& hit);
		void StartInlineEdit(WbId objectId, WbId mindMapNodeId = kWbInvalidId);
		void CommitInlineEdit(bool cancel = false);
		void RepositionInlineEdit();
		void ApplyEraserAt(WbVec2 worldPt, bool beginStroke);
		void ApplyMaskBrushAt(WbVec2 worldPt);
		[[nodiscard]] WbVec2 SnapPointToActiveStraightedge(WbVec2 worldPt) const noexcept;
		void SeedDefaultClassroomData();

		// Input handlers.
		void OnPointerDown(WbVec2 screenPt, bool rightButton, bool middleButton, double timeSec);
		void OnPointerMove(WbVec2 screenPt, double timeSec);
		void OnPointerUp(WbVec2 screenPt, double timeSec);
		void OnMouseWheel(WbVec2 screenPt, int wheelDelta);
		void OnKeyDown(WPARAM vk);
		void OnKeyUp(WPARAM vk);
		void OnDropFiles(HDROP hDrop);
		void OnPasteCommand();

		HWND hwnd_ = nullptr;
		HWND ownerHwnd_ = nullptr;
		HWND inlineEditHwnd_ = nullptr;
		WNDPROC origEditProc_ = nullptr;
		HFONT inlineEditFont_ = nullptr;
		UINT_PTR timerId_ = 0;
		bool classRegistered_ = false;
		bool isOpen_ = false;
		bool comInitialized_ = false;
		float dpiScale_ = 1.0f;
		int clientW_ = 1280;
		int clientH_ = 720;

		Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> hwndRt_;
		WbRenderer renderer_;
		WbDocumentStore store_;
		WbInteractionController interaction_;
		WbThemeCallback themeCallback_;
		std::filesystem::path currentFilePath_;

		// Active tool styling & state.
		SubBarMode subBarMode_ = SubBarMode::Stroke;
		bool smartPenActive_ = false;
		WbColor activeColor_ = WbColor::FromRgbHex(0x1E293B);
		float activeStrokeWidth_ = 3.0f;
		WbShapeKind activeShapeKind_ = WbShapeKind::Rect;
		WbToolMode eraserMode_ = WbToolMode::EraserStroke;
		WbToolMode maskMode_ = WbToolMode::MaskRect;
		bool pageDrawerOpen_ = false;
		bool pageDrawerOnLeft_ = false;
		float pageDrawerScrollY_ = 0.0f;

		// Live previews.
		ActiveDragTarget dragTarget_ = ActiveDragTarget::None;
		WbVec2 dragStartScreen_{};
		WbVec2 dragLastScreen_{};
		WbVec2 dragStartWorld_{};
		WbStrokeData liveStroke_;
		bool hasLiveShape_ = false;
		WbShapeData liveShape_;
		WbRect liveShapeBounds_;
		bool hasLiveMaskRect_ = false;
		WbRect liveMaskRect_;
		bool eraserTransactionOpen_ = false;
		bool maskTransactionOpen_ = false;

		// Subject tools.
		WbRuler ruler_;
		WbSetSquare setSquare_;
		WbProtractor protractor_;
		WbCompass compass_;

		// Teaching overlays & classroom HUDs.
		WbCurtain curtain_;
		WbCurtainEdge activeCurtainEdge_ = WbCurtainEdge::None;
		WbSpotlight spotlight_;
		WbSpotlightHit activeSpotlightHit_ = WbSpotlightHit::None;
		WbMagnifier magnifier_;
		WbBoardInBoardManager miniBoards_;
		WbId activeMiniBoardId_ = kWbInvalidId;
		WbClassroomTimer timer_;
		bool timerHudOpen_ = false;
		WbVec2 timerHudPos_{ 48.0f, 112.0f };
		WbRandomRollCall rollCall_;
		bool rollCallHudOpen_ = false;
		WbVec2 rollCallHudPos_{ 48.0f, 286.0f };
		WbDiceRoller dice_;
		WbLotDraw lotDraw_;
		bool diceHudOpen_ = false;
		WbVec2 diceHudPos_{ 340.0f, 112.0f };

		// Inline edit tracking.
		WbId inlineEditObjectId_ = kWbInvalidId;
		WbId inlineEditMindMapNodeId_ = kWbInvalidId;
		bool committingEdit_ = false;

		// Toast & clock.
		std::string toastText_;
		double toastRemainingSec_ = 0.0;
		double lastTickSec_ = 0.0;
	};
}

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
#include <wincodec.h>
#include <wrl/client.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "WhiteboardPro.Classroom.h"
#include "WhiteboardPro.Document.h"
#include "WhiteboardPro.Export.h"
#include "WhiteboardPro.Interaction.h"
#include "WhiteboardPro.Patterns.h"
#include "WhiteboardPro.SubjectTools.h"
#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	// Shared UTF-8 / UTF-16 conversion helpers (Win32 CP_UTF8).
	[[nodiscard]] std::wstring Utf8ToWide(std::string_view utf8);
	[[nodiscard]] std::string WideToUtf8(std::wstring_view wide);

	enum class WbContextAction : std::uint8_t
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

	struct WbContextActionButton
	{
		WbContextAction action = WbContextAction::None;
		D2D1_RECT_F rect{};
		const wchar_t* label = L"";
		bool active = false;
		bool danger = false;
	};

	enum class WbDrawerAction : std::uint8_t
	{
		None = 0,
		SelectPage,
		AddPage,
		DuplicatePage,
		DeletePage,
		MoveUp,
		MoveDown,
		ToggleDrawer,
		CloseDrawer
	};

	struct WbDrawerHit
	{
		WbDrawerAction action = WbDrawerAction::None;
		std::size_t pageIndex = 0;
	};

	enum class WbHudButton : std::uint8_t
	{
		None = 0,
		HeaderDrag,
		Close,
		// Timer
		TimerToggle,
		TimerReset,
		TimerAddMinute,
		TimerToggleMode,
		// Roll call
		RollDraw1,
		RollDraw3,
		RollReset,
		// Dice / Lot
		DiceRoll,
		DiceMinus,
		DicePlus,
		LotDraw
	};

	struct WbOverlayState
	{
		const WbDocumentStore* store = nullptr;
		const WbInteractionController* interaction = nullptr;

		// Live drawing previews (in world coords).
		const WbStrokeData* liveStroke = nullptr;
		bool hasLiveShapePreview = false;
		WbShapeData liveShape{};
		WbRect liveShapeBounds{};
		bool hasLiveMaskRectPreview = false;
		WbRect liveMaskRect{};

		// Subject tools.
		const WbRuler* ruler = nullptr;
		const WbSetSquare* setSquare = nullptr;
		const WbProtractor* protractor = nullptr;
		const WbCompass* compass = nullptr;

		// Classroom teaching overlays.
		const WbCurtain* curtain = nullptr;
		const WbSpotlight* spotlight = nullptr;
		const WbMagnifier* magnifier = nullptr;

		// Floating classroom HUDs.
		const WbBoardInBoardManager* miniBoards = nullptr;
		const WbClassroomTimer* timer = nullptr;
		bool timerHudOpen = false;
		WbVec2 timerHudPos{ 80.0f, 100.0f };

		const WbRandomRollCall* rollCall = nullptr;
		bool rollCallHudOpen = false;
		WbVec2 rollCallHudPos{ 80.0f, 290.0f };

		const WbDiceRoller* dice = nullptr;
		const WbLotDraw* lotDraw = nullptr;
		bool diceHudOpen = false;
		WbVec2 diceHudPos{ 380.0f, 100.0f };

		// Page thumbnail drawer.
		bool pageDrawerOpen = false;
		bool pageDrawerOnLeft = false;
		float pageDrawerScrollY = 0.0f;

		// Inline text editor suppression (Win32 EDIT sits over these).
		WbId inlineEditObjectId = kWbInvalidId;
		WbId inlineEditMindMapNodeId = kWbInvalidId;

		// Optional transient toast message (UTF-8).
		std::string toastText;
		float toastAlpha = 0.0f;
	};

	class WbRenderer
	{
	public:
		WbRenderer() = default;
		~WbRenderer();

		WbRenderer(const WbRenderer&) = delete;
		WbRenderer& operator=(const WbRenderer&) = delete;

		bool EnsureFactories();
		void ReleaseResources() noexcept;
		void InvalidateDeviceResources() noexcept;

		[[nodiscard]] ID2D1Factory1* D2DFactory() const noexcept { return d2dFactory_.Get(); }
		[[nodiscard]] IDWriteFactory* DWriteFactory() const noexcept { return dwriteFactory_.Get(); }
		[[nodiscard]] IWICImagingFactory* WicFactory() const noexcept { return wicFactory_.Get(); }

		// Main scene frame render (background + pattern + objects + overlays + HUDs + drawer).
		void RenderFrame(
			ID2D1RenderTarget* rt,
			D2D1_RECT_F viewRect,
			D2D1_RECT_F canvasRect,
			float dpiScale,
			const WbOverlayState& state);

		// Renders page background, pattern, and all visible objects (also reused by Magnifier & export).
		void RenderPageContent(
			ID2D1RenderTarget* rt,
			const WbDocument& doc,
			std::size_t pageIndex,
			D2D1_RECT_F targetRect,
			const WbViewport& viewport,
			float dpiScale,
			bool includeBackground,
			bool includePattern,
			WbId hideTextObjectId = kWbInvalidId,
			WbId hideMindMapNodeId = kWbInvalidId);

		// Offscreen Direct2D + DirectWrite WIC bitmap export (ultra-crisp PNG/JPG/PDF quality).
		[[nodiscard]] WbPixelBuffer RenderPageToPixelBuffer(
			const WbDocument& doc,
			std::size_t pageIndex,
			const WbExportOptions& options);

		// Shared layout & hit-test helpers so OverlayHost stays perfectly aligned with rendered pixels.
		[[nodiscard]] static std::vector<WbContextActionButton> ComputeContextBarButtons(
			const WbOverlayState& state,
			D2D1_RECT_F canvasRect,
			float dpiScale);

		[[nodiscard]] static WbContextAction HitTestContextBar(
			const WbOverlayState& state,
			D2D1_RECT_F canvasRect,
			WbVec2 screenPt,
			float dpiScale);

		[[nodiscard]] static D2D1_RECT_F ComputeDrawerRect(
			D2D1_RECT_F canvasRect,
			bool onLeft,
			bool open,
			float dpiScale) noexcept;

		[[nodiscard]] static WbDrawerHit HitTestPageDrawer(
			const WbOverlayState& state,
			D2D1_RECT_F canvasRect,
			WbVec2 screenPt,
			float dpiScale);

		[[nodiscard]] static D2D1_RECT_F ComputeTimerHudRect(WbVec2 pos, float dpiScale) noexcept;
		[[nodiscard]] static WbHudButton HitTestTimerHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept;

		[[nodiscard]] static D2D1_RECT_F ComputeRollCallHudRect(WbVec2 pos, float dpiScale) noexcept;
		[[nodiscard]] static WbHudButton HitTestRollCallHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept;

		[[nodiscard]] static D2D1_RECT_F ComputeDiceHudRect(WbVec2 pos, float dpiScale) noexcept;
		[[nodiscard]] static WbHudButton HitTestDiceHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept;

	private:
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

		void DrawSelectionAndOverlays(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state);
		void DrawContextActionBar(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state);
		void DrawSubjectTools(ID2D1RenderTarget* rt, const WbViewport& vp, float dpiScale, const WbOverlayState& state);
		void DrawCurtainOverlay(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbCurtain& curtain);
		void DrawSpotlightOverlay(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbSpotlight& spotlight);
		void DrawMagnifierOverlay(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state);
		void DrawMiniBoards(ID2D1RenderTarget* rt, float dpiScale, const WbBoardInBoardManager& manager);
		void DrawTimerHud(ID2D1RenderTarget* rt, float dpiScale, const WbClassroomTimer& timer, WbVec2 pos);
		void DrawRollCallHud(ID2D1RenderTarget* rt, float dpiScale, const WbRandomRollCall& rollCall, WbVec2 pos);
		void DrawDiceHud(ID2D1RenderTarget* rt, float dpiScale, const WbDiceRoller* dice, const WbLotDraw* lot, WbVec2 pos);
		void DrawPageDrawer(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state);
		void DrawToast(ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const std::string& text, float alpha);

		Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
		Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
		Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;

		ID2D1RenderTarget* cachedTarget_ = nullptr;
		std::unordered_map<WbId, CachedBitmap> imageCache_;
		std::unordered_map<WbId, CachedMask> maskCache_;
	};
}

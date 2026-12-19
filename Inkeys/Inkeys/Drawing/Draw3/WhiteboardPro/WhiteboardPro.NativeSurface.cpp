#include "WhiteboardPro.NativeSurface.h"

#include <commdlg.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>

#include "WhiteboardPro.Serialize.h"

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		using Microsoft::WRL::ComPtr;

		// Canonical action IDs matching Inkeys/UI/Whiteboard/Whiteboard.Actions.h.
		constexpr std::uint32_t kActSelect = 100;
		constexpr std::uint32_t kActLasso = 101;
		constexpr std::uint32_t kActInsertImage = 102;
		constexpr std::uint32_t kActInsertText = 103;
		constexpr std::uint32_t kActInsertSticky = 104;
		constexpr std::uint32_t kActInsertMindMap = 105;
		constexpr std::uint32_t kActFunctionPlot = 106;
		constexpr std::uint32_t kActSolid3D = 107;
		constexpr std::uint32_t kActRuler = 108;
		constexpr std::uint32_t kActSetSquare = 109;
		constexpr std::uint32_t kActProtractor = 110;
		constexpr std::uint32_t kActCompass = 111;
		constexpr std::uint32_t kActSmartPenToggle = 112;
		constexpr std::uint32_t kActShapePicker = 113;

		constexpr std::uint32_t kActCurtain = 200;
		constexpr std::uint32_t kActSpotlight = 201;
		constexpr std::uint32_t kActMagnifier = 202;
		constexpr std::uint32_t kActScratchMask = 203;
		constexpr std::uint32_t kActMiniBoard = 204;
		constexpr std::uint32_t kActTimer = 205;
		constexpr std::uint32_t kActRollCall = 206;
		constexpr std::uint32_t kActDice = 207;
		constexpr std::uint32_t kActLotDraw = 208;

		constexpr std::uint32_t kActTogglePageDrawer = 300;

		constexpr std::uint32_t kActExportPdf = 400;
		constexpr std::uint32_t kActExportPng = 401;
		constexpr std::uint32_t kActExportJpg = 402;
		constexpr std::uint32_t kActExportBmp = 403;
		constexpr std::uint32_t kActSaveProject = 404;
		constexpr std::uint32_t kActOpenProject = 405;

		constexpr std::uint32_t kActPickBgImage = 500;
		constexpr std::uint32_t kActClearBgImage = 501;

		constexpr float kMiniBoardTitleH = 32.0f;

		[[nodiscard]] D2D1_RECT_F ToD2DRect(WbRect r) noexcept
		{
			const WbRect n = r.Normalized();
			return D2D1::RectF(n.Left(), n.Top(), n.Right(), n.Bottom());
		}

		[[nodiscard]] D2D1_POINT_2F ToD2DPt(WbVec2 p) noexcept
		{
			return D2D1::Point2F(p.x, p.y);
		}

		[[nodiscard]] D2D1_MATRIX_3X2_F ToD2DMatrix(const WbTransform& t) noexcept
		{
			const float c = std::cos(t.rotationRad);
			const float s = std::sin(t.rotationRad);
			return D2D1::Matrix3x2F(
				t.scaleX * c, t.scaleX * s,
				-t.scaleY * s, t.scaleY * c,
				t.tx, t.ty);
		}

		[[nodiscard]] D2D1_MATRIX_3X2_F ViewportMatrix(const WbViewport& vp) noexcept
		{
			return D2D1::Matrix3x2F(
				vp.zoom, 0.0f,
				0.0f, vp.zoom,
				static_cast<float>(vp.panX),
				static_cast<float>(vp.panY));
		}

		[[nodiscard]] bool HasFlag(std::uint32_t mask, WbShapeAuxiliaryFlag flag) noexcept
		{
			return (mask & static_cast<std::uint32_t>(flag)) != 0u;
		}

		[[nodiscard]] bool RectContains(D2D1_RECT_F r, WbVec2 p) noexcept
		{
			return p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
		}

		[[nodiscard]] std::uint64_t HashBytesFnv1a(const std::uint8_t* data, std::size_t size) noexcept
		{
			std::uint64_t h = 14695981039346656037ull;
			for (std::size_t i = 0; i < size; ++i)
			{
				h ^= static_cast<std::uint64_t>(data[i]);
				h *= 1099511628211ull;
			}
			return h;
		}

		[[nodiscard]] const WbAsset* FindAsset(const WbDocument& doc, WbId id) noexcept
		{
			if (id == kWbInvalidId) return nullptr;
			for (const auto& a : doc.assets)
			{
				if (a.id == id) return &a;
			}
			return nullptr;
		}

		[[nodiscard]] bool IsSupportedImageExt(const std::filesystem::path& p)
		{
			std::wstring ext = p.extension().wstring();
			for (auto& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
			return ext == L".png" || ext == L".jpg" || ext == L".jpeg" ||
				ext == L".bmp" || ext == L".gif" || ext == L".tif" ||
				ext == L".tiff" || ext == L".webp";
		}

		[[nodiscard]] std::wstring ToLowerExt(const std::filesystem::path& p)
		{
			std::wstring ext = p.extension().wstring();
			for (auto& ch : ext) ch = static_cast<wchar_t>(std::towlower(ch));
			return ext;
		}

		[[nodiscard]] const wchar_t* AngleClassLabel(WbAngleClassification cls) noexcept
		{
			switch (cls)
			{
			case WbAngleClassification::Zero: return L"0\u00b0";
			case WbAngleClassification::Acute: return L"\u9510\u89d2";
			case WbAngleClassification::Right: return L"\u76f4\u89d2";
			case WbAngleClassification::Obtuse: return L"\u949d\u89d2";
			case WbAngleClassification::Straight: return L"\u5e73\u89d2";
			case WbAngleClassification::Reflex: return L"\u4f18\u89d2";
			case WbAngleClassification::Full: return L"\u5468\u89d2";
			default: return L"";
			}
		}

		[[nodiscard]] std::vector<const WbMindMapNode*> FindMindMapChildren(
			const WbMindMapData& map, WbId parentId)
		{
			std::vector<const WbMindMapNode*> out;
			for (const auto& n : map.nodes)
			{
				if (n.parentId == parentId) out.push_back(&n);
			}
			return out;
		}

		void DrawFilledArrowHead(
			ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush,
			WbVec2 tip, WbVec2 dir, float size)
		{
			if (!rt || !brush) return;
			const WbVec2 n = dir.Normalized();
			if (n.LengthSq() < 1e-6f) return;
			const WbVec2 perp{ -n.y, n.x };
			const WbVec2 b1 = tip - n * size + perp * (size * 0.48f);
			const WbVec2 b2 = tip - n * size - perp * (size * 0.48f);

			ComPtr<ID2D1Factory> factory;
			rt->GetFactory(&factory);
			if (!factory) return;
			ComPtr<ID2D1PathGeometry> geo;
			if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
			ComPtr<ID2D1GeometrySink> sink;
			if (FAILED(geo->Open(&sink)) || !sink) return;
			sink->BeginFigure(ToD2DPt(tip), D2D1_FIGURE_BEGIN_FILLED);
			sink->AddLine(ToD2DPt(b1));
			sink->AddLine(ToD2DPt(b2));
			sink->EndFigure(D2D1_FIGURE_END_CLOSED);
			if (SUCCEEDED(sink->Close()))
			{
				rt->FillGeometry(geo.Get(), brush);
			}
		}

		void DrawPolygonGeometry(
			ID2D1RenderTarget* rt,
			const std::vector<WbVec2>& pts,
			bool closed,
			ID2D1SolidColorBrush* fillBrush,
			ID2D1SolidColorBrush* strokeBrush,
			float strokeWidth,
			ID2D1StrokeStyle* strokeStyle)
		{
			if (!rt || pts.size() < 2) return;
			ComPtr<ID2D1Factory> factory;
			rt->GetFactory(&factory);
			if (!factory) return;
			ComPtr<ID2D1PathGeometry> geo;
			if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
			ComPtr<ID2D1GeometrySink> sink;
			if (FAILED(geo->Open(&sink)) || !sink) return;
			sink->BeginFigure(ToD2DPt(pts[0]), fillBrush ? D2D1_FIGURE_BEGIN_FILLED : D2D1_FIGURE_BEGIN_HOLLOW);
			for (std::size_t i = 1; i < pts.size(); ++i)
			{
				sink->AddLine(ToD2DPt(pts[i]));
			}
			sink->EndFigure(closed ? D2D1_FIGURE_END_CLOSED : D2D1_FIGURE_END_OPEN);
			if (FAILED(sink->Close())) return;
			if (fillBrush && closed) rt->FillGeometry(geo.Get(), fillBrush);
			if (strokeBrush && strokeWidth > 0.0f) rt->DrawGeometry(geo.Get(), strokeBrush, strokeWidth, strokeStyle);
		}
	}

	std::wstring WbUtf8ToWide(std::string_view utf8)
	{
		if (utf8.empty()) return {};
		const int needed = MultiByteToWideChar(
			CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
		if (needed <= 0) return {};
		std::wstring result(static_cast<std::size_t>(needed), L'\0');
		MultiByteToWideChar(
			CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), result.data(), needed);
		return result;
	}

	std::string WbWideToUtf8(std::wstring_view wide)
	{
		if (wide.empty()) return {};
		const int needed = WideCharToMultiByte(
			CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
		if (needed <= 0) return {};
		std::string result(static_cast<std::size_t>(needed), '\0');
		WideCharToMultiByte(
			CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), result.data(), needed, nullptr, nullptr);
		return result;
	}

	NativeSurface::NativeSurface()
	{
		SeedDefaultClassroomData();
	}

	NativeSurface::~NativeSurface()
	{
		CloseInlineEditor(true);
		ReleaseDeviceResources();
		if (inlineEditFont_)
		{
			DeleteObject(inlineEditFont_);
			inlineEditFont_ = nullptr;
		}
		wicFactory_.Reset();
		dwriteFactory_.Reset();
		d2dFactory_.Reset();
	}

	void NativeSurface::SeedDefaultClassroomData()
	{
		rollCall_.SetRosterFromText(
			"\u5f20\u4e09\n\u674e\u56db\n\u738b\u4e94\n\u8d75\u516d\n\u9648\u4e03\n\u6768\u516b\n\u9ec4\u4e5d\n\u5468\u5341");
		lotDraw_.SetOptionsFromText(
			"\u7b2c 1 \u7ec4\n\u7b2c 2 \u7ec4\n\u7b2c 3 \u7ec4\n\u7b2c 4 \u7ec4\n\u5168\u73ed\u9f50\u8bfb\n\u4e0a\u53f0\u6f14\u793a");
		timer_.SetCountdown(300.0);
	}

	void NativeSurface::SetOwnerWindow(HWND wbHwnd) noexcept
	{
		if (ownerHwnd_ != wbHwnd)
		{
			CloseInlineEditor(true);
			ownerHwnd_ = wbHwnd;
		}
	}

	bool NativeSurface::EnsureFactories()
	{
		if (!d2dFactory_)
		{
			D2D1_FACTORY_OPTIONS opts{};
			if (FAILED(D2D1CreateFactory(
				D2D1_FACTORY_TYPE_SINGLE_THREADED,
				__uuidof(ID2D1Factory1),
				&opts,
				reinterpret_cast<void**>(d2dFactory_.GetAddressOf()))))
			{
				return false;
			}
		}
		if (!dwriteFactory_)
		{
			if (FAILED(DWriteCreateFactory(
				DWRITE_FACTORY_TYPE_SHARED,
				__uuidof(IDWriteFactory),
				reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()))))
			{
				return false;
			}
		}
		if (!wicFactory_)
		{
			const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
			(void)coHr;
			if (FAILED(CoCreateInstance(
				CLSID_WICImagingFactory,
				nullptr,
				CLSCTX_INPROC_SERVER,
				IID_PPV_ARGS(&wicFactory_))))
			{
				return false;
			}
		}
		return true;
	}

	void NativeSurface::ReleaseDeviceResources() noexcept
	{
		imageCache_.clear();
		maskCache_.clear();
		cachedTarget_ = nullptr;
	}

	void NativeSurface::ShowToast(std::string utf8Msg, double durationSec)
	{
		toastText_ = std::move(utf8Msg);
		toastRemainingSec_ = (std::max)(durationSec, 0.5);
		MarkDirty();
	}

	WbColor NativeSurface::ContrastInkColor() const noexcept
	{
		const WbColor bg = WbColor::FromRgbHex(currentBgRgb_);
		return bg.IsLight() ? WbColor::FromRgbHex(0x1A1A1A) : WbColor::White();
	}

	WbVec2 NativeSurface::CanvasCenterWorld() const noexcept
	{
		return interaction_.Viewport().ScreenToWorld({
			static_cast<float>(client_.cx) * 0.5f,
			static_cast<float>(client_.cy) * 0.48f
		});
	}

	void NativeSurface::ApplyConfigToState(const WbProConfigSnapshot& cfg)
	{
		cfg_ = cfg;
		WbSnapOptions so = interaction_.SnapOptions();
		so.enabled = cfg.snapEnabled;
		so.snapToGrid = cfg.snapToGrid;
		interaction_.SetSnapOptions(so);

		if (!cfg.rollCallRoster.empty() && cfg.rollCallRoster != appliedRoster_)
		{
			appliedRoster_ = cfg.rollCallRoster;
			rollCall_.SetRosterFromText(cfg.rollCallRoster);
		}
	}

	void NativeSurface::SyncFromDraw3(
		int pageIndex,
		int totalPages,
		std::uint32_t bgRgb,
		int pattern,
		double panX,
		double panY,
		SIZE client,
		const WbUi3ThemeSnapshot& theme,
		const WbProConfigSnapshot& cfg)
	{
		client_.cx = (std::max)(static_cast<int>(client.cx), 1);
		client_.cy = (std::max)(static_cast<int>(client.cy), 1);
		theme_ = theme;
		currentBgRgb_ = bgRgb;
		currentPattern_ = std::clamp(pattern, 0, 10);

		const bool prevSmart = cfg_.smartPenEnabled;
		ApplyConfigToState(cfg);
		if (cfg.smartPenEnabled != prevSmart && cfg.smartPenEnabled && passiveTool_ == PassiveTool::None)
		{
			passiveTool_ = PassiveTool::SmartPen;
		}

		// Ensure document holds at least totalPages without polluting undo stack.
		const int safeTotal = (std::max)(totalPages, 1);
		auto& doc = store_.MutableDocumentNoUndo();
		while (static_cast<int>(doc.pages.size()) < safeTotal)
		{
			WbPage p;
			p.id = store_.AllocateId();
			p.name = "Page " + std::to_string(doc.pages.size() + 1);
			p.bgColor = WbColor::FromRgbHex(bgRgb);
			p.pattern = static_cast<WbExtendedPattern>(currentPattern_);
			doc.pages.push_back(std::move(p));
		}

		const std::size_t targetIdx = static_cast<std::size_t>(std::clamp(pageIndex, 0, static_cast<int>(doc.pages.size()) - 1));
		if (targetIdx != store_.ActivePageIndex())
		{
			CloseInlineEditor(false);
			interaction_.ClearSelection();
			store_.SetActivePageIndex(targetIdx);
			MarkDirty();
		}

		if (auto* pg = store_.ActivePage())
		{
			pg->bgColor = WbColor::FromRgbHex(bgRgb);
			pg->pattern = static_cast<WbExtendedPattern>(currentPattern_);
		}

		if (!panSynced_)
		{
			lastDraw3PanX_ = panX;
			lastDraw3PanY_ = panY;
			panSynced_ = true;
		}
		else
		{
			const double dx = panX - lastDraw3PanX_;
			const double dy = panY - lastDraw3PanY_;
			if (std::fabs(dx) > 0.01 || std::fabs(dy) > 0.01)
			{
				interaction_.Viewport().PanBy(dx, dy);
				lastDraw3PanX_ = panX;
				lastDraw3PanY_ = panY;
				if (inlineEditHwnd_) RepositionInlineEdit();
				MarkDirty();
			}
		}
	}

	bool NativeSurface::HasActiveOverlayOrTool() const noexcept
	{
		if (passiveTool_ != PassiveTool::None) return true;
		if (subStrip_ != SubStripKind::None) return true;
		if (inlineEditHwnd_ != nullptr) return true;
		if (pageDrawerOpen_ || timerHudOpen_ || rollCallHudOpen_ || diceHudOpen_) return true;
		if (curtain_.active || spotlight_.active || magnifier_.active) return true;
		if (ruler_.visible || setSquare_.visible || protractor_.visible || compass_.visible) return true;
		if (!miniBoards_.Boards().empty()) return true;
		if (interaction_.HasSelection()) return true;
		if (const auto* pg = store_.ActivePage())
		{
			if (!pg->objects.empty() || pg->bgImageAssetId != kWbInvalidId) return true;
		}
		return toastRemainingSec_ > 0.0;
	}

	bool NativeSurface::NeedsContinuousFrames() const noexcept
	{
		return (timerHudOpen_ && timer_.IsRunning()) || toastRemainingSec_ > 0.0;
	}

	void NativeSurface::Tick(double dtSec)
	{
		const double dt = std::clamp(dtSec, 0.0, 0.5);
		if (timer_.Tick(dt))
		{
			MessageBeep(MB_ICONASTERISK);
			ShowToast("\u8ba1\u65f6\u7ed3\u675f", 3.0);
		}
		else if (timerHudOpen_ && timer_.IsRunning())
		{
			MarkDirty();
		}
		if (toastRemainingSec_ > 0.0)
		{
			toastRemainingSec_ = (std::max)(0.0, toastRemainingSec_ - dt);
			MarkDirty();
		}
	}

	bool NativeSurface::DispatchAction(std::uint32_t wbNativeAction)
	{
		CloseInlineEditor(false);
		switch (wbNativeAction)
		{
		case kActSelect:
			if (passiveTool_ == PassiveTool::Select)
			{
				passiveTool_ = PassiveTool::None;
				interaction_.ClearSelection();
			}
			else
			{
				passiveTool_ = PassiveTool::Select;
				interaction_.SetTool(WbToolMode::Select);
			}
			subStrip_ = SubStripKind::None;
			break;
		case kActLasso:
			passiveTool_ = (passiveTool_ == PassiveTool::Lasso) ? PassiveTool::None : PassiveTool::Lasso;
			interaction_.SetTool(passiveTool_ == PassiveTool::Lasso ? WbToolMode::Lasso : WbToolMode::Select);
			subStrip_ = SubStripKind::None;
			break;
		case kActSmartPenToggle:
			if (passiveTool_ == PassiveTool::SmartPen)
			{
				passiveTool_ = PassiveTool::None;
				ShowToast("\u667a\u80fd\u7b14\u5df2\u5173\u95ed", 1.2);
			}
			else
			{
				passiveTool_ = PassiveTool::SmartPen;
				ShowToast("\u667a\u80fd\u7b14\u5df2\u5f00\u542f", 1.4);
			}
			break;
		case kActInsertImage:
			return PickImageWithDialog(false);
		case kActInsertText:
			PlaceTextObject(false);
			break;
		case kActInsertSticky:
			PlaceTextObject(true);
			break;
		case kActInsertMindMap:
			PlaceMindMapObject();
			break;
		case kActFunctionPlot:
			PlaceFunctionPlotObject(WbFunctionKind::Sine);
			subStrip_ = SubStripKind::Functions;
			break;
		case kActSolid3D:
			PlaceSolid3DObject(WbShapeKind::SolidCube);
			subStrip_ = SubStripKind::Solids3D;
			break;
		case kActShapePicker:
			if (subStrip_ == SubStripKind::Shapes)
			{
				subStrip_ = SubStripKind::None;
				if (passiveTool_ == PassiveTool::ShapeDraw) passiveTool_ = PassiveTool::None;
			}
			else
			{
				subStrip_ = SubStripKind::Shapes;
				passiveTool_ = PassiveTool::ShapeDraw;
			}
			break;
		case kActRuler:
			ruler_.visible = !ruler_.visible;
			break;
		case kActSetSquare:
			setSquare_.visible = !setSquare_.visible;
			break;
		case kActProtractor:
			protractor_.visible = !protractor_.visible;
			break;
		case kActCompass:
			compass_.visible = !compass_.visible;
			break;
		case kActCurtain:
			if (!curtain_.active) { curtain_.Reset(); curtain_.active = true; }
			else curtain_.active = false;
			break;
		case kActSpotlight:
			spotlight_.active = !spotlight_.active;
			if (spotlight_.active)
			{
				spotlight_.center = { static_cast<float>(client_.cx) * 0.5f, static_cast<float>(client_.cy) * 0.5f };
			}
			break;
		case kActMagnifier:
			magnifier_.active = !magnifier_.active;
			if (magnifier_.active)
			{
				magnifier_.center = { static_cast<float>(client_.cx) * 0.5f, static_cast<float>(client_.cy) * 0.5f };
			}
			break;
		case kActScratchMask:
			if (subStrip_ == SubStripKind::MaskTools)
			{
				subStrip_ = SubStripKind::None;
				if (passiveTool_ == PassiveTool::MaskRect || passiveTool_ == PassiveTool::MaskBrush)
				{
					passiveTool_ = PassiveTool::None;
				}
			}
			else
			{
				subStrip_ = SubStripKind::MaskTools;
				passiveTool_ = PassiveTool::MaskRect;
			}
			break;
		case kActMiniBoard:
		{
			const float off = static_cast<float>(miniBoards_.Boards().size() % 5) * 26.0f;
			WbMiniBoard& mb = miniBoards_.AddBoard("Mini Board",
				{ 140.0f + off, 120.0f + off, 440.0f, 300.0f }, WbColor::DarkBoard());
			activeMiniBoardId_ = mb.id;
			break;
		}
		case kActTimer:
			timerHudOpen_ = !timerHudOpen_;
			break;
		case kActRollCall:
			rollCallHudOpen_ = !rollCallHudOpen_;
			break;
		case kActDice:
			lotFocusMode_ = false;
			diceHudOpen_ = !diceHudOpen_;
			break;
		case kActLotDraw:
			lotFocusMode_ = true;
			diceHudOpen_ = true;
			lotDraw_.DrawOne();
			break;
		case kActTogglePageDrawer:
			pageDrawerOpen_ = !pageDrawerOpen_;
			break;
		case kActExportPdf:
			return ExportWithDialog(WbExportFormat::Pdf);
		case kActExportPng:
			return ExportWithDialog(WbExportFormat::Png);
		case kActExportJpg:
			return ExportWithDialog(WbExportFormat::Jpg);
		case kActExportBmp:
			return ExportWithDialog(WbExportFormat::Bmp);
		case kActSaveProject:
			return SaveProjectWithDialog(false);
		case kActOpenProject:
			return OpenProjectWithDialog();
		case kActPickBgImage:
			return PickImageWithDialog(true);
		case kActClearBgImage:
			store_.SetPageBackgroundImage(store_.ActivePageIndex(), kWbInvalidId, 1.0f);
			ShowToast("\u5df2\u6e05\u9664\u80cc\u666f\u56fe\u7247", 1.2);
			break;
		default:
			return false;
		}
		MarkDirty();
		return true;
	}

	std::vector<NativeSurface::FloatingButton> NativeSurface::BuildSubStripButtons(const WbUi3Palette& pal) const
	{
		std::vector<FloatingButton> btns;
		if (subStrip_ == SubStripKind::None && passiveTool_ != PassiveTool::SmartPen && !ruler_.visible && !setSquare_.visible && !compass_.visible && !curtain_.active && !spotlight_.active && !magnifier_.active)
		{
			return btns;
		}

		const float s = pal.scale;
		const float h = 30.0f * s;
		const float gap = pal.buttonGap;
		const float y = 16.0f * s;

		struct Spec { int cmd; const wchar_t* label; float w; bool active; bool danger; };
		std::vector<Spec> specs;

		if (subStrip_ == SubStripKind::Shapes)
		{
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Line), L"\u7ebf", 34, activeShapeKind_ == WbShapeKind::Line, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Arrow), L"\u7bad\u5934", 44, activeShapeKind_ == WbShapeKind::Arrow, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Rect), L"\u77e9\u5f62", 44, activeShapeKind_ == WbShapeKind::Rect, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::RoundRect), L"\u5706\u77e9", 44, activeShapeKind_ == WbShapeKind::RoundRect, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Circle), L"\u5706", 34, activeShapeKind_ == WbShapeKind::Circle, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Triangle), L"\u4e09\u89d2", 44, activeShapeKind_ == WbShapeKind::Triangle, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Diamond), L"\u83f1\u5f62", 44, activeShapeKind_ == WbShapeKind::Diamond, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Parallelogram), L"\u5e73\u884c", 44, activeShapeKind_ == WbShapeKind::Parallelogram, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Trapezoid), L"\u68af\u5f62", 44, activeShapeKind_ == WbShapeKind::Trapezoid, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::Star5), L"\u4e94\u89d2", 44, activeShapeKind_ == WbShapeKind::Star5, false });
			specs.push_back({ 1999, L"\u00d7", 28, false, false });
		}
		else if (subStrip_ == SubStripKind::Functions)
		{
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Linear), L"ax+b", 46, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Quadratic), L"x\u00b2", 34, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Cubic), L"x\u00b3", 34, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Sine), L"sin", 38, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Cosine), L"cos", 38, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Tangent), L"tan", 38, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Reciprocal), L"1/x", 38, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Exponential), L"exp", 38, false, false });
			specs.push_back({ 1100 + static_cast<int>(WbFunctionKind::Logarithm), L"ln", 34, false, false });
			specs.push_back({ 1999, L"\u00d7", 28, false, false });
		}
		else if (subStrip_ == SubStripKind::Solids3D)
		{
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidCube), L"\u6b63\u65b9\u4f53", 54, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidCuboid), L"\u957f\u65b9\u4f53", 54, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidCylinder), L"\u5706\u67f1", 46, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidCone), L"\u5706\u9525", 46, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidPyramid), L"\u68f1\u9525", 46, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidPrism), L"\u68f1\u67f1", 46, false, false });
			specs.push_back({ 1000 + static_cast<int>(WbShapeKind::SolidSphere), L"\u7403\u4f53", 46, false, false });
			specs.push_back({ 1999, L"\u00d7", 28, false, false });
		}
		else if (subStrip_ == SubStripKind::MaskTools)
		{
			specs.push_back({ 1200, L"\u6846\u9009\u8499\u5c42", 68, passiveTool_ == PassiveTool::MaskRect, false });
			specs.push_back({ 1201, L"\u522e\u5f00\u7b14", 58, passiveTool_ == PassiveTool::MaskBrush, false });
			specs.push_back({ 1202, L"\u5168\u90e8\u63ed\u5f00", 68, false, false });
			specs.push_back({ 1999, L"\u00d7", 28, false, false });
		}
		else
		{
			if (passiveTool_ == PassiveTool::SmartPen) specs.push_back({ 1300, L"\u667a\u80fd\u7b14: \u5f00", 78, true, false });
			if (setSquare_.visible) specs.push_back({ 1301, setSquare_.kind == WbSetSquareKind::Deg45_45_90 ? L"\u4e09\u89d2 45\u00b0" : L"\u4e09\u89d2 30/60\u00b0", 78, false, false });
			if (compass_.visible) specs.push_back({ 1302, L"\u5706\u89c4\u753b\u5706", 68, false, false });
			if (curtain_.active)
			{
				specs.push_back({ 1303, L"\u5e55\u5e03\u900f\u89c6", 68, curtain_.peekMode, false });
				specs.push_back({ 1304, L"\u91cd\u7f6e\u5e55\u5e03", 68, false, false });
			}
			if (spotlight_.active) specs.push_back({ 1305, spotlight_.shape == WbSpotlightShape::Circle ? L"\u805a\u5149:\u5706" : L"\u805a\u5149:\u77e9", 64, false, false });
			if (magnifier_.active) specs.push_back({ 1306, magnifier_.shape == WbMagnifierShape::Circle ? L"\u653e\u5927:\u5706" : L"\u653e\u5927:\u65b9", 64, false, false });
		}

		if (specs.empty()) return btns;
		float totalW = -gap;
		for (const auto& sp : specs) totalW += sp.w * s + gap;
		float x = (static_cast<float>(client_.cx) - totalW) * 0.5f;
		x = (std::max)(x, 12.0f * s);
		for (const auto& sp : specs)
		{
			const float bw = sp.w * s;
			btns.push_back({ sp.cmd, D2D1::RectF(x, y, x + bw, y + h), sp.label, sp.active, sp.danger });
			x += bw + gap;
		}
		return btns;
	}

	std::vector<NativeSurface::FloatingButton> NativeSurface::BuildContextBarButtons(const WbUi3Palette& pal) const
	{
		std::vector<FloatingButton> btns;
		if (!interaction_.HasSelection()) return btns;
		if (interaction_.DragMode() == WbDragMode::Move ||
			interaction_.DragMode() == WbDragMode::Resize ||
			interaction_.DragMode() == WbDragMode::Rotate)
		{
			return btns;
		}

		const WbRect wb = interaction_.GetSelectionWorldBounds(store_);
		if (wb.Empty()) return btns;
		const WbRect sb = interaction_.Viewport().WorldRectToScreen(wb);

		const bool isLocked = interaction_.SelectionContainsLocked(store_);
		const bool isInf = interaction_.SelectionIsSingleInfiniteClone(store_);
		const bool isGrouped = interaction_.SelectionIsGrouped(store_);
		const bool multi = interaction_.SelectedIds().size() >= 2;

		struct Spec { ContextAction a; const wchar_t* label; float w; bool active; bool danger; };
		std::vector<Spec> specs;
		specs.push_back({ ContextAction::Clone, L"\u590d\u5236", 42, false, false });
		specs.push_back({ ContextAction::ToggleInfiniteClone, L"\u221e\u514b\u9686", 54, isInf, false });
		if (multi || isGrouped)
		{
			specs.push_back({ ContextAction::GroupToggle, isGrouped ? L"\u89e3\u7ec4" : L"\u7ec4\u5408", 42, isGrouped, false });
		}
		specs.push_back({ ContextAction::LockToggle, isLocked ? L"\u89e3\u9501" : L"\u9501\u5b9a", 42, isLocked, false });
		specs.push_back({ ContextAction::BringFront, L"\u7f6e\u9876", 42, false, false });
		specs.push_back({ ContextAction::SendBack, L"\u7f6e\u5e95", 42, false, false });
		if (multi)
		{
			specs.push_back({ ContextAction::AlignLeft, L"\u5de6\u9f50", 42, false, false });
			specs.push_back({ ContextAction::AlignCenterX, L"\u5c45\u4e2d", 42, false, false });
		}
		specs.push_back({ ContextAction::AddMask, L"\u8499\u5c42", 42, false, false });
		specs.push_back({ ContextAction::Delete, L"\u5220\u9664", 42, false, true });

		const float s = pal.scale;
		const float gap = pal.buttonGap;
		const float h = 28.0f * s;
		float totalW = -gap;
		for (const auto& sp : specs) totalW += sp.w * s + gap;

		float x = sb.CenterX() - totalW * 0.5f;
		x = std::clamp(x, 12.0f * s, (std::max)(12.0f * s, static_cast<float>(client_.cx) - totalW - 12.0f * s));
		float y = sb.Top() - h - 42.0f * s;
		if (y < 52.0f * s) y = (std::min)(sb.Bottom() + 14.0f * s, static_cast<float>(client_.cy) - h - 76.0f * s);

		for (const auto& sp : specs)
		{
			const float bw = sp.w * s;
			btns.push_back({ static_cast<int>(sp.a), D2D1::RectF(x, y, x + bw, y + h), sp.label, sp.active, sp.danger });
			x += bw + gap;
		}
		return btns;
	}

	D2D1_RECT_F NativeSurface::ComputeDrawerRect(const WbUi3Palette& pal) const noexcept
	{
		const float s = pal.scale;
		const float w = 188.0f * s;
		const float top = 16.0f * s;
		const float bot = (std::max)(top + 120.0f * s, static_cast<float>(client_.cy) - 86.0f * s);
		return D2D1::RectF(static_cast<float>(client_.cx) - w - 12.0f * s, top, static_cast<float>(client_.cx) - 12.0f * s, bot);
	}

	D2D1_RECT_F NativeSurface::ComputeTimerHudRect(const WbUi3Palette& pal) const noexcept
	{
		const float s = pal.scale;
		return D2D1::RectF(timerHudPos_.x, timerHudPos_.y, timerHudPos_.x + 244.0f * s, timerHudPos_.y + 146.0f * s);
	}

	D2D1_RECT_F NativeSurface::ComputeRollCallHudRect(const WbUi3Palette& pal) const noexcept
	{
		const float s = pal.scale;
		return D2D1::RectF(rollCallHudPos_.x, rollCallHudPos_.y, rollCallHudPos_.x + 266.0f * s, rollCallHudPos_.y + 180.0f * s);
	}

	D2D1_RECT_F NativeSurface::ComputeDiceHudRect(const WbUi3Palette& pal) const noexcept
	{
		const float s = pal.scale;
		return D2D1::RectF(diceHudPos_.x, diceHudPos_.y, diceHudPos_.x + 272.0f * s, diceHudPos_.y + 182.0f * s);
	}

	NativeSurface::DrawerAction NativeSurface::HitTestDrawer(
		WbVec2 pt, const WbUi3Palette& pal, std::size_t* outPageIdx) const noexcept
	{
		if (!pageDrawerOpen_) return DrawerAction::None;
		const float s = pal.scale;
		const D2D1_RECT_F dr = ComputeDrawerRect(pal);
		if (!RectContains(dr, pt)) return DrawerAction::None;

		const D2D1_RECT_F closeBtn{ dr.right - 30.0f * s, dr.top + 8.0f * s, dr.right - 8.0f * s, dr.top + 30.0f * s };
		if (RectContains(closeBtn, pt)) return DrawerAction::Close;

		const float footH = 40.0f * s;
		const float footTop = dr.bottom - footH;
		if (pt.y >= footTop)
		{
			const float bw = (dr.right - dr.left - 16.0f * s) / 5.0f;
			const int idx = std::clamp(static_cast<int>((pt.x - dr.left - 8.0f * s) / (std::max)(bw, 1.0f)), 0, 4);
			constexpr std::array<DrawerAction, 5> kActs{
				DrawerAction::AddPage,
				DrawerAction::DuplicatePage,
				DrawerAction::MoveUp,
				DrawerAction::MoveDown,
				DrawerAction::DeletePage
			};
			if (outPageIdx) *outPageIdx = store_.ActivePageIndex();
			return kActs[static_cast<std::size_t>(idx)];
		}

		const float listTop = dr.top + 40.0f * s;
		if (pt.y >= listTop && pt.y < footTop)
		{
			const float cardH = 88.0f * s;
			const float gap = 10.0f * s;
			const float relY = pt.y - listTop + pageDrawerScrollY_;
			if (relY >= 0.0f)
			{
				const std::size_t idx = static_cast<std::size_t>(relY / (cardH + gap));
				if (idx < store_.PageCount())
				{
					if (outPageIdx) *outPageIdx = idx;
					return DrawerAction::SelectPage;
				}
			}
		}
		return DrawerAction::None;
	}

	NativeSurface::HudButton NativeSurface::HitTestTimerHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept
	{
		if (!timerHudOpen_) return HudButton::None;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeTimerHudRect(pal);
		if (!RectContains(r, pt)) return HudButton::None;
		if (RectContains(D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 28.0f * s), pt))
			return HudButton::Close;
		if (pt.y <= r.top + 32.0f * s) return HudButton::HeaderDrag;
		const float by = r.bottom - 36.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 35.0f * s) / 4.0f;
			if (pt.x < x0 + bw) return HudButton::TimerToggle;
			if (pt.x < x0 + bw * 2.0f + 5.0f * s) return HudButton::TimerReset;
			if (pt.x < x0 + bw * 3.0f + 10.0f * s) return HudButton::TimerAddMinute;
			return HudButton::TimerToggleMode;
		}
		return HudButton::None;
	}

	NativeSurface::HudButton NativeSurface::HitTestRollCallHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept
	{
		if (!rollCallHudOpen_) return HudButton::None;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeRollCallHudRect(pal);
		if (!RectContains(r, pt)) return HudButton::None;
		if (RectContains(D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 28.0f * s), pt))
			return HudButton::Close;
		if (pt.y <= r.top + 32.0f * s) return HudButton::HeaderDrag;
		const float by = r.bottom - 36.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 30.0f * s) / 3.0f;
			if (pt.x < x0 + bw) return HudButton::RollDraw1;
			if (pt.x < x0 + bw * 2.0f + 5.0f * s) return HudButton::RollDraw3;
			return HudButton::RollReset;
		}
		return HudButton::None;
	}

	NativeSurface::HudButton NativeSurface::HitTestDiceHud(WbVec2 pt, const WbUi3Palette& pal) const noexcept
	{
		if (!diceHudOpen_) return HudButton::None;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeDiceHudRect(pal);
		if (!RectContains(r, pt)) return HudButton::None;
		if (RectContains(D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 28.0f * s), pt))
			return HudButton::Close;
		if (pt.y <= r.top + 32.0f * s) return HudButton::HeaderDrag;
		const float by = r.bottom - 36.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 35.0f * s) / 4.0f;
			if (pt.x < x0 + bw) return HudButton::DiceRoll;
			if (pt.x < x0 + bw * 2.0f + 5.0f * s) return HudButton::DiceMinus;
			if (pt.x < x0 + bw * 3.0f + 10.0f * s) return HudButton::DicePlus;
			return HudButton::LotDraw;
		}
		return HudButton::None;
	}

	bool NativeSurface::HitTest(POINT client) const noexcept
	{
		const WbVec2 pt{ static_cast<float>(client.x), static_cast<float>(client.y) };
		const WbUi3Palette pal = ResolveUi3Palette(theme_);

		if (dragTarget_ != DragTarget::None) return true;
		if (inlineEditHwnd_ != nullptr) return true;

		for (const auto& b : BuildSubStripButtons(pal))
		{
			if (RectContains(b.rect, pt)) return true;
		}
		if (pageDrawerOpen_ && RectContains(ComputeDrawerRect(pal), pt)) return true;
		if (timerHudOpen_ && RectContains(ComputeTimerHudRect(pal), pt)) return true;
		if (rollCallHudOpen_ && RectContains(ComputeRollCallHudRect(pal), pt)) return true;
		if (diceHudOpen_ && RectContains(ComputeDiceHudRect(pal), pt)) return true;

		for (const auto& mb : miniBoards_.Boards())
		{
			if (mb.HitTest(pt, kMiniBoardTitleH) != WbMiniBoardHit::None) return true;
		}

		for (const auto& b : BuildContextBarButtons(pal))
		{
			if (RectContains(b.rect, pt)) return true;
		}

		if (curtain_.active)
		{
			const WbRect cr{ 0.0f, 0.0f, static_cast<float>(client_.cx), static_cast<float>(client_.cy) };
			if (curtain_.HitTestEdge(cr, pt, 22.0f * pal.scale) != WbCurtainEdge::None) return true;
		}
		if (spotlight_.active && spotlight_.HitTest(pt, 18.0f * pal.scale) != WbSpotlightHit::None) return true;
		if (magnifier_.active && magnifier_.ContainsPoint(pt)) return true;

		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(pt);
		if (compass_.visible)
		{
			const float hr = 22.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
			if (compass_.HitTestPivot(worldPt, hr) || compass_.HitTestStylus(worldPt, hr)) return true;
		}
		if (protractor_.visible)
		{
			const float hr = 22.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
			if (WbVec2::Distance(worldPt, protractor_.RayEndpointA()) <= hr ||
				WbVec2::Distance(worldPt, protractor_.RayEndpointB()) <= hr ||
				protractor_.ContainsPoint(worldPt))
			{
				return true;
			}
		}
		if (setSquare_.visible && setSquare_.ContainsPoint(worldPt)) return true;
		if (ruler_.visible && ruler_.ContainsPoint(worldPt)) return true;

		if (passiveTool_ != PassiveTool::None) return true;
		if (interaction_.HasSelection())
		{
			const WbOrientedBox ob = interaction_.GetSelectionOrientedBox(store_);
			if (ob.valid && HitTestTransformHandles(ob, pt, interaction_.Viewport(), 12.0f, 28.0f) != WbHandleKind::None)
			{
				return true;
			}
		}
		return false;
	}

	WbVec2 NativeSurface::SnapPointToActiveStraightedge(WbVec2 worldPt) const noexcept
	{
		if (ruler_.visible)
		{
			const auto res = ruler_.SnapPointToEdge(worldPt, 24.0f / (std::max)(interaction_.Viewport().zoom, 0.25f));
			if (res.snapped) return res.point;
		}
		if (setSquare_.visible)
		{
			const auto res = setSquare_.SnapPointToEdge(worldPt, 24.0f / (std::max)(interaction_.Viewport().zoom, 0.25f));
			if (res.snapped) return res.point;
		}
		return worldPt;
	}

	bool NativeSurface::OnPointerDown(
		POINT client, bool rightButton, bool middleButton, bool shift, bool ctrl, bool alt, double timeSec)
	{
		const WbVec2 screenPt{ static_cast<float>(client.x), static_cast<float>(client.y) };
		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(screenPt);
		const WbUi3Palette pal = ResolveUi3Palette(theme_);

		dragStartScreen_ = screenPt;
		dragLastScreen_ = screenPt;
		dragStartWorld_ = worldPt;

		// 1. Sub-strip pill controls.
		if (!rightButton && !middleButton)
		{
			for (const auto& b : BuildSubStripButtons(pal))
			{
				if (RectContains(b.rect, screenPt))
				{
					ExecuteSubStripCommand(b.cmd);
					return true;
				}
			}
		}

		// 2. Page drawer.
		if (pageDrawerOpen_)
		{
			std::size_t idx = 0;
			const DrawerAction da = HitTestDrawer(screenPt, pal, &idx);
			if (da != DrawerAction::None)
			{
				ExecuteDrawerAction(da, idx);
				return true;
			}
			if (RectContains(ComputeDrawerRect(pal), screenPt)) return true;
		}

		// 3. Classroom HUD cards.
		if (timerHudOpen_)
		{
			const HudButton hb = HitTestTimerHud(screenPt, pal);
			if (hb != HudButton::None)
			{
				if (hb == HudButton::Close) timerHudOpen_ = false;
				else if (hb == HudButton::HeaderDrag) dragTarget_ = DragTarget::TimerHudDrag;
				else if (hb == HudButton::TimerToggle) timer_.ToggleStartPause();
				else if (hb == HudButton::TimerReset) timer_.Reset();
				else if (hb == HudButton::TimerAddMinute) timer_.SetCountdown(timer_.RemainingSeconds() + 60.0);
				else if (hb == HudButton::TimerToggleMode)
				{
					if (timer_.Mode() == WbTimerMode::Countdown) timer_.SetStopwatch();
					else timer_.SetCountdown(300.0);
				}
				MarkDirty();
				return true;
			}
			if (RectContains(ComputeTimerHudRect(pal), screenPt)) return true;
		}
		if (rollCallHudOpen_)
		{
			const HudButton hb = HitTestRollCallHud(screenPt, pal);
			if (hb != HudButton::None)
			{
				if (hb == HudButton::Close) rollCallHudOpen_ = false;
				else if (hb == HudButton::HeaderDrag) dragTarget_ = DragTarget::RollCallHudDrag;
				else if (hb == HudButton::RollDraw1) rollCall_.Draw(1);
				else if (hb == HudButton::RollDraw3) rollCall_.Draw(3);
				else if (hb == HudButton::RollReset) rollCall_.ResetPool();
				MarkDirty();
				return true;
			}
			if (RectContains(ComputeRollCallHudRect(pal), screenPt)) return true;
		}
		if (diceHudOpen_)
		{
			const HudButton hb = HitTestDiceHud(screenPt, pal);
			if (hb != HudButton::None)
			{
				if (hb == HudButton::Close) diceHudOpen_ = false;
				else if (hb == HudButton::HeaderDrag) dragTarget_ = DragTarget::DiceHudDrag;
				else if (hb == HudButton::DiceRoll) { lotFocusMode_ = false; dice_.Roll(); }
				else if (hb == HudButton::DiceMinus) dice_.SetDiceCount(dice_.DiceCount() - 1);
				else if (hb == HudButton::DicePlus) dice_.SetDiceCount(dice_.DiceCount() + 1);
				else if (hb == HudButton::LotDraw) { lotFocusMode_ = true; lotDraw_.DrawOne(); }
				MarkDirty();
				return true;
			}
			if (RectContains(ComputeDiceHudRect(pal), screenPt)) return true;
		}

		// 4. Mini-boards (front-to-back).
		auto& boards = miniBoards_.Boards();
		for (std::size_t i = boards.size(); i-- > 0;)
		{
			const WbId bid = boards[i].id;
			const WbMiniBoardHit mh = boards[i].HitTest(screenPt, kMiniBoardTitleH);
			if (mh == WbMiniBoardHit::None) continue;
			miniBoards_.BringToFront(bid);
			activeMiniBoardId_ = bid;
			WbMiniBoard* mb = miniBoards_.FindBoard(bid);
			if (!mb) return true;
			switch (mh)
			{
			case WbMiniBoardHit::CloseButton:
				miniBoards_.RemoveBoard(bid);
				activeMiniBoardId_ = kWbInvalidId;
				break;
			case WbMiniBoardHit::MinimizeButton:
				mb->ToggleMinimized();
				break;
			case WbMiniBoardHit::AddPageButton:
				mb->AddPage();
				break;
			case WbMiniBoardHit::PrevPageButton:
				mb->PrevPage();
				break;
			case WbMiniBoardHit::NextPageButton:
				mb->NextPage();
				break;
			case WbMiniBoardHit::ClearButton:
				mb->ClearCurrentPage();
				break;
			case WbMiniBoardHit::StampButton:
			{
				const WbVec2 wp = interaction_.Viewport().ScreenToWorld({ mb->rect.Left() + 20.0f, mb->rect.Top() + 20.0f });
				WbObject stamped = mb->ExportStampObject(store_.AllocateId(), wp, mb->rect.width, kMiniBoardTitleH);
				store_.AddObject(std::move(stamped), true);
				ShowToast("\u5df2\u8d34\u56de\u753b\u5e03", 1.4);
				break;
			}
			case WbMiniBoardHit::TitleBar:
				dragTarget_ = DragTarget::MiniBoardDrag;
				break;
			case WbMiniBoardHit::ResizeSE:
				dragTarget_ = DragTarget::MiniBoardResize;
				break;
			case WbMiniBoardHit::Canvas:
			{
				dragTarget_ = DragTarget::MiniBoardDraw;
				const WbRect cr = mb->CanvasRect(kMiniBoardTitleH);
				WbStrokeData st;
				st.style = WbPenStyle::Ballpoint;
				st.color = mb->penColor;
				st.baseWidth = mb->penWidth;
				st.points.push_back({ screenPt.x - cr.Left(), screenPt.y - cr.Top(), 1.0f, static_cast<float>(timeSec) });
				mb->AddStroke(std::move(st));
				break;
			}
			case WbMiniBoardHit::None:
			default:
				break;
			}
			MarkDirty();
			return true;
		}

		// 5. Floating selection context action bar.
		if (!rightButton && !middleButton && interaction_.HasSelection())
		{
			for (const auto& b : BuildContextBarButtons(pal))
			{
				if (RectContains(b.rect, screenPt))
				{
					ExecuteContextAction(static_cast<ContextAction>(b.cmd));
					return true;
				}
			}
		}

		// 6. Curtain / Spotlight / Magnifier drags.
		if (curtain_.active)
		{
			const WbRect cr{ 0.0f, 0.0f, static_cast<float>(client_.cx), static_cast<float>(client_.cy) };
			const WbCurtainEdge edge = curtain_.HitTestEdge(cr, screenPt, 22.0f * pal.scale);
			if (edge != WbCurtainEdge::None)
			{
				activeCurtainEdge_ = edge;
				dragTarget_ = DragTarget::CurtainEdge;
				return true;
			}
		}
		if (spotlight_.active)
		{
			const WbSpotlightHit sh = spotlight_.HitTest(screenPt, 18.0f * pal.scale);
			if (sh != WbSpotlightHit::None)
			{
				activeSpotlightHit_ = sh;
				dragTarget_ = (sh == WbSpotlightHit::Move) ? DragTarget::SpotlightMove : DragTarget::SpotlightResize;
				return true;
			}
		}
		if (magnifier_.active && magnifier_.ContainsPoint(screenPt))
		{
			dragTarget_ = DragTarget::MagnifierMove;
			return true;
		}

		// 7. Subject tools.
		if (compass_.visible)
		{
			const float hr = 22.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
			if (compass_.HitTestStylus(worldPt, hr)) { dragTarget_ = DragTarget::CompassStylus; return true; }
			if (compass_.HitTestPivot(worldPt, hr)) { dragTarget_ = DragTarget::CompassPivot; return true; }
		}
		if (protractor_.visible)
		{
			const float hr = 22.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
			if (WbVec2::Distance(worldPt, protractor_.RayEndpointA()) <= hr) { dragTarget_ = DragTarget::ProtractorRayA; return true; }
			if (WbVec2::Distance(worldPt, protractor_.RayEndpointB()) <= hr) { dragTarget_ = DragTarget::ProtractorRayB; return true; }
			if (protractor_.ContainsPoint(worldPt)) { dragTarget_ = DragTarget::ProtractorMove; return true; }
		}
		if (setSquare_.visible && setSquare_.ContainsPoint(worldPt))
		{
			dragTarget_ = DragTarget::SetSquareMove;
			return true;
		}
		if (ruler_.visible && ruler_.ContainsPoint(worldPt))
		{
			dragTarget_ = DragTarget::RulerMove;
			return true;
		}

		if (inlineEditHwnd_) CloseInlineEditor(false);

		// 8. Active WhiteboardPro tool.
		if (passiveTool_ == PassiveTool::SmartPen)
		{
			dragTarget_ = DragTarget::SmartStroke;
			const WbVec2 snapped = SnapPointToActiveStraightedge(worldPt);
			liveStroke_ = {};
			liveStroke_.style = WbPenStyle::SmartPen;
			liveStroke_.color = ContrastInkColor();
			liveStroke_.baseWidth = 3.0f;
			liveStroke_.smoothed = true;
			liveStroke_.points.push_back({ snapped.x, snapped.y, 1.0f, 0.0f });
			MarkDirty();
			return true;
		}
		if (passiveTool_ == PassiveTool::MaskRect)
		{
			dragTarget_ = DragTarget::DrawingMaskRect;
			hasLiveMaskRect_ = true;
			liveMaskRect_ = { worldPt.x, worldPt.y, 0.0f, 0.0f };
			MarkDirty();
			return true;
		}
		if (passiveTool_ == PassiveTool::MaskBrush)
		{
			dragTarget_ = DragTarget::MaskBrushing;
			ApplyMaskBrushAt(worldPt);
			MarkDirty();
			return true;
		}
		if (passiveTool_ == PassiveTool::ShapeDraw)
		{
			dragTarget_ = DragTarget::DrawingShape;
			hasLiveShape_ = true;
			liveShape_ = {};
			liveShape_.kind = activeShapeKind_;
			liveShape_.strokeColor = ContrastInkColor();
			liveShape_.strokeWidth = 2.6f;
			liveShape_.fillColor = WbColor::Transparent();
			liveShapeBounds_ = { worldPt.x, worldPt.y, 0.0f, 0.0f };
			MarkDirty();
			return true;
		}
		if (passiveTool_ == PassiveTool::Select || passiveTool_ == PassiveTool::Lasso || interaction_.HasSelection())
		{
			WbPointerInput pi;
			pi.screenPos = screenPt;
			pi.timeSec = timeSec;
			pi.mods = { shift, ctrl, alt };
			pi.primaryButton = !rightButton;
			pi.middleButton = middleButton;
			const WbInteractionEvent ev = interaction_.OnPointerDown(store_, pi);
			if (ev.kind == WbInteractionEventKind::RequestInlineEdit)
			{
				StartInlineEdit(ev.objectId, ev.mindMapNodeId);
				return true;
			}
			if (passiveTool_ != PassiveTool::None || ev.handled || interaction_.DragMode() != WbDragMode::None)
			{
				dragTarget_ = DragTarget::Interaction;
				MarkDirty();
				return true;
			}
		}

		return false;
	}

	bool NativeSurface::OnPointerMove(POINT client, bool shift, bool ctrl, bool alt, double timeSec)
	{
		if (dragTarget_ == DragTarget::None) return false;
		const WbVec2 screenPt{ static_cast<float>(client.x), static_cast<float>(client.y) };
		const WbVec2 deltaScreen = screenPt - dragLastScreen_;
		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(screenPt);
		const WbVec2 deltaWorld = worldPt - interaction_.Viewport().ScreenToWorld(dragLastScreen_);
		dragLastScreen_ = screenPt;

		switch (dragTarget_)
		{
		case DragTarget::TimerHudDrag: timerHudPos_ += deltaScreen; break;
		case DragTarget::RollCallHudDrag: rollCallHudPos_ += deltaScreen; break;
		case DragTarget::DiceHudDrag: diceHudPos_ += deltaScreen; break;
		case DragTarget::MiniBoardDrag:
			if (auto* mb = miniBoards_.FindBoard(activeMiniBoardId_)) mb->MoveBy(deltaScreen);
			break;
		case DragTarget::MiniBoardResize:
			if (auto* mb = miniBoards_.FindBoard(activeMiniBoardId_))
				mb->ResizeTo(mb->rect.width + deltaScreen.x, mb->rect.height + deltaScreen.y);
			break;
		case DragTarget::MiniBoardDraw:
			if (auto* mb = miniBoards_.FindBoard(activeMiniBoardId_))
			{
				const WbRect cr = mb->CanvasRect(kMiniBoardTitleH);
				auto& strokes = mb->CurrentPage().strokes;
				if (!strokes.empty())
				{
					strokes.back().points.push_back({ screenPt.x - cr.Left(), screenPt.y - cr.Top(), 1.0f, static_cast<float>(timeSec) });
				}
			}
			break;
		case DragTarget::CurtainEdge:
		{
			const float w = (std::max)(static_cast<float>(client_.cx), 1.0f);
			const float h = (std::max)(static_cast<float>(client_.cy), 1.0f);
			float norm = 0.0f;
			if (activeCurtainEdge_ == WbCurtainEdge::Top) norm = deltaScreen.y / h;
			else if (activeCurtainEdge_ == WbCurtainEdge::Bottom) norm = -deltaScreen.y / h;
			else if (activeCurtainEdge_ == WbCurtainEdge::Left) norm = deltaScreen.x / w;
			else if (activeCurtainEdge_ == WbCurtainEdge::Right) norm = -deltaScreen.x / w;
			curtain_.DragEdgeByNormalized(activeCurtainEdge_, norm);
			break;
		}
		case DragTarget::SpotlightMove: spotlight_.MoveTo(spotlight_.center + deltaScreen); break;
		case DragTarget::SpotlightResize: spotlight_.ApplyDrag(activeSpotlightHit_, deltaScreen); break;
		case DragTarget::MagnifierMove: magnifier_.MoveBy(deltaScreen); break;
		case DragTarget::RulerMove: ruler_.MoveBy(deltaWorld); break;
		case DragTarget::SetSquareMove: setSquare_.MoveBy(deltaWorld); break;
		case DragTarget::ProtractorMove: protractor_.MoveBy(deltaWorld); break;
		case DragTarget::ProtractorRayA: protractor_.SetRayAToWorldPoint(worldPt); break;
		case DragTarget::ProtractorRayB: protractor_.SetRayBToWorldPoint(worldPt); break;
		case DragTarget::CompassPivot: compass_.MoveBy(deltaWorld); break;
		case DragTarget::CompassStylus: compass_.SetStylusFromPoint(worldPt); break;
		case DragTarget::SmartStroke:
		{
			const WbVec2 snapped = SnapPointToActiveStraightedge(worldPt);
			liveStroke_.points.push_back({ snapped.x, snapped.y, 1.0f, static_cast<float>(timeSec) });
			break;
		}
		case DragTarget::DrawingShape:
			liveShapeBounds_ = { dragStartWorld_.x, dragStartWorld_.y,
				worldPt.x - dragStartWorld_.x, worldPt.y - dragStartWorld_.y };
			break;
		case DragTarget::DrawingMaskRect:
			liveMaskRect_ = WbRect::FromLTRB(dragStartWorld_.x, dragStartWorld_.y, worldPt.x, worldPt.y);
			break;
		case DragTarget::MaskBrushing:
			ApplyMaskBrushAt(worldPt);
			break;
		case DragTarget::Interaction:
		{
			WbPointerInput pi;
			pi.screenPos = screenPt;
			pi.timeSec = timeSec;
			pi.mods = { shift, ctrl, alt };
			interaction_.OnPointerMove(store_, pi);
			if (inlineEditHwnd_) RepositionInlineEdit();
			break;
		}
		case DragTarget::None:
		default:
			break;
		}
		MarkDirty();
		return true;
	}

	bool NativeSurface::OnPointerUp(POINT client, bool shift, bool ctrl, bool alt, double timeSec)
	{
		if (dragTarget_ == DragTarget::None) return false;
		const WbVec2 screenPt{ static_cast<float>(client.x), static_cast<float>(client.y) };

		switch (dragTarget_)
		{
		case DragTarget::SmartStroke:
		{
			if (!liveStroke_.points.empty())
			{
				bool converted = false;
				if (liveStroke_.points.size() >= 4)
				{
					const WbRecognizedShape rec = RecognizeSmartStroke(liveStroke_);
					if (rec.kind != WbRecognizedShapeKind::None)
					{
						WbObject sh;
						sh.kind = WbObjectKind::Shape;
						sh.name = "Smart Shape";
						sh.shape = rec.suggestedShape;
						sh.localBounds = (rec.kind == WbRecognizedShapeKind::Line || rec.kind == WbRecognizedShapeKind::Arrow)
							? WbRect{ rec.startPoint.x, rec.startPoint.y, rec.endPoint.x - rec.startPoint.x, rec.endPoint.y - rec.startPoint.y }
							: rec.localBounds;
						store_.AddObject(std::move(sh), true);
						converted = true;
						ShowToast("\u5df2\u89c4\u6574\u4e3a\u6807\u51c6\u56fe\u5f62", 1.2);
					}
				}
				if (!converted)
				{
					float minX = liveStroke_.points[0].x, maxX = minX;
					float minY = liveStroke_.points[0].y, maxY = minY;
					for (const auto& p : liveStroke_.points)
					{
						minX = (std::min)(minX, p.x); maxX = (std::max)(maxX, p.x);
						minY = (std::min)(minY, p.y); maxY = (std::max)(maxY, p.y);
					}
					const float pad = liveStroke_.baseWidth * 0.5f;
					WbObject obj;
					obj.kind = WbObjectKind::StrokeGroup;
					obj.localBounds = { minX - pad, minY - pad, (maxX - minX) + pad * 2.0f, (maxY - minY) + pad * 2.0f };
					obj.strokes.push_back(std::move(liveStroke_));
					store_.AddObject(std::move(obj), true);
				}
				liveStroke_ = {};
			}
			break;
		}
		case DragTarget::DrawingShape:
			if (hasLiveShape_)
			{
				const bool isLine = liveShape_.kind == WbShapeKind::Line ||
					liveShape_.kind == WbShapeKind::DashedLine ||
					liveShape_.kind == WbShapeKind::Arrow ||
					liveShape_.kind == WbShapeKind::DoubleArrow;
				if (std::hypot(liveShapeBounds_.width, liveShapeBounds_.height) >= 8.0f)
				{
					WbObject obj;
					obj.kind = WbObjectKind::Shape;
					obj.shape = liveShape_;
					obj.localBounds = isLine ? liveShapeBounds_ : liveShapeBounds_.Normalized();
					const WbId nid = store_.AddObject(std::move(obj), true);
					interaction_.SelectSingle(nid, &store_);
				}
				hasLiveShape_ = false;
			}
			break;
		case DragTarget::DrawingMaskRect:
			if (hasLiveMaskRect_ && liveMaskRect_.width >= 16.0f && liveMaskRect_.height >= 16.0f)
			{
				WbObject m;
				m.kind = WbObjectKind::Mask;
				m.name = "Scratch Mask";
				m.localBounds = liveMaskRect_.Normalized();
				WbScratchMask::InitMask(m.mask, m.localBounds, 64, 36,
					WbColor::FromRgbHex(0x464D4D), "\u522e\u5f00\u67e5\u770b");
				store_.AddObject(std::move(m), true);
			}
			hasLiveMaskRect_ = false;
			break;
		case DragTarget::MaskBrushing:
			if (maskTransactionOpen_)
			{
				store_.CommitTransaction();
				maskTransactionOpen_ = false;
			}
			break;
		case DragTarget::Interaction:
		{
			WbPointerInput pi;
			pi.screenPos = screenPt;
			pi.timeSec = timeSec;
			pi.mods = { shift, ctrl, alt };
			interaction_.OnPointerUp(store_, pi);
			break;
		}
		default:
			break;
		}
		dragTarget_ = DragTarget::None;
		MarkDirty();
		return true;
	}

	bool NativeSurface::OnWheel(POINT client, int wheelDelta)
	{
		const WbVec2 pt{ static_cast<float>(client.x), static_cast<float>(client.y) };
		const float steps = static_cast<float>(wheelDelta) / static_cast<float>(WHEEL_DELTA);
		const WbUi3Palette pal = ResolveUi3Palette(theme_);

		if (pageDrawerOpen_ && RectContains(ComputeDrawerRect(pal), pt))
		{
			const float maxScroll = (std::max)(0.0f, static_cast<float>(store_.PageCount()) * 98.0f * pal.scale - 300.0f * pal.scale);
			pageDrawerScrollY_ = std::clamp(pageDrawerScrollY_ - steps * 64.0f * pal.scale, 0.0f, maxScroll);
			MarkDirty();
			return true;
		}
		if (magnifier_.active && magnifier_.ContainsPoint(pt))
		{
			magnifier_.AdjustZoomByWheel(steps);
			MarkDirty();
			return true;
		}
		if (spotlight_.active && spotlight_.IsPointInsideAperture(pt))
		{
			spotlight_.SetDimOpacity(spotlight_.dimOpacity + steps * 0.05f);
			MarkDirty();
			return true;
		}
		const WbVec2 wp = interaction_.Viewport().ScreenToWorld(pt);
		if (ruler_.visible && ruler_.ContainsPoint(wp))
		{
			ruler_.RotateAroundCenter(steps * 0.0872665f);
			MarkDirty();
			return true;
		}
		if (setSquare_.visible && setSquare_.ContainsPoint(wp))
		{
			setSquare_.RotateAroundCenter(steps * 0.0872665f);
			MarkDirty();
			return true;
		}
		if (protractor_.visible && protractor_.ContainsPoint(wp))
		{
			protractor_.RotateBy(steps * 0.0872665f);
			MarkDirty();
			return true;
		}
		return false;
	}

	void NativeSurface::OnCancel()
	{
		if (dragTarget_ == DragTarget::Interaction) interaction_.CancelActiveGesture(store_);
		if (maskTransactionOpen_)
		{
			store_.CancelTransaction();
			maskTransactionOpen_ = false;
		}
		hasLiveShape_ = false;
		hasLiveMaskRect_ = false;
		liveStroke_ = {};
		dragTarget_ = DragTarget::None;
		MarkDirty();
	}

	bool NativeSurface::OnKeyDown(WPARAM vk, bool ctrl, bool shift, bool alt)
	{
		(void)alt;
		if (inlineEditHwnd_) return false;
		// Always allow Ctrl+V inside the native whiteboard even on a fresh blank page.
		if (ctrl && vk == 'V')
		{
			WbDecodedImage img;
			if (LoadImageFromClipboard(ownerHwnd_, img) && img.buffer.IsValid())
			{
				InsertDecodedImage(img, "Clipboard Image", false);
				ShowToast("\u5df2\u7c98\u8d34\u56fe\u7247", 1.2);
				return true;
			}
			if (interaction_.HasClipboard())
			{
				interaction_.PasteClipboard(store_);
				passiveTool_ = PassiveTool::Select;
				MarkDirty();
				return true;
			}
			return false;
		}
		if (!HasActiveOverlayOrTool()) return false;

		if (ctrl)
		{
			switch (vk)
			{
			case 'A':
				if (passiveTool_ == PassiveTool::Select || interaction_.HasSelection())
				{
					interaction_.SelectAll(store_);
					MarkDirty();
					return true;
				}
				return false;
			case 'C':
				if (interaction_.HasSelection())
				{
					interaction_.CopySelection(store_);
					ShowToast("\u5df2\u590d\u5236", 1.0);
					return true;
				}
				return false;
			case 'X':
				if (interaction_.HasSelection())
				{
					interaction_.CutSelection(store_);
					MarkDirty();
					return true;
				}
				return false;
			case 'V':
			{
				WbDecodedImage img;
				if (LoadImageFromClipboard(ownerHwnd_, img) && img.buffer.IsValid())
				{
					InsertDecodedImage(img, "Clipboard Image", false);
					ShowToast("\u5df2\u7c98\u8d34\u56fe\u7247", 1.2);
					return true;
				}
				if (interaction_.HasClipboard())
				{
					interaction_.PasteClipboard(store_);
					MarkDirty();
					return true;
				}
				return false;
			}
			case 'D':
				if (interaction_.HasSelection()) { interaction_.DuplicateSelection(store_); MarkDirty(); return true; }
				return false;
			case 'G':
				if (interaction_.HasSelection())
				{
					if (shift) interaction_.UngroupSelection(store_);
					else interaction_.GroupSelection(store_);
					MarkDirty();
					return true;
				}
				return false;
			case 'Z':
				if (store_.CanUndo() || store_.CanRedo())
				{
					if (shift) store_.Redo();
					else store_.Undo();
					interaction_.PruneMissingSelection(store_);
					MarkDirty();
					return true;
				}
				return false;
			case 'Y':
				if (store_.CanRedo()) { store_.Redo(); interaction_.PruneMissingSelection(store_); MarkDirty(); return true; }
				return false;
			case 'S':
				if (const auto* pg = store_.ActivePage(); pg && (!pg->objects.empty() || pg->bgImageAssetId != kWbInvalidId))
				{
					SaveProjectWithDialog(shift);
					return true;
				}
				return false;
			default:
				return false;
			}
		}

		if ((vk == VK_DELETE || vk == VK_BACK) && interaction_.HasSelection())
		{
			interaction_.DeleteSelection(store_);
			MarkDirty();
			return true;
		}
		if (interaction_.HasSelection())
		{
			if (vk == VK_LEFT) { interaction_.NudgeByArrowKey(store_, -1, 0, shift); MarkDirty(); return true; }
			if (vk == VK_RIGHT) { interaction_.NudgeByArrowKey(store_, 1, 0, shift); MarkDirty(); return true; }
			if (vk == VK_UP) { interaction_.NudgeByArrowKey(store_, 0, -1, shift); MarkDirty(); return true; }
			if (vk == VK_DOWN) { interaction_.NudgeByArrowKey(store_, 0, 1, shift); MarkDirty(); return true; }
		}
		if (vk == VK_ESCAPE)
		{
			if (dragTarget_ != DragTarget::None) { OnCancel(); return true; }
			if (subStrip_ != SubStripKind::None) { subStrip_ = SubStripKind::None; MarkDirty(); return true; }
			if (interaction_.HasSelection()) { interaction_.ClearSelection(); MarkDirty(); return true; }
			if (passiveTool_ != PassiveTool::None) { passiveTool_ = PassiveTool::None; MarkDirty(); return true; }
			if (curtain_.active || spotlight_.active || magnifier_.active)
			{
				curtain_.active = false;
				spotlight_.active = false;
				magnifier_.active = false;
				MarkDirty();
				return true;
			}
		}
		return false;
	}

	bool NativeSurface::OnDropFilePaths(POINT client, const std::vector<std::wstring>& paths)
	{
		bool handled = false;
		for (std::size_t i = 0; i < paths.size(); ++i)
		{
			const std::filesystem::path p(paths[i]);
			const std::wstring ext = ToLowerExt(p);
			if (ext == L".inkb")
			{
				WbDocument doc;
				if (LoadFromFile(p, doc))
				{
					store_.ReplaceDocument(std::move(doc), true);
					currentFilePath_ = p;
					interaction_.ClearSelection();
					ShowToast("\u5df2\u6253\u5f00\u5de5\u7a0b", 1.5);
					handled = true;
				}
			}
			else if (IsSupportedImageExt(p))
			{
				const float off = static_cast<float>(i) * 24.0f;
				handled |= InsertImageFromFile(p, false, { static_cast<float>(client.x) + off, static_cast<float>(client.y) + off });
			}
		}
		if (handled) MarkDirty();
		return handled;
	}

	bool NativeSurface::OnDropFiles(HDROP hDrop)
	{
		if (!hDrop) return false;
		POINT pt{};
		DragQueryPoint(hDrop, &pt);
		const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
		std::vector<std::wstring> paths;
		paths.reserve(count);
		for (UINT i = 0; i < count; ++i)
		{
			const UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
			std::wstring pathBuf(static_cast<std::size_t>(len), L'\0');
			if (DragQueryFileW(hDrop, i, pathBuf.data(), len + 1) > 0)
				paths.push_back(std::move(pathBuf));
		}
		DragFinish(hDrop);
		return OnDropFilePaths(pt, paths);
	}

	void NativeSurface::ExecuteSubStripCommand(int cmd)
	{
		if (cmd == 1999)
		{
			subStrip_ = SubStripKind::None;
			if (passiveTool_ == PassiveTool::ShapeDraw || passiveTool_ == PassiveTool::MaskRect || passiveTool_ == PassiveTool::MaskBrush)
			{
				passiveTool_ = PassiveTool::None;
			}
		}
		else if (cmd >= 1000 && cmd < 1099)
		{
			const auto sk = static_cast<WbShapeKind>(cmd - 1000);
			if (IsSolidShape(sk)) PlaceSolid3DObject(sk);
			else { activeShapeKind_ = sk; passiveTool_ = PassiveTool::ShapeDraw; }
		}
		else if (cmd >= 1100 && cmd < 1120)
		{
			PlaceFunctionPlotObject(static_cast<WbFunctionKind>(cmd - 1100));
		}
		else if (cmd == 1200) { passiveTool_ = PassiveTool::MaskRect; }
		else if (cmd == 1201) { passiveTool_ = PassiveTool::MaskBrush; }
		else if (cmd == 1202)
		{
			if (auto* pg = store_.ActivePage())
			{
				store_.BeginTransaction("Reveal Masks");
				for (const auto& obj : pg->objects)
				{
					if (obj.kind == WbObjectKind::Mask)
					{
						WbObject copy = obj;
						WbScratchMask::RevealAll(copy.mask);
						store_.ReplaceObject(copy, false);
					}
				}
				store_.CommitTransaction();
			}
		}
		else if (cmd == 1300) { passiveTool_ = PassiveTool::None; }
		else if (cmd == 1301) { setSquare_.ToggleKind(); }
		else if (cmd == 1302)
		{
			WbObject obj;
			obj.kind = WbObjectKind::StrokeGroup;
			obj.name = "Compass Circle";
			WbStrokeData st;
			st.style = WbPenStyle::Ballpoint;
			st.color = ContrastInkColor();
			st.baseWidth = 2.6f;
			for (const auto& p : compass_.GenerateFullCircle(96)) st.points.push_back({ p.x, p.y, 1.0f, 0.0f });
			obj.localBounds = { compass_.pivot.x - compass_.radiusPx, compass_.pivot.y - compass_.radiusPx,
				compass_.radiusPx * 2.0f, compass_.radiusPx * 2.0f };
			obj.strokes.push_back(std::move(st));
			store_.AddObject(std::move(obj), true);
		}
		else if (cmd == 1303) { curtain_.TogglePeek(); }
		else if (cmd == 1304) { curtain_.Reset(); }
		else if (cmd == 1305) { spotlight_.ToggleShape(); }
		else if (cmd == 1306) { magnifier_.ToggleShape(); }
		MarkDirty();
	}

	void NativeSurface::ExecuteContextAction(ContextAction action)
	{
		switch (action)
		{
		case ContextAction::Clone: interaction_.DuplicateSelection(store_); break;
		case ContextAction::ToggleInfiniteClone: interaction_.ToggleSelectionInfiniteClone(store_); break;
		case ContextAction::GroupToggle:
			if (interaction_.SelectionIsGrouped(store_)) interaction_.UngroupSelection(store_);
			else interaction_.GroupSelection(store_);
			break;
		case ContextAction::LockToggle:
			interaction_.SetSelectionLocked(store_, !interaction_.SelectionContainsLocked(store_));
			break;
		case ContextAction::BringFront: interaction_.SetSelectionZOrder(store_, WbZOrderOp::BringToFront); break;
		case ContextAction::SendBack: interaction_.SetSelectionZOrder(store_, WbZOrderOp::SendToBack); break;
		case ContextAction::AlignLeft: interaction_.AlignSelection(store_, WbAlignOp::Left); break;
		case ContextAction::AlignCenterX: interaction_.AlignSelection(store_, WbAlignOp::CenterX); break;
		case ContextAction::AddMask:
		{
			const WbRect wb = interaction_.GetSelectionWorldBounds(store_);
			if (!wb.Empty())
			{
				WbObject m;
				m.kind = WbObjectKind::Mask;
				m.name = "Scratch Mask";
				m.localBounds = wb.Expand(8.0f);
				WbScratchMask::InitMask(m.mask, m.localBounds, 64, 36,
					WbColor::FromRgbHex(0x464D4D), "\u522e\u5f00\u67e5\u770b");
				const WbId mid = store_.AddObject(std::move(m), true);
				interaction_.SelectSingle(mid, &store_);
			}
			break;
		}
		case ContextAction::Delete: interaction_.DeleteSelection(store_); break;
		case ContextAction::None:
		default:
			break;
		}
		MarkDirty();
	}

	void NativeSurface::ExecuteDrawerAction(DrawerAction action, std::size_t pageIdx)
	{
		switch (action)
		{
		case DrawerAction::Close: pageDrawerOpen_ = false; break;
		case DrawerAction::SelectPage:
			CloseInlineEditor(false);
			store_.SetActivePageIndex(pageIdx);
			interaction_.ClearSelection();
			break;
		case DrawerAction::AddPage:
			store_.AddPage({}, WbColor::FromRgbHex(currentBgRgb_), static_cast<WbExtendedPattern>(currentPattern_), true);
			interaction_.ClearSelection();
			break;
		case DrawerAction::DuplicatePage:
			store_.DuplicatePage(store_.ActivePageIndex(), true);
			interaction_.ClearSelection();
			break;
		case DrawerAction::MoveUp:
			if (store_.ActivePageIndex() > 0) store_.MovePage(store_.ActivePageIndex(), store_.ActivePageIndex() - 1);
			break;
		case DrawerAction::MoveDown:
			if (store_.ActivePageIndex() + 1 < store_.PageCount()) store_.MovePage(store_.ActivePageIndex(), store_.ActivePageIndex() + 1);
			break;
		case DrawerAction::DeletePage:
			if (store_.PageCount() > 1) { store_.DeletePage(store_.ActivePageIndex()); interaction_.ClearSelection(); }
			break;
		case DrawerAction::None:
		default:
			break;
		}
		MarkDirty();
	}

	void NativeSurface::PlaceTextObject(bool isSticky)
	{
		const WbVec2 c = CanvasCenterWorld();
		WbObject obj;
		obj.kind = isSticky ? WbObjectKind::StickyNote : WbObjectKind::Text;
		obj.localBounds = isSticky ? WbRect{ 0, 0, 220, 170 } : WbRect{ 0, 0, 260, 56 };
		obj.transform.tx = c.x - obj.localBounds.width * 0.5f;
		obj.transform.ty = c.y - obj.localBounds.height * 0.5f;
		obj.text.style.fontSize = 22.0f;
		obj.text.style.textColor = isSticky ? WbColor::FromRgbHex(0x1A1A1A) : ContrastInkColor();
		if (isSticky) obj.text.style.bgColor = WbColor::StickyYellow();
		obj.text.text = isSticky ? "\u4fbf\u7b7e\u5185\u5bb9" : "";
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		passiveTool_ = PassiveTool::Select;
		StartInlineEdit(nid);
	}

	void NativeSurface::PlaceMindMapObject()
	{
		const WbVec2 c = CanvasCenterWorld();
		WbObject obj;
		obj.kind = WbObjectKind::MindMap;
		obj.transform.tx = c.x;
		obj.transform.ty = c.y;
		WbMindMapEngine::InitDefaultMap(obj.mindMap, "\u4e2d\u5fc3\u4e3b\u9898", 1);
		WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 1");
		WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 2");
		WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 3");
		const auto res = WbMindMapEngine::ComputeLayout(obj.mindMap, { 0.0f, 0.0f });
		obj.localBounds = res.boundingBox;
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		passiveTool_ = PassiveTool::Select;
		MarkDirty();
	}

	void NativeSurface::PlaceFunctionPlotObject(WbFunctionKind fnKind)
	{
		const WbVec2 c = CanvasCenterWorld();
		WbObject obj;
		obj.kind = WbObjectKind::Shape;
		obj.name = "Function Plot";
		obj.shape.kind = WbShapeKind::FunctionPlot;
		obj.shape.functionKind = fnKind;
		obj.shape.fnA = (fnKind == WbFunctionKind::Sine || fnKind == WbFunctionKind::Cosine) ? 2.0f : 1.0f;
		obj.shape.fnB = (fnKind == WbFunctionKind::Sine || fnKind == WbFunctionKind::Cosine) ? 1.0f : 0.0f;
		obj.shape.strokeColor = theme_.lightWeight >= 0.5f ? WbColor::FromRgbHex(0x006A63) : WbColor::FromRgbHex(0x58FFEC);
		obj.shape.fillColor = theme_.lightWeight >= 0.5f
			? WbColor::FromRgba(251, 251, 251, 232)
			: WbColor::FromRgba(25, 28, 28, 210);
		obj.shape.strokeWidth = 2.4f;
		obj.shape.auxiliaryFlags =
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowAxes) |
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowGrid) |
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowLabels);
		obj.localBounds = { 0, 0, 360, 260 };
		obj.transform.tx = c.x - 180.0f;
		obj.transform.ty = c.y - 130.0f;
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		passiveTool_ = PassiveTool::Select;
		MarkDirty();
	}

	void NativeSurface::PlaceSolid3DObject(WbShapeKind solidKind)
	{
		const WbVec2 c = CanvasCenterWorld();
		WbObject obj;
		obj.kind = WbObjectKind::Shape;
		obj.name = "3D Solid";
		obj.shape.kind = solidKind;
		obj.shape.strokeColor = ContrastInkColor();
		obj.shape.strokeWidth = 2.2f;
		obj.shape.auxiliaryFlags =
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowHiddenEdges) |
			static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::Perspective3D);
		obj.localBounds = { 0, 0, 220, 220 };
		obj.transform.tx = c.x - 110.0f;
		obj.transform.ty = c.y - 110.0f;
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		passiveTool_ = PassiveTool::Select;
		MarkDirty();
	}

	void NativeSurface::ApplyMaskBrushAt(WbVec2 worldPt)
	{
		auto* pg = store_.ActivePage();
		if (!pg) return;
		if (!maskTransactionOpen_)
		{
			store_.BeginTransaction("Scratch Mask");
			maskTransactionOpen_ = true;
		}
		const float rWorld = 28.0f / (std::max)(interaction_.Viewport().zoom, 0.2f);
		for (std::size_t i = pg->objects.size(); i-- > 0;)
		{
			const auto& obj = pg->objects[i];
			if (obj.kind != WbObjectKind::Mask || obj.hidden || obj.locked) continue;
			const WbVec2 local = obj.transform.InverseTransformPoint(worldPt);
			WbObject copy = obj;
			if (WbScratchMask::EraseCircle(copy.mask, local, rWorld, true))
			{
				store_.ReplaceObject(copy, false);
				break;
			}
		}
	}

	bool NativeSurface::InsertDecodedImage(
		const WbDecodedImage& img, const std::string& name, bool asBackground, WbVec2 screenPos)
	{
		if (!img.buffer.IsValid()) return false;
		std::vector<std::uint8_t> embed = img.pngBytes;
		std::string mime = "image/png";
		if (embed.empty()) { embed = EncodeBmpBytes(img.buffer); mime = "image/bmp"; }
		if (embed.empty()) return false;

		const WbId aid = store_.AddAsset(mime, std::move(embed), name);
		if (asBackground)
		{
			store_.SetPageBackgroundImage(store_.ActivePageIndex(), aid, 1.0f);
			ShowToast("\u5df2\u8bbe\u7f6e\u80cc\u666f\u56fe\u7247", 1.4);
			MarkDirty();
			return true;
		}

		const float w = static_cast<float>(img.buffer.width);
		const float h = static_cast<float>(img.buffer.height);
		const float maxDim = 540.0f;
		const float sc = (w > maxDim || h > maxDim) ? (maxDim / (std::max)(w, h)) : 1.0f;
		const float dw = (std::max)(w * sc, 24.0f);
		const float dh = (std::max)(h * sc, 24.0f);
		const WbVec2 wp = (screenPos.x >= 0.0f && screenPos.y >= 0.0f)
			? interaction_.Viewport().ScreenToWorld(screenPos)
			: CanvasCenterWorld();

		WbObject obj;
		obj.kind = WbObjectKind::Image;
		obj.name = name;
		obj.transform.tx = wp.x - dw * 0.5f;
		obj.transform.ty = wp.y - dh * 0.5f;
		obj.localBounds = { 0, 0, dw, dh };
		obj.image.assetId = aid;
		obj.image.pixelWidth = img.buffer.width;
		obj.image.pixelHeight = img.buffer.height;
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		passiveTool_ = PassiveTool::Select;
		MarkDirty();
		return true;
	}

	bool NativeSurface::InsertImageFromFile(
		const std::filesystem::path& path, bool asBackground, WbVec2 screenPos)
	{
		WbDecodedImage img;
		if (!DecodeImageWicFromFile(path, img))
		{
			ShowToast("\u56fe\u7247\u89e3\u7801\u5931\u8d25", 2.0);
			return false;
		}
		return InsertDecodedImage(img, WbWideToUtf8(path.filename().wstring()), asBackground, screenPos);
	}

	bool NativeSurface::PickImageWithDialog(bool asBackground)
	{
		wchar_t fileBuf[MAX_PATH * 2]{};
		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = ownerHwnd_;
		ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0All Files (*.*)\0*.*\0";
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
		if (!GetOpenFileNameW(&ofn)) return false;
		return InsertImageFromFile(fileBuf, asBackground);
	}

	bool NativeSurface::SaveProjectWithDialog(bool saveAs)
	{
		std::filesystem::path target = currentFilePath_;
		if (saveAs || target.empty())
		{
			wchar_t fileBuf[MAX_PATH * 2] = L"whiteboard.inkb";
			OPENFILENAMEW ofn{};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = ownerHwnd_;
			ofn.lpstrFilter = L"Inkeys Whiteboard (*.inkb)\0*.inkb\0";
			ofn.lpstrDefExt = L"inkb";
			ofn.lpstrFile = fileBuf;
			ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
			ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
			if (!GetSaveFileNameW(&ofn)) return false;
			target = fileBuf;
		}
		const auto res = SaveToFile(store_.Document(), target, false);
		if (!res) { ShowToast("\u4fdd\u5b58\u5931\u8d25: " + res.error, 2.5); return false; }
		currentFilePath_ = target;
		store_.ClearDirty();
		ShowToast("\u5df2\u4fdd\u5b58 .inkb", 1.5);
		return true;
	}

	bool NativeSurface::OpenProjectWithDialog()
	{
		wchar_t fileBuf[MAX_PATH * 2]{};
		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = ownerHwnd_;
		ofn.lpstrFilter = L"Inkeys Whiteboard (*.inkb)\0*.inkb\0All Files (*.*)\0*.*\0";
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
		if (!GetOpenFileNameW(&ofn)) return false;
		WbDocument doc;
		const auto res = LoadFromFile(fileBuf, doc);
		if (!res) { ShowToast("\u6253\u5f00\u5931\u8d25: " + res.error, 2.5); return false; }
		store_.ReplaceDocument(std::move(doc), true);
		currentFilePath_ = fileBuf;
		interaction_.ClearSelection();
		ShowToast("\u5df2\u6253\u5f00\u5de5\u7a0b", 1.5);
		MarkDirty();
		return true;
	}

	bool NativeSurface::ExportWithDialog(WbExportFormat fmt)
	{
		wchar_t fileBuf[MAX_PATH * 2]{};
		const wchar_t* defExt = L"pdf";
		const wchar_t* filter = L"PDF Document (*.pdf)\0*.pdf\0";
		std::wstring defaultName = L"whiteboard.pdf";
		if (fmt == WbExportFormat::Png)
		{
			defaultName = L"whiteboard.png";
			defExt = L"png";
			filter = L"PNG Image (*.png)\0*.png\0";
		}
		else if (fmt == WbExportFormat::Jpg)
		{
			defaultName = L"whiteboard.jpg";
			defExt = L"jpg";
			filter = L"JPEG Image (*.jpg)\0*.jpg\0";
		}
		else if (fmt == WbExportFormat::Bmp)
		{
			defaultName = L"whiteboard.bmp";
			defExt = L"bmp";
			filter = L"BMP Image (*.bmp)\0*.bmp\0";
		}
		std::copy_n(defaultName.c_str(), defaultName.size() + 1, fileBuf);

		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = ownerHwnd_;
		ofn.lpstrFilter = filter;
		ofn.lpstrDefExt = defExt;
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
		if (!GetSaveFileNameW(&ofn)) return false;

		WbExportOptions opts;
		opts.scale = std::clamp(cfg_.defaultExportScale, 1, 3);
		opts.baseWidth = (std::max)(static_cast<int>(client_.cx), 1280);
		opts.baseHeight = (std::max)(static_cast<int>(client_.cy), 720);
		opts.includeBackground = true;
		opts.includePattern = true;
		opts.exportFormat = fmt;
		opts.pdfTitle = store_.Title();
		opts.pdfAuthor = "Inkeys Whiteboard";
		if (fmt != WbExportFormat::Pdf) opts.pageIndices = { store_.ActivePageIndex() };

		auto cb = [this](const WbDocument& doc, std::size_t pageIdx, const WbExportOptions& eo) {
			return RenderPageToPixelBuffer(doc, pageIdx, eo);
		};
		std::vector<std::filesystem::path> written;
		const bool ok = ExportDocumentToFiles(store_.Document(), fileBuf, opts, cb, &written);
		ShowToast(ok ? "\u5bfc\u51fa\u6210\u529f" : "\u5bfc\u51fa\u5931\u8d25", 2.0);
		return ok;
	}

	LRESULT CALLBACK NativeSurface::InlineEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		auto* self = reinterpret_cast<NativeSurface*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if (!self || !self->origEditProc_) return DefWindowProcW(hwnd, msg, wParam, lParam);
		if (msg == WM_KEYDOWN)
		{
			if (wParam == VK_ESCAPE) { self->CloseInlineEditor(true); return 0; }
			const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			if (wParam == VK_RETURN && (ctrl || self->inlineEditMindMapNodeId_ != kWbInvalidId))
			{
				self->CloseInlineEditor(false);
				return 0;
			}
		}
		else if (msg == WM_KILLFOCUS)
		{
			const WNDPROC orig = self->origEditProc_;
			const LRESULT res = CallWindowProcW(orig, hwnd, msg, wParam, lParam);
			self->CloseInlineEditor(false);
			return res;
		}
		return CallWindowProcW(self->origEditProc_, hwnd, msg, wParam, lParam);
	}

	void NativeSurface::StartInlineEdit(WbId objectId, WbId mindMapNodeId)
	{
		CloseInlineEditor(false);
		if (!ownerHwnd_ || !IsWindow(ownerHwnd_)) return;
		const WbObject* obj = store_.GetObjectOnActivePage(objectId);
		if (!obj || obj->locked) return;

		std::wstring initialText;
		WbRect target;
		float fontSize = 20.0f;
		if (obj->kind == WbObjectKind::Text || obj->kind == WbObjectKind::StickyNote)
		{
			initialText = WbUtf8ToWide(obj->text.text);
			target = obj->WorldBounds();
			fontSize = obj->text.style.fontSize;
		}
		else if (obj->kind == WbObjectKind::MindMap && mindMapNodeId != kWbInvalidId)
		{
			const WbMindMapNode* mn = WbMindMapEngine::FindNode(const_cast<WbMindMapData&>(obj->mindMap), mindMapNodeId);
			if (!mn) return;
			initialText = WbUtf8ToWide(mn->text);
			const WbVec2 tl = obj->transform.TransformPoint({ mn->rect.Left(), mn->rect.Top() });
			const WbVec2 br = obj->transform.TransformPoint({ mn->rect.Right(), mn->rect.Bottom() });
			target = WbRect::FromLTRB(tl.x, tl.y, br.x, br.y);
			fontSize = 15.0f;
		}
		else return;

		inlineEditObjectId_ = objectId;
		inlineEditMindMapNodeId_ = mindMapNodeId;
		const WbRect sr = interaction_.Viewport().WorldRectToScreen(target);
		const DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL |
			(mindMapNodeId != kWbInvalidId ? ES_CENTER : ES_LEFT);
		inlineEditHwnd_ = CreateWindowExW(
			0, L"EDIT", initialText.c_str(), style,
			static_cast<int>(std::lround(sr.Left())),
			static_cast<int>(std::lround(sr.Top())),
			(std::max)(static_cast<int>(std::lround(sr.width)), 120),
			(std::max)(static_cast<int>(std::lround(sr.height)), 38),
			ownerHwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (!inlineEditHwnd_)
		{
			inlineEditObjectId_ = kWbInvalidId;
			inlineEditMindMapNodeId_ = kWbInvalidId;
			return;
		}
		SetWindowLongPtrW(inlineEditHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
		origEditProc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
			inlineEditHwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&NativeSurface::InlineEditSubclassProc)));
		if (inlineEditFont_) DeleteObject(inlineEditFont_);
		const int pxH = -std::clamp(static_cast<int>(std::lround(fontSize * interaction_.Viewport().zoom)), 12, 96);
		inlineEditFont_ = CreateFontW(pxH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, WbUi3FontFamily());
		if (inlineEditFont_) SendMessageW(inlineEditHwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(inlineEditFont_), TRUE);
		SendMessageW(inlineEditHwnd_, EM_SETSEL, 0, -1);
		SetFocus(inlineEditHwnd_);
		MarkDirty();
	}

	void NativeSurface::CloseInlineEditor(bool cancel)
	{
		if (committingEdit_ || !inlineEditHwnd_) return;
		committingEdit_ = true;

		HWND edit = inlineEditHwnd_;
		inlineEditHwnd_ = nullptr;
		const WbId objId = inlineEditObjectId_;
		const WbId nodeId = inlineEditMindMapNodeId_;
		inlineEditObjectId_ = kWbInvalidId;
		inlineEditMindMapNodeId_ = kWbInvalidId;

		if (!cancel && IsWindow(edit) && objId != kWbInvalidId)
		{
			const int len = GetWindowTextLengthW(edit);
			std::wstring wbuf(static_cast<std::size_t>((std::max)(len, 0)), L'\0');
			if (len > 0) GetWindowTextW(edit, wbuf.data(), len + 1);
			const std::string utf8 = WbWideToUtf8(wbuf);
			if (const WbObject* existing = store_.GetObjectOnActivePage(objId))
			{
				WbObject updated = *existing;
				if (updated.kind == WbObjectKind::Text || updated.kind == WbObjectKind::StickyNote)
				{
					updated.text.text = utf8;
					store_.ReplaceObject(updated, true);
				}
				else if (updated.kind == WbObjectKind::MindMap && nodeId != kWbInvalidId)
				{
					if (WbMindMapNode* mn = WbMindMapEngine::FindNode(updated.mindMap, nodeId))
					{
						mn->text = utf8.empty() ? "Node" : utf8;
						const auto res = WbMindMapEngine::ComputeLayout(updated.mindMap, { 0.0f, 0.0f });
						updated.localBounds = res.boundingBox;
						store_.ReplaceObject(updated, true);
					}
				}
			}
		}

		if (origEditProc_ && IsWindow(edit)) SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origEditProc_));
		origEditProc_ = nullptr;
		if (IsWindow(edit)) DestroyWindow(edit);
		if (ownerHwnd_ && IsWindow(ownerHwnd_)) SetFocus(ownerHwnd_);
		committingEdit_ = false;
		MarkDirty();
	}

	void NativeSurface::RepositionInlineEdit()
	{
		if (!inlineEditHwnd_ || inlineEditObjectId_ == kWbInvalidId) return;
		const WbObject* obj = store_.GetObjectOnActivePage(inlineEditObjectId_);
		if (!obj) return;
		WbRect target = obj->WorldBounds();
		if (obj->kind == WbObjectKind::MindMap && inlineEditMindMapNodeId_ != kWbInvalidId)
		{
			const WbMindMapNode* mn = WbMindMapEngine::FindNode(const_cast<WbMindMapData&>(obj->mindMap), inlineEditMindMapNodeId_);
			if (!mn) return;
			const WbVec2 tl = obj->transform.TransformPoint({ mn->rect.Left(), mn->rect.Top() });
			const WbVec2 br = obj->transform.TransformPoint({ mn->rect.Right(), mn->rect.Bottom() });
			target = WbRect::FromLTRB(tl.x, tl.y, br.x, br.y);
		}
		const WbRect sr = interaction_.Viewport().WorldRectToScreen(target);
		MoveWindow(inlineEditHwnd_,
			static_cast<int>(std::lround(sr.Left())),
			static_cast<int>(std::lround(sr.Top())),
			(std::max)(static_cast<int>(std::lround(sr.width)), 120),
			(std::max)(static_cast<int>(std::lround(sr.height)), 38),
			TRUE);
	}

	ComPtr<ID2D1StrokeStyle> NativeSurface::CreateStrokeStyle(
		ID2D1RenderTarget* rt, bool dashed, bool roundCaps, float dashLen, float gapLen) const
	{
		ComPtr<ID2D1Factory> factory;
		if (rt) rt->GetFactory(&factory);
		if (!factory) factory = d2dFactory_;
		if (!factory) return nullptr;
		const D2D1_CAP_STYLE cap = roundCaps ? D2D1_CAP_STYLE_ROUND : D2D1_CAP_STYLE_FLAT;
		const D2D1_LINE_JOIN join = roundCaps ? D2D1_LINE_JOIN_ROUND : D2D1_LINE_JOIN_MITER;
		ComPtr<ID2D1StrokeStyle> style;
		if (dashed)
		{
			const FLOAT dashes[2] = { dashLen, gapLen };
			const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
				cap, cap, cap, join, 10.0f, D2D1_DASH_STYLE_CUSTOM, 0.0f);
			factory->CreateStrokeStyle(&props, dashes, 2, &style);
		}
		else
		{
			const D2D1_STROKE_STYLE_PROPERTIES props = D2D1::StrokeStyleProperties(
				cap, cap, cap, join, 10.0f, D2D1_DASH_STYLE_SOLID, 0.0f);
			factory->CreateStrokeStyle(&props, nullptr, 0, &style);
		}
		return style;
	}

	ComPtr<IDWriteTextFormat> NativeSurface::CreateTextFormat(const WbTextStyle& style, float dpiScale) const
	{
		if (!dwriteFactory_) return nullptr;
		std::wstring fam = WbUtf8ToWide(style.fontFamily);
		if (fam.empty()) fam = WbUi3FontFamily();
		ComPtr<IDWriteTextFormat> fmt;
		if (FAILED(dwriteFactory_->CreateTextFormat(
			fam.c_str(), nullptr,
			style.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
			style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
			DWRITE_FONT_STRETCH_NORMAL,
			(std::max)(style.fontSize * dpiScale, 4.0f), L"zh-CN", &fmt)))
		{
			if (FAILED(dwriteFactory_->CreateTextFormat(
				WbUi3FontFamily(), nullptr,
				style.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
				style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL,
				DWRITE_FONT_STRETCH_NORMAL,
				(std::max)(style.fontSize * dpiScale, 4.0f), L"zh-CN", &fmt)))
			{
				return nullptr;
			}
		}
		if (style.align == WbTextAlign::Center) fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
		else if (style.align == WbTextAlign::Right) fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
		else fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
		fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
		fmt->SetWordWrapping(style.wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
		return fmt;
	}

	ComPtr<IDWriteTextFormat> NativeSurface::CreateUiFormat(
		float sizePx, bool bold, DWRITE_TEXT_ALIGNMENT align,
		DWRITE_PARAGRAPH_ALIGNMENT valign, const wchar_t* fontName) const
	{
		if (!dwriteFactory_) return nullptr;
		ComPtr<IDWriteTextFormat> fmt;
		if (FAILED(dwriteFactory_->CreateTextFormat(
			fontName, nullptr,
			bold ? DWRITE_FONT_WEIGHT_SEMI_BOLD : DWRITE_FONT_WEIGHT_NORMAL,
			DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
			(std::max)(sizePx, 7.0f), L"zh-CN", &fmt)))
		{
			return nullptr;
		}
		fmt->SetTextAlignment(align);
		fmt->SetParagraphAlignment(valign);
		return fmt;
	}

	ID2D1Bitmap* NativeSurface::GetOrCreateAssetBitmap(CacheContext& cache, const WbAsset& asset)
	{
		if (!cache.rt || !cache.imageCache || asset.bytes.empty()) return nullptr;
		const std::uint64_t hash = asset.contentHash != 0 ? asset.contentHash : HashBytesFnv1a(asset.bytes.data(), asset.bytes.size());
		auto it = cache.imageCache->find(asset.id);
		if (it != cache.imageCache->end() && it->second.contentHash == hash && it->second.bitmap) return it->second.bitmap.Get();
		if (!EnsureFactories()) return nullptr;

		ComPtr<ID2D1Bitmap> bmp;
		ComPtr<IWICStream> stream;
		if (SUCCEEDED(wicFactory_->CreateStream(&stream)) && stream &&
			SUCCEEDED(stream->InitializeFromMemory(const_cast<BYTE*>(asset.bytes.data()), static_cast<DWORD>(asset.bytes.size()))))
		{
			ComPtr<IWICBitmapDecoder> dec;
			if (SUCCEEDED(wicFactory_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &dec)) && dec)
			{
				ComPtr<IWICBitmapFrameDecode> frame;
				if (SUCCEEDED(dec->GetFrame(0, &frame)) && frame)
				{
					ComPtr<IWICFormatConverter> conv;
					if (SUCCEEDED(wicFactory_->CreateFormatConverter(&conv)) && conv &&
						SUCCEEDED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
					{
						cache.rt->CreateBitmapFromWicBitmap(conv.Get(), nullptr, &bmp);
					}
				}
			}
		}
		if (!bmp)
		{
			WbPixelBuffer decoded;
			if (DecodeBmpBytes(asset.bytes, decoded) && decoded.IsValid())
			{
				const auto bgra = decoded.ToPremultiplied().ToBgraBytes();
				const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				cache.rt->CreateBitmap(
					D2D1::SizeU(static_cast<UINT32>(decoded.width), static_cast<UINT32>(decoded.height)),
					bgra.data(), static_cast<UINT32>(decoded.width * 4), &props, &bmp);
			}
		}
		if (!bmp) return nullptr;
		(*cache.imageCache)[asset.id] = { hash, bmp };
		return bmp.Get();
	}

	ID2D1Bitmap* NativeSurface::GetOrCreateMaskBitmap(CacheContext& cache, WbId objId, const WbMaskData& mask)
	{
		if (!cache.rt || !cache.maskCache || mask.gridW <= 0 || mask.gridH <= 0) return nullptr;
		const std::size_t expected = static_cast<std::size_t>(mask.gridW) * static_cast<std::size_t>(mask.gridH);
		if (mask.alpha.size() < expected) return nullptr;
		const std::uint64_t alphaHash = HashBytesFnv1a(mask.alpha.data(), expected);
		auto it = cache.maskCache->find(objId);
		if (it != cache.maskCache->end() && it->second.gridW == mask.gridW && it->second.gridH == mask.gridH &&
			it->second.color == mask.color && it->second.alphaHash == alphaHash && it->second.bitmap)
		{
			return it->second.bitmap.Get();
		}

		std::vector<std::uint8_t> bgra(expected * 4u, 0);
		for (int y = 0; y < mask.gridH; ++y)
		{
			for (int x = 0; x < mask.gridW; ++x)
			{
				const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(mask.gridW) + static_cast<std::size_t>(x);
				const float a = (static_cast<float>(mask.alpha[idx]) / 255.0f) * (static_cast<float>(mask.color.a) / 255.0f);
				const int stripe = ((x + y) % 8 < 2) ? 8 : 0;
				const float r = std::clamp(static_cast<float>((std::min)(255, static_cast<int>(mask.color.r) + stripe)) / 255.0f, 0.0f, 1.0f);
				const float g = std::clamp(static_cast<float>((std::min)(255, static_cast<int>(mask.color.g) + stripe)) / 255.0f, 0.0f, 1.0f);
				const float b = std::clamp(static_cast<float>((std::min)(255, static_cast<int>(mask.color.b) + stripe)) / 255.0f, 0.0f, 1.0f);
				const std::size_t px = idx * 4u;
				bgra[px + 0] = static_cast<std::uint8_t>(std::lround(b * a * 255.0f));
				bgra[px + 1] = static_cast<std::uint8_t>(std::lround(g * a * 255.0f));
				bgra[px + 2] = static_cast<std::uint8_t>(std::lround(r * a * 255.0f));
				bgra[px + 3] = static_cast<std::uint8_t>(std::lround(a * 255.0f));
			}
		}

		ComPtr<ID2D1Bitmap> bmp;
		const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
		if (FAILED(cache.rt->CreateBitmap(
			D2D1::SizeU(static_cast<UINT32>(mask.gridW), static_cast<UINT32>(mask.gridH)),
			bgra.data(), static_cast<UINT32>(mask.gridW * 4), &props, &bmp)) || !bmp)
		{
			return nullptr;
		}
		(*cache.maskCache)[objId] = { mask.gridW, mask.gridH, mask.color, alphaHash, bmp };
		return bmp.Get();
	}

	void NativeSurface::DrawStroke(ID2D1RenderTarget* rt, const WbStrokeData& stroke, float opacityMul)
	{
		if (!rt || stroke.points.empty()) return;
		const bool isHighlighter = stroke.style == WbPenStyle::Highlighter;
		const bool isBrush = stroke.style == WbPenStyle::Brush;
		const bool isDashed = stroke.style == WbPenStyle::Dashed;
		const float effOpacity = std::clamp(stroke.opacity * opacityMul * (isHighlighter ? 0.36f : 1.0f), 0.0f, 1.0f);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(WbColorToD2D(stroke.color, effOpacity), &br)) || !br) return;
		const float baseW = (std::max)(stroke.baseWidth, 0.5f);
		if (stroke.points.size() == 1)
		{
			const float rad = baseW * 0.5f * std::clamp(stroke.points[0].pressure, 0.35f, 1.8f);
			rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(stroke.points[0].x, stroke.points[0].y), rad, rad), br.Get());
			return;
		}
		if (isBrush)
		{
			ComPtr<ID2D1StrokeStyle> roundStyle = CreateStrokeStyle(rt, false, true);
			const std::size_t n = stroke.points.size();
			for (std::size_t i = 1; i < n; ++i)
			{
				const auto& a = stroke.points[i - 1];
				const auto& b = stroke.points[i];
				const float pAvg = 0.5f * (a.pressure + b.pressure);
				const float taper = n >= 6 ? std::clamp((std::min)(static_cast<float>(i) / 3.0f, static_cast<float>(n - i) / 3.0f), 0.38f, 1.0f) : 1.0f;
				rt->DrawLine(D2D1::Point2F(a.x, a.y), D2D1::Point2F(b.x, b.y), br.Get(),
					baseW * std::clamp(0.35f + 1.15f * pAvg, 0.25f, 1.9f) * taper, roundStyle.Get());
			}
			return;
		}
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		if (!factory) return;
		ComPtr<ID2D1PathGeometry> geo;
		if (FAILED(factory->CreatePathGeometry(&geo)) || !geo) return;
		ComPtr<ID2D1GeometrySink> sink;
		if (FAILED(geo->Open(&sink)) || !sink) return;
		sink->BeginFigure(D2D1::Point2F(stroke.points[0].x, stroke.points[0].y), D2D1_FIGURE_BEGIN_HOLLOW);
		if (stroke.smoothed && stroke.points.size() >= 3)
		{
			for (std::size_t i = 1; i + 1 < stroke.points.size(); ++i)
			{
				const auto& c = stroke.points[i];
				const auto& nx = stroke.points[i + 1];
				sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(c.x, c.y), D2D1::Point2F(0.5f * (c.x + nx.x), 0.5f * (c.y + nx.y))));
			}
			sink->AddLine(D2D1::Point2F(stroke.points.back().x, stroke.points.back().y));
		}
		else
		{
			for (std::size_t i = 1; i < stroke.points.size(); ++i) sink->AddLine(D2D1::Point2F(stroke.points[i].x, stroke.points[i].y));
		}
		sink->EndFigure(D2D1_FIGURE_END_OPEN);
		ComPtr<ID2D1StrokeStyle> style = CreateStrokeStyle(rt, isDashed, !isHighlighter, 5.0f, 3.8f);
		if (SUCCEEDED(sink->Close())) rt->DrawGeometry(geo.Get(), br.Get(), baseW, style.Get());
	}

	void NativeSurface::DrawFunctionPlot(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		const WbRect r = localBounds.Normalized();
		if (r.Empty()) return;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(WbColorToD2D(shape.strokeColor, opacityMul), &br)) || !br) return;
		if (shape.fillColor.a > 0)
		{
			br->SetColor(WbColorToD2D(shape.fillColor, opacityMul));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get());
		}

		const WbFunctionPlotResult plot = PlotFunctionInRect(shape, r, 360);
		const float mapX = (plot.xMax - plot.xMin) > 1e-9 ? static_cast<float>((0.0 - plot.xMin) / (plot.xMax - plot.xMin)) : 0.5f;
		const float mapY = (plot.yMax - plot.yMin) > 1e-9 ? static_cast<float>((0.0 - plot.yMin) / (plot.yMax - plot.yMin)) : 0.5f;
		const float ox = r.Left() + mapX * r.width;
		const float oy = r.Bottom() - mapY * r.height;

		rt->PushAxisAlignedClip(ToD2DRect(r), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowGrid))
		{
			br->SetColor(D2D1::ColorF(0.5f, 0.5f, 0.5f, 0.16f * opacityMul));
			for (int i = 1; i < 10; ++i)
			{
				const float gx = r.Left() + r.width * static_cast<float>(i) / 10.0f;
				const float gy = r.Top() + r.height * static_cast<float>(i) / 10.0f;
				rt->DrawLine(D2D1::Point2F(gx, r.Top()), D2D1::Point2F(gx, r.Bottom()), br.Get(), 0.75f);
				rt->DrawLine(D2D1::Point2F(r.Left(), gy), D2D1::Point2F(r.Right(), gy), br.Get(), 0.75f);
			}
		}
		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowAxes))
		{
			br->SetColor(D2D1::ColorF(0.45f, 0.48f, 0.48f, 0.78f * opacityMul));
			if (oy >= r.Top() && oy <= r.Bottom())
			{
				rt->DrawLine(D2D1::Point2F(r.Left(), oy), D2D1::Point2F(r.Right(), oy), br.Get(), 1.25f);
				DrawFilledArrowHead(rt, br.Get(), { r.Right() - 2.0f, oy }, { 1.0f, 0.0f }, 8.0f);
			}
			if (ox >= r.Left() && ox <= r.Right())
			{
				rt->DrawLine(D2D1::Point2F(ox, r.Bottom()), D2D1::Point2F(ox, r.Top()), br.Get(), 1.25f);
				DrawFilledArrowHead(rt, br.Get(), { ox, r.Top() + 2.0f }, { 0.0f, -1.0f }, 8.0f);
			}
		}
		br->SetColor(WbColorToD2D(shape.strokeColor, opacityMul));
		ComPtr<ID2D1StrokeStyle> cs = CreateStrokeStyle(rt, shape.dashed, true);
		for (const auto& seg : plot.segments)
		{
			if (seg.points.size() >= 2) DrawPolygonGeometry(rt, seg.points, false, nullptr, br.Get(), (std::max)(shape.strokeWidth, 1.5f), cs.Get());
		}
		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowLabels) && !plot.formulaLabel.empty())
		{
			if (auto fmt = CreateUiFormat(13.0f, true, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR))
			{
				const std::wstring wl = WbUtf8ToWide(plot.formulaLabel);
				rt->DrawText(wl.c_str(), static_cast<UINT32>(wl.size()), fmt.Get(),
					D2D1::RectF(r.Left() + 10.0f, r.Top() + 8.0f, r.Right() - 10.0f, r.Top() + 30.0f), br.Get());
			}
		}
		rt->PopAxisAlignedClip();

		br->SetColor(D2D1::ColorF(0.55f, 0.55f, 0.55f, 0.25f * opacityMul));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get(), 1.0f);
	}

	void NativeSurface::DrawSolidShape(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		const WbRect r = localBounds.Normalized();
		if (r.Empty()) return;
		const WbProjectedSolid proj = ProjectSolid(shape, r);
		ComPtr<ID2D1SolidColorBrush> solidBr;
		ComPtr<ID2D1SolidColorBrush> hiddenBr;
		if (FAILED(rt->CreateSolidColorBrush(WbColorToD2D(shape.strokeColor, opacityMul), &solidBr)) || !solidBr) return;
		rt->CreateSolidColorBrush(WbColorToD2D(shape.strokeColor, 0.42f * opacityMul), &hiddenBr);
		ComPtr<ID2D1StrokeStyle> dash = CreateStrokeStyle(rt, true, true, 4.5f, 3.8f);
		ComPtr<ID2D1StrokeStyle> solid = CreateStrokeStyle(rt, shape.dashed, true);
		const float lw = (std::max)(shape.strokeWidth, 1.2f);
		const bool showHidden = HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowHiddenEdges);
		if (showHidden && hiddenBr)
		{
			for (const auto& e : proj.edges)
			{
				if (e.hidden && !e.auxiliary) rt->DrawLine(ToD2DPt(e.a), ToD2DPt(e.b), hiddenBr.Get(), lw * 0.85f, dash.Get());
			}
		}
		for (const auto& e : proj.edges)
		{
			if (!e.hidden && !e.auxiliary) rt->DrawLine(ToD2DPt(e.a), ToD2DPt(e.b), solidBr.Get(), lw, solid.Get());
		}
	}

	void NativeSurface::DrawShape(ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		if (!rt) return;
		if (shape.kind == WbShapeKind::FunctionPlot) { DrawFunctionPlot(rt, shape, localBounds, opacityMul); return; }
		if (IsSolidShape(shape.kind)) { DrawSolidShape(rt, shape, localBounds, opacityMul); return; }

		const WbRect r = localBounds.Normalized();
		const float lw = (std::max)(shape.strokeWidth, 0.5f);
		const bool dashed = shape.dashed || shape.kind == WbShapeKind::DashedLine;
		ComPtr<ID2D1SolidColorBrush> fillBr;
		ComPtr<ID2D1SolidColorBrush> strokeBr;
		if (shape.fillColor.a > 0) rt->CreateSolidColorBrush(WbColorToD2D(shape.fillColor, opacityMul), &fillBr);
		if (shape.strokeColor.a > 0) rt->CreateSolidColorBrush(WbColorToD2D(shape.strokeColor, opacityMul), &strokeBr);
		ComPtr<ID2D1StrokeStyle> style = CreateStrokeStyle(rt, dashed, true, 5.0f, 3.8f);

		switch (shape.kind)
		{
		case WbShapeKind::Line:
		case WbShapeKind::DashedLine:
		case WbShapeKind::Arrow:
		case WbShapeKind::DoubleArrow:
		{
			const WbVec2 p0{ localBounds.x, localBounds.y };
			const WbVec2 p1{ localBounds.x + localBounds.width, localBounds.y + localBounds.height };
			if (strokeBr)
			{
				rt->DrawLine(ToD2DPt(p0), ToD2DPt(p1), strokeBr.Get(), lw, style.Get());
				const float asz = std::clamp(lw * 4.2f, 10.0f, 30.0f);
				if (shape.kind == WbShapeKind::Arrow || shape.kind == WbShapeKind::DoubleArrow) DrawFilledArrowHead(rt, strokeBr.Get(), p1, p1 - p0, asz);
				if (shape.kind == WbShapeKind::DoubleArrow) DrawFilledArrowHead(rt, strokeBr.Get(), p0, p0 - p1, asz);
			}
			break;
		}
		case WbShapeKind::Rect:
			if (fillBr) rt->FillRectangle(ToD2DRect(r), fillBr.Get());
			if (strokeBr) rt->DrawRectangle(ToD2DRect(r), strokeBr.Get(), lw, style.Get());
			break;
		case WbShapeKind::RoundRect:
		{
			const float rad = (std::min)({ (std::max)(shape.cornerRadius, 0.0f), r.width * 0.5f, r.height * 0.5f });
			if (fillBr) rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), rad, rad), fillBr.Get());
			if (strokeBr) rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), rad, rad), strokeBr.Get(), lw, style.Get());
			break;
		}
		case WbShapeKind::Circle:
		{
			const float rad = 0.5f * (std::min)(r.width, r.height);
			if (fillBr) rt->FillEllipse(D2D1::Ellipse(ToD2DPt(r.Center()), rad, rad), fillBr.Get());
			if (strokeBr) rt->DrawEllipse(D2D1::Ellipse(ToD2DPt(r.Center()), rad, rad), strokeBr.Get(), lw, style.Get());
			break;
		}
		case WbShapeKind::Ellipse:
			if (fillBr) rt->FillEllipse(D2D1::Ellipse(ToD2DPt(r.Center()), r.width * 0.5f, r.height * 0.5f), fillBr.Get());
			if (strokeBr) rt->DrawEllipse(D2D1::Ellipse(ToD2DPt(r.Center()), r.width * 0.5f, r.height * 0.5f), strokeBr.Get(), lw, style.Get());
			break;
		default:
			DrawPolygonGeometry(rt, BuildShapeLocalPolygon(shape, r), true, fillBr.Get(), strokeBr.Get(), lw, style.Get());
			break;
		}
	}

	void NativeSurface::DrawImageObject(CacheContext& cache, const WbDocument& doc, const WbObject& obj)
	{
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty() || !cache.rt) return;
		const WbAsset* asset = FindAsset(doc, obj.image.assetId);
		ID2D1Bitmap* bmp = asset ? GetOrCreateAssetBitmap(cache, *asset) : nullptr;
		const float eff = std::clamp(obj.opacity * obj.image.opacity, 0.0f, 1.0f);
		if (!bmp) return;

		const D2D1_SIZE_F sz = bmp->GetSize();
		const WbRect cn = obj.image.cropRect.Normalized();
		const D2D1_RECT_F src{
			std::clamp(cn.Left(), 0.0f, 1.0f) * sz.width,
			std::clamp(cn.Top(), 0.0f, 1.0f) * sz.height,
			std::clamp(cn.Right(), 0.0f, 1.0f) * sz.width,
			std::clamp(cn.Bottom(), 0.0f, 1.0f) * sz.height
		};
		const D2D1_RECT_F safeSrc = (src.right > src.left && src.bottom > src.top) ? src : D2D1::RectF(0, 0, sz.width, sz.height);
		D2D1_MATRIX_3X2_F old{};
		cache.rt->GetTransform(&old);
		if (obj.image.flipX || obj.image.flipY)
		{
			cache.rt->SetTransform(D2D1::Matrix3x2F::Scale(obj.image.flipX ? -1.0f : 1.0f, obj.image.flipY ? -1.0f : 1.0f, ToD2DPt(r.Center())) * old);
		}
		cache.rt->DrawBitmap(bmp, ToD2DRect(r), eff, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, safeSrc);
		if (obj.image.flipX || obj.image.flipY) cache.rt->SetTransform(old);
	}

	void NativeSurface::DrawTextObject(ID2D1RenderTarget* rt, const WbObject& obj, bool isSticky, bool suppressText)
	{
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty() || !rt) return;
		const auto& st = obj.text.style;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(WbColorToD2D(st.textColor, obj.opacity), &br)) || !br) return;

		if (isSticky)
		{
			const WbColor bg = st.bgColor.a > 0 ? st.bgColor : WbColor::StickyYellow();
			br->SetColor(D2D1::ColorF(0, 0, 0, 0.08f * obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.Left(), r.Top() + 2.0f, r.Right(), r.Bottom() + 3.0f), 8.0f, 8.0f), br.Get());
			br->SetColor(WbColorToD2D(bg, obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get());
			br->SetColor(D2D1::ColorF(0, 0, 0, 0.14f * obj.opacity));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get(), 1.0f);
		}
		else if (st.bgColor.a > 0)
		{
			br->SetColor(WbColorToD2D(st.bgColor, obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 4.0f, 4.0f), br.Get());
		}

		if (suppressText || obj.text.text.empty() || !dwriteFactory_) return;
		auto fmt = CreateTextFormat(st, 1.0f);
		if (!fmt) return;
		const float pad = (std::max)(st.padding, 4.0f);
		const std::wstring wt = WbUtf8ToWide(obj.text.text);
		ComPtr<IDWriteTextLayout> layout;
		if (SUCCEEDED(dwriteFactory_->CreateTextLayout(wt.c_str(), static_cast<UINT32>(wt.size()), fmt.Get(),
			(std::max)(r.width - pad * 2.0f, 10.0f), (std::max)(r.height - pad * 2.0f, 10.0f), &layout)) && layout)
		{
			if (st.underline && !wt.empty()) layout->SetUnderline(TRUE, { 0u, static_cast<UINT32>(wt.size()) });
			br->SetColor(WbColorToD2D(st.textColor, obj.opacity));
			rt->DrawTextLayout(D2D1::Point2F(r.Left() + pad, r.Top() + pad), layout.Get(), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
	}

	void NativeSurface::DrawMindMapObject(ID2D1RenderTarget* rt, const WbObject& obj, WbId hideNodeId)
	{
		if (!rt || obj.mindMap.nodes.empty()) return;
		WbMindMapData copy = obj.mindMap;
		const WbMindMapLayoutResult layoutRes = WbMindMapEngine::ComputeLayout(copy, { 0.0f, 0.0f });
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		ComPtr<ID2D1SolidColorBrush> br;
		if (!factory || FAILED(rt->CreateSolidColorBrush(WbRgbHex(0x006A63, obj.opacity), &br)) || !br) return;

		for (const auto& edge : layoutRes.edges)
		{
			const WbMindMapNode* child = WbMindMapEngine::FindNode(copy, edge.childId);
			br->SetColor(WbColorToD2D(child ? child->color : WbColor::FromRgbHex(0x006A63), 0.85f * obj.opacity));
			ComPtr<ID2D1PathGeometry> geo;
			if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo)
			{
				ComPtr<ID2D1GeometrySink> sink;
				if (SUCCEEDED(geo->Open(&sink)) && sink)
				{
					sink->BeginFigure(ToD2DPt(edge.p0), D2D1_FIGURE_BEGIN_HOLLOW);
					sink->AddBezier(D2D1::BezierSegment(ToD2DPt(edge.c1), ToD2DPt(edge.c2), ToD2DPt(edge.p3)));
					sink->EndFigure(D2D1_FIGURE_END_OPEN);
					if (SUCCEEDED(sink->Close())) rt->DrawGeometry(geo.Get(), br.Get(), 2.4f);
				}
			}
		}

		auto nodeFmt = CreateUiFormat(14.0f, true);
		auto badgeFmt = CreateUiFormat(11.0f, true);
		for (WbId nid : layoutRes.visibleNodeIds)
		{
			const WbMindMapNode* node = WbMindMapEngine::FindNode(copy, nid);
			if (!node) continue;
			const D2D1_RECT_F nr = ToD2DRect(node->rect);
			const bool isRoot = (node->id == copy.rootId);
			const float rad = isRoot ? 8.0f : 6.0f;
			br->SetColor(WbColorToD2D(node->color, obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(nr, rad, rad), br.Get());
			if (nid != hideNodeId && nodeFmt && !node->text.empty())
			{
				const std::wstring wt = WbUtf8ToWide(node->text);
				br->SetColor(WbColorToD2D(node->textColor, obj.opacity));
				rt->DrawText(wt.c_str(), static_cast<UINT32>(wt.size()), nodeFmt.Get(), nr, br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
			if (!isRoot && !FindMindMapChildren(copy, node->id).empty())
			{
				const D2D1_POINT_2F bc{ node->rect.CenterX() < 0.0f ? nr.left - 1.0f : nr.right + 1.0f, (nr.top + nr.bottom) * 0.5f };
				br->SetColor(D2D1::ColorF(1, 1, 1, obj.opacity));
				rt->FillEllipse(D2D1::Ellipse(bc, 8.0f, 8.0f), br.Get());
				br->SetColor(WbColorToD2D(node->color, obj.opacity));
				rt->DrawEllipse(D2D1::Ellipse(bc, 8.0f, 8.0f), br.Get(), 1.2f);
				if (badgeFmt) rt->DrawText(node->collapsed ? L"+" : L"-", 1, badgeFmt.Get(), D2D1::RectF(bc.x - 8, bc.y - 8, bc.x + 8, bc.y + 8), br.Get());
			}
		}
	}

	void NativeSurface::DrawMaskObject(CacheContext& cache, const WbObject& obj)
	{
		if (!cache.rt) return;
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty()) return;
		if (ID2D1Bitmap* bmp = GetOrCreateMaskBitmap(cache, obj.id, obj.mask))
		{
			cache.rt->DrawBitmap(bmp, ToD2DRect(r), obj.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
		}
		const float revealed = WbScratchMask::RevealedRatio(obj.mask);
		if (revealed < 0.7f && !obj.mask.label.empty())
		{
			if (auto fmt = CreateUiFormat(14.0f, true))
			{
				ComPtr<ID2D1SolidColorBrush> br;
				if (SUCCEEDED(cache.rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.85f * (1.0f - revealed)), &br)) && br)
				{
					const std::wstring wl = WbUtf8ToWide(obj.mask.label);
					cache.rt->DrawText(wl.c_str(), static_cast<UINT32>(wl.size()), fmt.Get(), ToD2DRect(r), br.Get());
				}
			}
		}
	}

	void NativeSurface::DrawObject(
		CacheContext& cache, const WbDocument& doc, const WbObject& obj,
		WbId hideTextObjectId, WbId hideMindMapNodeId)
	{
		if (!cache.rt || obj.hidden || obj.kind == WbObjectKind::Group) return;
		D2D1_MATRIX_3X2_F prev{};
		cache.rt->GetTransform(&prev);
		cache.rt->SetTransform(ToD2DMatrix(obj.transform) * prev);
		switch (obj.kind)
		{
		case WbObjectKind::StrokeGroup:
			for (const auto& s : obj.strokes) DrawStroke(cache.rt, s, obj.opacity);
			break;
		case WbObjectKind::Shape: DrawShape(cache.rt, obj.shape, obj.localBounds, obj.opacity); break;
		case WbObjectKind::Image: DrawImageObject(cache, doc, obj); break;
		case WbObjectKind::Text: DrawTextObject(cache.rt, obj, false, obj.id == hideTextObjectId); break;
		case WbObjectKind::StickyNote: DrawTextObject(cache.rt, obj, true, obj.id == hideTextObjectId); break;
		case WbObjectKind::MindMap: DrawMindMapObject(cache.rt, obj, obj.id == hideTextObjectId ? hideMindMapNodeId : kWbInvalidId); break;
		case WbObjectKind::Mask: DrawMaskObject(cache, obj); break;
		default: break;
		}
		cache.rt->SetTransform(prev);
	}

	void NativeSurface::RenderPageObjects(
		ID2D1RenderTarget* rt, const WbDocument& doc, std::size_t pageIndex,
		D2D1_RECT_F targetRect, const WbViewport& vp, bool drawBgImage,
		WbId hideTextObjectId, WbId hideMindMapNodeId)
	{
		if (!rt || pageIndex >= doc.pages.size()) return;
		const WbPage& page = doc.pages[pageIndex];
		if (cachedTarget_ != rt) { ReleaseDeviceResources(); cachedTarget_ = rt; }
		CacheContext cache{ rt, &imageCache_, &maskCache_ };

		rt->PushAxisAlignedClip(targetRect, D2D1_ANTIALIAS_MODE_ALIASED);
		if (drawBgImage)
		{
			if (const WbAsset* bg = FindAsset(doc, page.bgImageAssetId))
			{
				if (ID2D1Bitmap* bmp = GetOrCreateAssetBitmap(cache, *bg))
				{
					rt->DrawBitmap(bmp, targetRect, std::clamp(page.bgImageOpacity, 0.0f, 1.0f), D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
				}
			}
		}

		std::vector<const WbObject*> sorted;
		sorted.reserve(page.objects.size());
		for (const auto& o : page.objects) sorted.push_back(&o);
		std::stable_sort(sorted.begin(), sorted.end(), [](const WbObject* a, const WbObject* b) { return a->zOrder < b->zOrder; });

		D2D1_MATRIX_3X2_F old{};
		rt->GetTransform(&old);
		rt->SetTransform(ViewportMatrix(vp) * old);
		for (const WbObject* o : sorted) DrawObject(cache, doc, *o, hideTextObjectId, hideMindMapNodeId);
		rt->SetTransform(old);
		rt->PopAxisAlignedClip();
	}

	WbPixelBuffer NativeSurface::RenderPageToPixelBuffer(
		const WbDocument& doc, std::size_t pageIndex, const WbExportOptions& options)
	{
		WbPixelBuffer result;
		if (pageIndex >= doc.pages.size() || !EnsureFactories()) return result;

		const int scale = std::clamp(options.scale, 1, 4);
		const int w = (std::max)(1, options.baseWidth * scale);
		const int h = (std::max)(1, options.baseHeight * scale);
		if (w > 16384 || h > 16384) return result;

		ComPtr<IWICBitmap> wicBmp;
		if (FAILED(wicFactory_->CreateBitmap(static_cast<UINT>(w), static_cast<UINT>(h),
			GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &wicBmp)) || !wicBmp) return result;

		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
		ComPtr<ID2D1RenderTarget> rt;
		if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &rt)) || !rt)
		{
			props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
			if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &rt)) || !rt) return result;
		}

		// Render background + pattern only (objects cleared to avoid double-draw haloing),
		// then draw all objects once in pure vector Direct2D + DirectWrite.
		const WbPage& page = doc.pages[pageIndex];
		WbDocument bgOnlyDoc;
		bgOnlyDoc.schemaVersion = doc.schemaVersion;
		bgOnlyDoc.title = doc.title;
		bgOnlyDoc.activePageIndex = 0;
		bgOnlyDoc.assets = doc.assets;
		WbPage bgPage = page;
		bgPage.objects.clear();
		bgOnlyDoc.pages.push_back(std::move(bgPage));
		WbPixelBuffer bgBuf = RenderPageSoftware(bgOnlyDoc, 0, options);
		ComPtr<ID2D1Bitmap> bgLayer;
		if (bgBuf.IsValid())
		{
			const auto bgra = bgBuf.ToPremultiplied().ToBgraBytes();
			const D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
				D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
			rt->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(w), static_cast<UINT32>(h)), bgra.data(), static_cast<UINT32>(w * 4), &bp, &bgLayer);
		}

		std::unordered_map<WbId, CachedBitmap> localImages;
		std::unordered_map<WbId, CachedMask> localMasks;
		CacheContext cache{ rt.Get(), &localImages, &localMasks };

		WbViewport vp;
		vp.LoadFromPage(page);
		vp.zoom *= static_cast<float>(scale);
		vp.panX *= static_cast<double>(scale);
		vp.panY *= static_cast<double>(scale);

		rt->BeginDraw();
		rt->Clear(options.includeBackground ? WbColorToD2D(page.bgColor) : D2D1::ColorF(0, 0, 0, 0));
		if (bgLayer) rt->DrawBitmap(bgLayer.Get(), D2D1::RectF(0, 0, static_cast<float>(w), static_cast<float>(h)));

		// Re-draw vector D2D + DirectWrite text/objects crisply over background/pattern.
		std::vector<const WbObject*> sorted;
		sorted.reserve(page.objects.size());
		for (const auto& o : page.objects) sorted.push_back(&o);
		std::stable_sort(sorted.begin(), sorted.end(), [](const WbObject* a, const WbObject* b) { return a->zOrder < b->zOrder; });
		rt->SetTransform(ViewportMatrix(vp));
		for (const WbObject* o : sorted) DrawObject(cache, doc, *o, kWbInvalidId, kWbInvalidId);
		rt->SetTransform(D2D1::Matrix3x2F::Identity());
		if (FAILED(rt->EndDraw())) return result;

		WICRect lr{ 0, 0, w, h };
		ComPtr<IWICBitmapLock> lock;
		if (FAILED(wicBmp->Lock(&lr, WICBitmapLockRead, &lock)) || !lock) return result;
		UINT cb = 0, stride = 0;
		BYTE* pb = nullptr;
		if (FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&cb, &pb)) || !pb) return result;
		const std::size_t rowBytes = static_cast<std::size_t>(w) * 4u;
		std::vector<std::uint8_t> outBgra(rowBytes * static_cast<std::size_t>(h));
		for (int y = 0; y < h; ++y)
		{
			std::memcpy(outBgra.data() + static_cast<std::size_t>(y) * rowBytes, pb + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), rowBytes);
		}
		return WbPixelBuffer::FromBgraBytes(w, h, outBgra, true).ToStraight();
	}

	void NativeSurface::DrawPanelChrome(ID2D1RenderTarget* rt, D2D1_RECT_F rect, float radius, const WbUi3Palette& pal) const
	{
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.shadow, &br)) || !br) return;
		const D2D1_RECT_F sr{ rect.left, rect.top + pal.shadowOffsetY, rect.right, rect.bottom + pal.shadowOffsetY + 1.0f };
		rt->FillRoundedRectangle(D2D1::RoundedRect(sr, radius, radius), br.Get());
		br->SetColor(pal.surface);
		rt->FillRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br.Get());
		br->SetColor(pal.frame);
		rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, radius, radius), br.Get(), pal.frameWidth);
	}

	void NativeSurface::DrawUiButton(
		ID2D1RenderTarget* rt, ID2D1SolidColorBrush* br, IDWriteTextFormat* fmt,
		D2D1_RECT_F rect, const wchar_t* label, const WbUi3Palette& pal,
		bool active, bool danger, bool filledAccent) const
	{
		D2D1_COLOR_F bg = pal.chipBg;
		D2D1_COLOR_F fg = pal.text;
		if (filledAccent) { bg = pal.accent; fg = pal.textOnAccent; }
		else if (active) { bg = pal.selectedFill; fg = pal.accent; }
		else if (danger) { bg = pal.dangerFill; fg = pal.danger; }

		br->SetColor(bg);
		rt->FillRoundedRectangle(D2D1::RoundedRect(rect, pal.buttonRadius, pal.buttonRadius), br);
		if (active && !filledAccent)
		{
			br->SetColor(pal.selectedFrame);
			rt->DrawRoundedRectangle(D2D1::RoundedRect(rect, pal.buttonRadius, pal.buttonRadius), br, pal.frameWidth);
		}
		if (fmt && label && label[0] != L'\0')
		{
			br->SetColor(fg);
			rt->DrawText(label, static_cast<UINT32>(std::wcslen(label)), fmt, rect, br, D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
	}

	void NativeSurface::DrawSelectionAndOverlays(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		const WbViewport& vp = interaction_.Viewport();
		const float s = pal.scale;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.accent, &br)) || !br) return;

		if (dragTarget_ == DragTarget::SmartStroke || hasLiveShape_ || hasLiveMaskRect_)
		{
			D2D1_MATRIX_3X2_F prev{};
			rt->GetTransform(&prev);
			rt->SetTransform(ViewportMatrix(vp) * prev);
			if (dragTarget_ == DragTarget::SmartStroke) DrawStroke(rt, liveStroke_, 1.0f);
			if (hasLiveShape_) DrawShape(rt, liveShape_, liveShapeBounds_, 0.9f);
			if (hasLiveMaskRect_)
			{
				br->SetColor(WbRgbHex(0x464D4D, 0.62f));
				rt->FillRectangle(ToD2DRect(liveMaskRect_), br.Get());
				br->SetColor(pal.accent);
				ComPtr<ID2D1StrokeStyle> ds = CreateStrokeStyle(rt, true, false, 5.0f, 4.0f);
				rt->DrawRectangle(ToD2DRect(liveMaskRect_), br.Get(), 1.5f / (std::max)(vp.zoom, 0.1f), ds.Get());
			}
			rt->SetTransform(prev);
		}

		// Snap guides (UI3 accent teal for objects, muted frame for grid).
		ComPtr<ID2D1StrokeStyle> guideDash = CreateStrokeStyle(rt, true, false, 5.0f, 4.0f);
		for (const auto& g : interaction_.ActiveSnapGuides())
		{
			br->SetColor(g.isGrid ? pal.textMuted : pal.accent);
			if (g.vertical) rt->DrawLine(ToD2DPt(vp.WorldToScreen({ g.position, g.spanStart })), ToD2DPt(vp.WorldToScreen({ g.position, g.spanEnd })), br.Get(), 1.25f * s, guideDash.Get());
			else rt->DrawLine(ToD2DPt(vp.WorldToScreen({ g.spanStart, g.position })), ToD2DPt(vp.WorldToScreen({ g.spanEnd, g.position })), br.Get(), 1.25f * s, guideDash.Get());
		}

		if (interaction_.HasSelection())
		{
			const WbOrientedBox ob = interaction_.GetSelectionOrientedBox(store_);
			const bool locked = interaction_.SelectionContainsLocked(store_);
			if (ob.valid)
			{
				std::vector<WbVec2> sc;
				for (const auto& c : ob.corners) sc.push_back(vp.WorldToScreen(c));
				br->SetColor(locked ? pal.danger : pal.accent);
				ComPtr<ID2D1StrokeStyle> st = CreateStrokeStyle(rt, locked, false, 4.0f, 3.0f);
				DrawPolygonGeometry(rt, sc, true, nullptr, br.Get(), 1.5f * s, st.Get());
				if (!locked)
				{
					const auto handles = interaction_.GetActiveHandles(store_);
					rt->DrawLine(ToD2DPt(handles[1].screenPos), ToD2DPt(handles[8].screenPos), br.Get(), 1.2f * s);
					const float hr = 4.5f * s;
					for (std::size_t i = 0; i < 8; ++i)
					{
						const D2D1_POINT_2F hp = ToD2DPt(handles[i].screenPos);
						br->SetColor(pal.surfaceElevated);
						rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hp.x - hr, hp.y - hr, hp.x + hr, hp.y + hr), 2.0f * s, 2.0f * s), br.Get());
						br->SetColor(pal.accent);
						rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hp.x - hr, hp.y - hr, hp.x + hr, hp.y + hr), 2.0f * s, 2.0f * s), br.Get(), 1.3f * s);
					}
					const D2D1_POINT_2F rp = ToD2DPt(handles[8].screenPos);
					br->SetColor(pal.surfaceElevated);
					rt->FillEllipse(D2D1::Ellipse(rp, 5.5f * s, 5.5f * s), br.Get());
					br->SetColor(pal.accent);
					rt->DrawEllipse(D2D1::Ellipse(rp, 5.5f * s, 5.5f * s), br.Get(), 1.4f * s);
				}
			}
		}

		if (interaction_.IsMarqueeActive())
		{
			const WbRect sr = vp.WorldRectToScreen(interaction_.MarqueeWorldRect());
			br->SetColor(pal.selectedFill);
			rt->FillRectangle(ToD2DRect(sr), br.Get());
			br->SetColor(pal.accent);
			rt->DrawRectangle(ToD2DRect(sr), br.Get(), 1.2f * s, guideDash.Get());
		}

		if (interaction_.IsLassoActive() && interaction_.LassoWorldPolygon().size() >= 2)
		{
			std::vector<WbVec2> spts;
			for (const auto& p : interaction_.LassoWorldPolygon()) spts.push_back(vp.WorldToScreen(p));
			ComPtr<ID2D1SolidColorBrush> fillBr;
			rt->CreateSolidColorBrush(pal.selectedFill, &fillBr);
			br->SetColor(pal.accent);
			DrawPolygonGeometry(rt, spts, true, fillBr.Get(), br.Get(), 1.6f * s, guideDash.Get());
		}
	}

	void NativeSurface::DrawSubStrip(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		const auto btns = BuildSubStripButtons(pal);
		if (btns.empty()) return;
		const float p = 5.0f * pal.scale;
		const D2D1_RECT_F bar{ btns.front().rect.left - p, btns.front().rect.top - p, btns.back().rect.right + p, btns.front().rect.bottom + p };
		DrawPanelChrome(rt, bar, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto fmt = CreateUiFormat(12.0f * pal.scale, false);
		for (const auto& b : btns) DrawUiButton(rt, br.Get(), fmt.Get(), b.rect, b.label, pal, b.active, b.danger);
	}

	void NativeSurface::DrawContextActionBar(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		const auto btns = BuildContextBarButtons(pal);
		if (btns.empty()) return;
		const float p = 5.0f * pal.scale;
		const D2D1_RECT_F bar{ btns.front().rect.left - p, btns.front().rect.top - p, btns.back().rect.right + p, btns.front().rect.bottom + p };
		DrawPanelChrome(rt, bar, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto fmt = CreateUiFormat(11.5f * pal.scale, false);
		for (const auto& b : btns) DrawUiButton(rt, br.Get(), fmt.Get(), b.rect, b.label, pal, b.active, b.danger);
	}

	void NativeSurface::DrawSubjectTools(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		const WbViewport& vp = interaction_.Viewport();
		const float s = pal.scale;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.toolTickMajor, &br)) || !br) return;
		auto tickFmt = CreateUiFormat(10.5f * s, true);

		if (ruler_.visible)
		{
			std::vector<WbVec2> sc;
			for (const auto& c : ruler_.Corners()) sc.push_back(vp.WorldToScreen(c));
			ComPtr<ID2D1SolidColorBrush> fb;
			rt->CreateSolidColorBrush(pal.toolGlassFill, &fb);
			br->SetColor(pal.toolGlassStroke);
			DrawPolygonGeometry(rt, sc, true, fb.Get(), br.Get(), 1.4f * s, nullptr);
			for (const auto& t : ruler_.GenerateTicks(true))
			{
				const WbVec2 a = vp.WorldToScreen(t.a);
				const WbVec2 b = vp.WorldToScreen(t.b);
				br->SetColor(t.major ? pal.toolTickMajor : pal.toolTickMinor);
				rt->DrawLine(ToD2DPt(a), ToD2DPt(b), br.Get(), (t.major ? 1.3f : 0.85f) * s);
				if (t.major && !t.label.empty() && tickFmt)
				{
					const WbVec2 lp = b + (b - a).Normalized() * (10.0f * s);
					const std::wstring wl = WbUtf8ToWide(t.label);
					rt->DrawText(wl.c_str(), static_cast<UINT32>(wl.size()), tickFmt.Get(), D2D1::RectF(lp.x - 14 * s, lp.y - 8 * s, lp.x + 14 * s, lp.y + 8 * s), br.Get());
				}
			}
		}

		if (setSquare_.visible)
		{
			const auto ow = setSquare_.Vertices();
			const auto iw = setSquare_.InnerCutoutVertices();
			ComPtr<ID2D1Factory> factory;
			rt->GetFactory(&factory);
			if (factory)
			{
				ComPtr<ID2D1PathGeometry> geo;
				if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo)
				{
					ComPtr<ID2D1GeometrySink> sink;
					if (SUCCEEDED(geo->Open(&sink)) && sink)
					{
						sink->SetFillMode(D2D1_FILL_MODE_ALTERNATE);
						sink->BeginFigure(ToD2DPt(vp.WorldToScreen(ow[0])), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(ToD2DPt(vp.WorldToScreen(ow[1])));
						sink->AddLine(ToD2DPt(vp.WorldToScreen(ow[2])));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);
						sink->BeginFigure(ToD2DPt(vp.WorldToScreen(iw[0])), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(ToD2DPt(vp.WorldToScreen(iw[1])));
						sink->AddLine(ToD2DPt(vp.WorldToScreen(iw[2])));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);
						if (SUCCEEDED(sink->Close()))
						{
							br->SetColor(pal.toolGlassFill);
							rt->FillGeometry(geo.Get(), br.Get());
							br->SetColor(pal.toolGlassStroke);
							rt->DrawGeometry(geo.Get(), br.Get(), 1.4f * s);
						}
					}
				}
			}
			for (const auto& t : setSquare_.GenerateTicks())
			{
				br->SetColor(t.major ? pal.toolTickMajor : pal.toolTickMinor);
				rt->DrawLine(ToD2DPt(vp.WorldToScreen(t.a)), ToD2DPt(vp.WorldToScreen(t.b)), br.Get(), (t.major ? 1.2f : 0.8f) * s);
			}
		}

		if (protractor_.visible)
		{
			std::vector<WbVec2> semi;
			for (const auto& p : protractor_.ArcPoints(72)) semi.push_back(vp.WorldToScreen(p));
			ComPtr<ID2D1SolidColorBrush> fb;
			rt->CreateSolidColorBrush(pal.toolGlassFill, &fb);
			br->SetColor(pal.toolGlassStroke);
			DrawPolygonGeometry(rt, semi, true, fb.Get(), br.Get(), 1.4f * s, nullptr);
			for (const auto& t : protractor_.GenerateDegreeTicks())
			{
				br->SetColor(t.major ? pal.toolTickMajor : pal.toolTickMinor);
				rt->DrawLine(ToD2DPt(vp.WorldToScreen(t.a)), ToD2DPt(vp.WorldToScreen(t.b)), br.Get(), (t.major ? 1.2f : 0.8f) * s);
			}
			const WbVec2 c = vp.WorldToScreen(protractor_.center);
			const WbVec2 ra = vp.WorldToScreen(protractor_.RayEndpointA());
			const WbVec2 rb = vp.WorldToScreen(protractor_.RayEndpointB());
			br->SetColor(pal.accent);
			rt->DrawLine(ToD2DPt(c), ToD2DPt(ra), br.Get(), 2.0f * s);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(ra), 5.0f * s, 5.0f * s), br.Get());
			br->SetColor(pal.toolTickMajor);
			rt->DrawLine(ToD2DPt(c), ToD2DPt(rb), br.Get(), 2.0f * s);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(rb), 5.0f * s, 5.0f * s), br.Get());

			const WbAngleMeasurement m = protractor_.MeasureCurrentRays();
			wchar_t buf[48]{};
			std::swprintf(buf, 48, L"%.1f\u00b0 %s", m.acuteOrObtuseDeg, AngleClassLabel(m.classification));
			DrawUiButton(rt, br.Get(), tickFmt.Get(), D2D1::RectF(c.x - 52 * s, c.y + 8 * s, c.x + 52 * s, c.y + 30 * s), buf, pal, true);
		}

		if (compass_.visible)
		{
			const WbVec2 pvt = vp.WorldToScreen(compass_.pivot);
			const WbVec2 sty = vp.WorldToScreen(compass_.StylusPoint());
			const float sr = compass_.radiusPx * vp.zoom;
			const WbVec2 mid = (pvt + sty) * 0.5f;
			const WbVec2 hinge{ mid.x, mid.y - (std::max)(82.0f * s, sr * 0.62f) };
			ComPtr<ID2D1StrokeStyle> dash = CreateStrokeStyle(rt, true, false, 5.0f, 4.0f);
			br->SetColor(pal.selectedFrame);
			rt->DrawEllipse(D2D1::Ellipse(ToD2DPt(pvt), sr, sr), br.Get(), 1.2f * s, dash.Get());
			br->SetColor(pal.toolTickMajor);
			rt->DrawLine(ToD2DPt(hinge), ToD2DPt(pvt), br.Get(), 3.6f * s);
			rt->DrawLine(ToD2DPt(hinge), ToD2DPt(sty), br.Get(), 3.6f * s);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(hinge), 7.5f * s, 7.5f * s), br.Get());
			br->SetColor(pal.danger);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(pvt), 5.5f * s, 5.5f * s), br.Get());
			br->SetColor(pal.accent);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(sty), 6.5f * s, 6.5f * s), br.Get());
			wchar_t rbuf[32]{};
			std::swprintf(rbuf, 32, L"r = %.1f cm", compass_.RadiusCm());
			DrawUiButton(rt, br.Get(), tickFmt.Get(), D2D1::RectF(mid.x - 42 * s, mid.y - 24 * s, mid.x + 42 * s, mid.y - 2 * s), rbuf, pal, true);
		}
	}

	void NativeSurface::DrawCurtainOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!curtain_.active) return;
		const WbRect cr{ 0.0f, 0.0f, static_cast<float>(client_.cx), static_cast<float>(client_.cy) };
		const WbRect ap = curtain_.ApertureRect(cr);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(WbRgbHex(0x191C1C, curtain_.EffectiveOpacity()), &br)) || !br) return;
		for (const auto& r : curtain_.CoveredRects(cr)) rt->FillRectangle(ToD2DRect(r), br.Get());
		const float s = pal.scale;
		auto handle = [&](float cx, float cy, bool horiz) {
			const float hw = horiz ? 34.0f * s : 6.0f * s;
			const float hh = horiz ? 6.0f * s : 34.0f * s;
			const D2D1_RECT_F hr{ cx - hw, cy - hh, cx + hw, cy + hh };
			br->SetColor(pal.surfaceElevated);
			rt->FillRoundedRectangle(D2D1::RoundedRect(hr, 4.0f * s, 4.0f * s), br.Get());
			br->SetColor(pal.accent);
			rt->DrawRoundedRectangle(D2D1::RoundedRect(hr, 4.0f * s, 4.0f * s), br.Get(), 1.3f * s);
		};
		handle(ap.CenterX(), (std::max)(8.0f * s, ap.Top()), true);
		handle(ap.CenterX(), (std::min)(cr.Bottom() - 8.0f * s, ap.Bottom()), true);
		handle((std::max)(8.0f * s, ap.Left()), ap.CenterY(), false);
		handle((std::min)(cr.Right() - 8.0f * s, ap.Right()), ap.CenterY(), false);
	}

	void NativeSurface::DrawSpotlightOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!spotlight_.active) return;
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		if (!factory) return;
		const D2D1_RECT_F full{ 0, 0, static_cast<float>(client_.cx), static_cast<float>(client_.cy) };
		ComPtr<ID2D1RectangleGeometry> outer;
		if (FAILED(factory->CreateRectangleGeometry(full, &outer)) || !outer) return;
		ComPtr<ID2D1Geometry> hole;
		if (spotlight_.shape == WbSpotlightShape::Circle)
		{
			ComPtr<ID2D1EllipseGeometry> eg;
			if (SUCCEEDED(factory->CreateEllipseGeometry(D2D1::Ellipse(ToD2DPt(spotlight_.center), spotlight_.radiusPx, spotlight_.radiusPx), &eg))) hole = eg;
		}
		else
		{
			ComPtr<ID2D1RoundedRectangleGeometry> rg;
			if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(ToD2DRect(spotlight_.ApertureRect()), pal.barRadius, pal.barRadius), &rg))) hole = rg;
		}
		ComPtr<ID2D1PathGeometry> combined;
		if (hole && SUCCEEDED(factory->CreatePathGeometry(&combined)) && combined)
		{
			ComPtr<ID2D1GeometrySink> sink;
			if (SUCCEEDED(combined->Open(&sink)) && sink)
			{
				outer->CombineWithGeometry(hole.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get());
				if (SUCCEEDED(sink->Close()))
				{
					ComPtr<ID2D1SolidColorBrush> br;
					if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.05f, 0.06f, 0.06f, spotlight_.dimOpacity), &br)) && br)
					{
						rt->FillGeometry(combined.Get(), br.Get());
						br->SetColor(pal.accent);
						rt->DrawGeometry(hole.Get(), br.Get(), 2.0f * pal.scale);
					}
				}
			}
		}
	}

	void NativeSurface::DrawMagnifierOverlay(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!magnifier_.active || !EnsureFactories()) return;
		const float s = pal.scale;
		const D2D1_RECT_F lens = ToD2DRect(magnifier_.LensRect());
		const int lensPx = std::clamp(static_cast<int>(std::ceil(magnifier_.radiusPx * 2.0f)), 32, 768);
		ComPtr<IWICBitmap> wicBmp;
		if (FAILED(wicFactory_->CreateBitmap(static_cast<UINT>(lensPx), static_cast<UINT>(lensPx),
			GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &wicBmp)) || !wicBmp) return;
		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_SOFTWARE,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
		ComPtr<ID2D1RenderTarget> magRt;
		if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &magRt)) || !magRt) return;

		const WbViewport& base = interaction_.Viewport();
		const WbVec2 wf = base.ScreenToWorld(magnifier_.center);
		WbViewport magVp;
		magVp.zoom = WbViewport::ClampZoom(base.zoom * magnifier_.zoom);
		magVp.panX = static_cast<double>(lensPx) * 0.5 - static_cast<double>(wf.x) * magVp.zoom;
		magVp.panY = static_cast<double>(lensPx) * 0.5 - static_cast<double>(wf.y) * magVp.zoom;

		auto savedTarget = cachedTarget_;
		auto savedImg = std::move(imageCache_);
		auto savedMask = std::move(maskCache_);
		cachedTarget_ = magRt.Get();
		magRt->BeginDraw();
		magRt->Clear(WbRgbHex(currentBgRgb_, 1.0f));
		RenderPageObjects(magRt.Get(), store_.Document(), store_.ActivePageIndex(),
			D2D1::RectF(0, 0, static_cast<float>(lensPx), static_cast<float>(lensPx)), magVp, true);
		const HRESULT hr = magRt->EndDraw();
		imageCache_ = std::move(savedImg);
		maskCache_ = std::move(savedMask);
		cachedTarget_ = savedTarget;
		if (FAILED(hr)) return;

		ComPtr<ID2D1Bitmap> lensBmp;
		if (FAILED(rt->CreateBitmapFromWicBitmap(wicBmp.Get(), nullptr, &lensBmp)) || !lensBmp) return;
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		ComPtr<ID2D1Geometry> clipGeo;
		if (factory)
		{
			if (magnifier_.shape == WbMagnifierShape::Circle)
			{
				ComPtr<ID2D1EllipseGeometry> eg;
				factory->CreateEllipseGeometry(D2D1::Ellipse(ToD2DPt(magnifier_.center), magnifier_.radiusPx, magnifier_.radiusPx), &eg);
				clipGeo = eg;
			}
			else
			{
				ComPtr<ID2D1RoundedRectangleGeometry> rg;
				factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(lens, pal.barRadius, pal.barRadius), &rg);
				clipGeo = rg;
			}
		}
		ComPtr<ID2D1Layer> layer;
		if (clipGeo && SUCCEEDED(rt->CreateLayer(nullptr, &layer)) && layer)
		{
			rt->PushLayer(D2D1::LayerParameters(D2D1::RectF(0, 0, static_cast<float>(client_.cx), static_cast<float>(client_.cy)), clipGeo.Get()), layer.Get());
			rt->DrawBitmap(lensBmp.Get(), lens, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
			rt->PopLayer();
		}
		ComPtr<ID2D1SolidColorBrush> br;
		if (SUCCEEDED(rt->CreateSolidColorBrush(pal.accent, &br)) && br)
		{
			if (clipGeo) rt->DrawGeometry(clipGeo.Get(), br.Get(), 2.2f * s);
			wchar_t zbuf[16]{};
			std::swprintf(zbuf, 16, L"%.1fx", magnifier_.zoom);
			auto fmt = CreateUiFormat(11.0f * s, true);
			DrawUiButton(rt, br.Get(), fmt.Get(), D2D1::RectF(magnifier_.center.x - 22 * s, lens.bottom - 24 * s, magnifier_.center.x + 22 * s, lens.bottom - 4 * s), zbuf, pal, true);
		}
	}

	void NativeSurface::DrawMiniBoards(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		const float s = pal.scale;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto titleFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		auto btnFmt = CreateUiFormat(11.0f * s, true);

		for (const auto& mb : miniBoards_.Boards())
		{
			const D2D1_RECT_F full = mb.minimized
				? D2D1::RectF(mb.rect.Left(), mb.rect.Top(), mb.rect.Right(), mb.rect.Top() + kMiniBoardTitleH)
				: ToD2DRect(mb.rect);
			DrawPanelChrome(rt, full, pal.barRadius, pal);

			if (titleFmt)
			{
				wchar_t hdr[96]{};
				const std::wstring wt = WbUtf8ToWide(mb.title);
				std::swprintf(hdr, 96, L"%s  %zu/%zu", wt.c_str(), mb.activePage + 1, mb.pages.size());
				br->SetColor(pal.text);
				rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), titleFmt.Get(),
					D2D1::RectF(full.left + 10.0f, full.top, full.right - 186.0f, full.top + kMiniBoardTitleH), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}

			// Exact 26px right-to-left slots matching WbMiniBoard::HitTest.
			float slotR = full.right;
			auto nextBtn = [&](const wchar_t* lbl, bool danger, bool accent) {
				const float slotL = slotR - 26.0f;
				DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(slotL + 2.0f, full.top + 4.0f, slotR - 2.0f, full.top + kMiniBoardTitleH - 4.0f), lbl, pal, accent, danger);
				slotR = slotL;
			};
			nextBtn(L"\u00d7", true, false);
			nextBtn(L"\u2013", false, false);
			nextBtn(L"\u21b3", false, true);
			nextBtn(L"C", false, false);
			nextBtn(L"+", false, false);
			nextBtn(L">", false, false);
			nextBtn(L"<", false, false);

			if (!mb.minimized)
			{
				const D2D1_RECT_F cr = ToD2DRect(mb.CanvasRect(kMiniBoardTitleH));
				br->SetColor(WbColorToD2D(mb.bgColor));
				rt->FillRectangle(cr, br.Get());
				rt->PushAxisAlignedClip(cr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				D2D1_MATRIX_3X2_F old{};
				rt->GetTransform(&old);
				rt->SetTransform(D2D1::Matrix3x2F::Translation(cr.left, cr.top) * old);
				for (const auto& st : mb.CurrentPage().strokes) DrawStroke(rt, st, 1.0f);
				rt->SetTransform(old);
				rt->PopAxisAlignedClip();
				br->SetColor(pal.divider);
				rt->DrawLine(D2D1::Point2F(full.right - 12, full.bottom - 4), D2D1::Point2F(full.right - 4, full.bottom - 12), br.Get(), 1.5f);
			}
			if (miniBoards_.ActiveBoardId() == mb.id)
			{
				br->SetColor(pal.selectedFrame);
				rt->DrawRoundedRectangle(D2D1::RoundedRect(full, pal.barRadius, pal.barRadius), br.Get(), 1.5f);
			}
		}
	}

	void NativeSurface::DrawTimerHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!timerHudOpen_) return;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeTimerHudRect(pal);
		DrawPanelChrome(rt, r, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		if (timer_.IsAlarmTriggered())
		{
			br->SetColor(pal.danger);
			rt->DrawRoundedRectangle(D2D1::RoundedRect(r, pal.barRadius, pal.barRadius), br.Get(), 2.0f * s);
		}
		auto hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		auto numFmt = CreateUiFormat(38.0f * s, true, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
		auto btnFmt = CreateUiFormat(11.5f * s, false);

		const wchar_t* title = timer_.Mode() == WbTimerMode::Countdown ? L"\u5012\u8ba1\u65f6" : L"\u6b63\u8ba1\u65f6";
		if (hdrFmt) { br->SetColor(pal.textMuted); rt->DrawText(title, static_cast<UINT32>(std::wcslen(title)), hdrFmt.Get(), D2D1::RectF(r.left + 12 * s, r.top + 6 * s, r.right - 34 * s, r.top + 28 * s), br.Get()); }
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(r.right - 28 * s, r.top + 6 * s, r.right - 6 * s, r.top + 28 * s), L"\u00d7", pal);
		if (numFmt)
		{
			const std::wstring wt = WbUtf8ToWide(timer_.Formatted());
			br->SetColor(timer_.IsAlarmTriggered() ? pal.danger : pal.text);
			rt->DrawText(wt.c_str(), static_cast<UINT32>(wt.size()), numFmt.Get(), D2D1::RectF(r.left + 8 * s, r.top + 32 * s, r.right - 8 * s, r.bottom - 42 * s), br.Get());
		}
		const float bw = (r.right - r.left - 35 * s) / 4.0f;
		const float by = r.bottom - 36 * s;
		float bx = r.left + 10 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), timer_.IsRunning() ? L"\u6682\u505c" : L"\u5f00\u59cb", pal, false, false, !timer_.IsRunning());
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u91cd\u7f6e", pal);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"+1m", pal);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u6a21\u5f0f", pal);
	}

	void NativeSurface::DrawRollCallHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!rollCallHudOpen_) return;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeRollCallHudRect(pal);
		DrawPanelChrome(rt, r, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		auto bigFmt = CreateUiFormat(28.0f * s, true);
		auto subFmt = CreateUiFormat(11.0f * s, false);
		auto btnFmt = CreateUiFormat(11.5f * s, false);

		wchar_t hdr[64]{};
		std::swprintf(hdr, 64, L"\u968f\u673a\u70b9\u540d (%zu/%zu)", rollCall_.RemainingCount(), rollCall_.Roster().size());
		if (hdrFmt) { br->SetColor(pal.textMuted); rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(), D2D1::RectF(r.left + 12 * s, r.top + 6 * s, r.right - 34 * s, r.top + 28 * s), br.Get()); }
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(r.right - 28 * s, r.top + 6 * s, r.right - 6 * s, r.top + 28 * s), L"\u00d7", pal);

		const std::wstring current = rollCall_.RecentHistory().empty() ? std::wstring(L"\u70b9\u51fb\u62bd\u53d6") : WbUtf8ToWide(rollCall_.RecentHistory().back());
		if (bigFmt) { br->SetColor(pal.accent); rt->DrawText(current.c_str(), static_cast<UINT32>(current.size()), bigFmt.Get(), D2D1::RectF(r.left + 12 * s, r.top + 42 * s, r.right - 12 * s, r.top + 106 * s), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP); }
		if (subFmt && rollCall_.RecentHistory().size() > 1)
		{
			std::wstring recent;
			const std::size_t n = rollCall_.RecentHistory().size();
			for (std::size_t i = n > 4 ? n - 4 : 0; i + 1 < n; ++i)
			{
				if (!recent.empty()) recent += L" / ";
				recent += WbUtf8ToWide(rollCall_.RecentHistory()[i]);
			}
			br->SetColor(pal.textMuted);
			rt->DrawText(recent.c_str(), static_cast<UINT32>(recent.size()), subFmt.Get(), D2D1::RectF(r.left + 10 * s, r.top + 108 * s, r.right - 10 * s, r.top + 136 * s), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
		const float bw = (r.right - r.left - 30 * s) / 3.0f;
		const float by = r.bottom - 36 * s;
		float bx = r.left + 10 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u62bd 1 \u4eba", pal, false, false, true);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u62bd 3 \u4eba", pal, true);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u91cd\u7f6e", pal);
	}

	void NativeSurface::DrawDiceHud(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!diceHudOpen_) return;
		const float s = pal.scale;
		const D2D1_RECT_F r = ComputeDiceHudRect(pal);
		DrawPanelChrome(rt, r, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		auto subFmt = CreateUiFormat(14.0f * s, true);
		auto btnFmt = CreateUiFormat(11.5f * s, false);

		wchar_t hdr[64]{};
		if (lotFocusMode_) std::swprintf(hdr, 64, L"\u62bd\u7b7e / \u9ab0\u5b50");
		else std::swprintf(hdr, 64, L"\u9ab0\u5b50 (\u5408\u8ba1 %d)", dice_.LastSum());
		if (hdrFmt) { br->SetColor(pal.textMuted); rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(), D2D1::RectF(r.left + 12 * s, r.top + 6 * s, r.right - 34 * s, r.top + 28 * s), br.Get()); }
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(r.right - 28 * s, r.top + 6 * s, r.right - 6 * s, r.top + 28 * s), L"\u00d7", pal);

		const auto& vals = dice_.LastValues();
		const std::size_t count = (std::min)(vals.size(), static_cast<std::size_t>(6));
		const float dieSz = (count <= 3 ? 42.0f : 32.0f) * s;
		const float gap = 8.0f * s;
		float dx = (r.left + r.right) * 0.5f - (static_cast<float>(count) * dieSz + static_cast<float>(count > 0 ? count - 1 : 0) * gap) * 0.5f;
		const float dy = r.top + 48 * s;
		for (std::size_t i = 0; i < count; ++i)
		{
			const D2D1_RECT_F dr{ dx, dy, dx + dieSz, dy + dieSz };
			br->SetColor(pal.surfaceElevated);
			rt->FillRoundedRectangle(D2D1::RoundedRect(dr, 6.0f * s, 6.0f * s), br.Get());
			br->SetColor(pal.frame);
			rt->DrawRoundedRectangle(D2D1::RoundedRect(dr, 6.0f * s, 6.0f * s), br.Get(), pal.frameWidth);
			const int v = vals[i];
			const float cx = (dr.left + dr.right) * 0.5f;
			const float cy = (dr.top + dr.bottom) * 0.5f;
			const float o = dieSz * 0.25f;
			const float pr = dieSz * 0.095f;
			br->SetColor(v == 1 ? pal.danger : pal.text);
			auto pip = [&](float px, float py) { rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), pr, pr), br.Get()); };
			if (v == 1 || v == 3 || v == 5) pip(cx, cy);
			if (v >= 2) { pip(cx - o, cy - o); pip(cx + o, cy + o); }
			if (v >= 4) { pip(cx + o, cy - o); pip(cx - o, cy + o); }
			if (v == 6) { pip(cx - o, cy); pip(cx + o, cy); }
			dx += dieSz + gap;
		}
		if (!lotDraw_.LastResult().empty() && subFmt)
		{
			const std::wstring lw = WbUtf8ToWide(lotDraw_.LastResult());
			br->SetColor(pal.accent);
			rt->DrawText(lw.c_str(), static_cast<UINT32>(lw.size()), subFmt.Get(), D2D1::RectF(r.left + 12 * s, r.top + 104 * s, r.right - 12 * s, r.top + 136 * s), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
		const float bw = (r.right - r.left - 35 * s) / 4.0f;
		const float by = r.bottom - 36 * s;
		float bx = r.left + 10 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u6295\u63b7", pal, false, false, !lotFocusMode_);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"-", pal);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"+", pal);
		bx += bw + 5 * s;
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), L"\u62bd\u7b7e", pal, false, false, lotFocusMode_);
	}

	void NativeSurface::DrawPageDrawer(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (!pageDrawerOpen_) return;
		const float s = pal.scale;
		const D2D1_RECT_F dr = ComputeDrawerRect(pal);
		DrawPanelChrome(rt, dr, pal.barRadius, pal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(pal.text, &br)) || !br) return;
		auto hdrFmt = CreateUiFormat(12.5f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		auto btnFmt = CreateUiFormat(11.0f * s, false);

		wchar_t hdr[48]{};
		std::swprintf(hdr, 48, L"\u9875\u9762 (%zu)", store_.PageCount());
		if (hdrFmt) { br->SetColor(pal.text); rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(), D2D1::RectF(dr.left + 12 * s, dr.top + 8 * s, dr.right - 34 * s, dr.top + 30 * s), br.Get()); }
		DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(dr.right - 30 * s, dr.top + 8 * s, dr.right - 8 * s, dr.top + 30 * s), L"\u00d7", pal);

		const float listTop = dr.top + 40 * s;
		const float footTop = dr.bottom - 40 * s;
		rt->PushAxisAlignedClip(D2D1::RectF(dr.left + 6 * s, listTop, dr.right - 6 * s, footTop), D2D1_ANTIALIAS_MODE_ALIASED);
		const float cardH = 88 * s;
		const float gap = 10 * s;
		const auto& doc = store_.Document();
		const std::size_t activeIdx = store_.ActivePageIndex();
		for (std::size_t i = 0; i < doc.pages.size(); ++i)
		{
			const float y = listTop + static_cast<float>(i) * (cardH + gap) - pageDrawerScrollY_;
			if (y + cardH < listTop - 10.0f || y > footTop + 10.0f) continue;
			const D2D1_RECT_F card{ dr.left + 12 * s, y, dr.right - 12 * s, y + cardH };
			br->SetColor(WbColorToD2D(doc.pages[i].bgColor));
			rt->FillRoundedRectangle(D2D1::RoundedRect(card, 5 * s, 5 * s), br.Get());
			WbViewport tvp;
			const float cw = card.right - card.left;
			const float ts = (std::min)(cw / 1280.0f, cardH / 720.0f);
			tvp.zoom = ts;
			tvp.panX = card.left + cw * 0.5 - 640.0 * ts;
			tvp.panY = card.top + cardH * 0.5 - 360.0 * ts;
			RenderPageObjects(rt, doc, i, card, tvp, true);
			const bool isAct = (i == activeIdx);
			br->SetColor(isAct ? pal.accent : pal.frame);
			rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 5 * s, 5 * s), br.Get(), (isAct ? 2.2f : 1.0f) * s);
			wchar_t num[16]{};
			std::swprintf(num, 16, L"%zu", i + 1);
			DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(card.left + 4 * s, card.bottom - 20 * s, card.left + 26 * s, card.bottom - 4 * s), num, pal, isAct);
		}
		rt->PopAxisAlignedClip();

		const float bw = (dr.right - dr.left - 16 * s) / 5.0f - 2 * s;
		const float by = footTop + 6 * s;
		const std::array<const wchar_t*, 5> labels{ L"+", L"\u590d", L"\u2191", L"\u2193", L"\u5220" };
		float bx = dr.left + 8 * s;
		for (std::size_t i = 0; i < 5; ++i)
		{
			DrawUiButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + 28 * s), labels[i], pal, false, i == 4, i == 0);
			bx += bw + 2.5f * s;
		}
	}

	void NativeSurface::DrawToast(ID2D1RenderTarget* rt, const WbUi3Palette& pal)
	{
		if (toastRemainingSec_ <= 0.02 || toastText_.empty()) return;
		const float s = pal.scale;
		const float alpha = static_cast<float>(std::clamp(toastRemainingSec_, 0.0, 1.0));
		const std::wstring wt = WbUtf8ToWide(toastText_);
		const float tw = std::clamp(static_cast<float>(wt.size()) * 13.0f * s + 32.0f * s, 120.0f * s, 420.0f * s);
		const float cx = static_cast<float>(client_.cx) * 0.5f;
		const D2D1_RECT_F tr{ cx - tw * 0.5f, static_cast<float>(client_.cy) - 118.0f * s, cx + tw * 0.5f, static_cast<float>(client_.cy) - 86.0f * s };
		WbUi3Palette tpal = pal;
		tpal.surface.a *= alpha;
		tpal.frame.a *= alpha;
		tpal.shadow.a *= alpha;
		DrawPanelChrome(rt, tr, pal.barRadius, tpal);
		ComPtr<ID2D1SolidColorBrush> br;
		if (auto fmt = CreateUiFormat(12.0f * s, false); fmt && SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(pal.text.r, pal.text.g, pal.text.b, pal.text.a * alpha), &br)) && br)
		{
			rt->DrawText(wt.c_str(), static_cast<UINT32>(wt.size()), fmt.Get(), tr, br.Get());
		}
	}

	void NativeSurface::Paint(ID2D1DeviceContext* dc, SIZE client, const WbUi3ThemeSnapshot& theme)
	{
		if (!dc) return;
		client_.cx = (std::max)(static_cast<int>(client.cx), 1);
		client_.cy = (std::max)(static_cast<int>(client.cy), 1);
		theme_ = theme;
		if (!HasActiveOverlayOrTool()) return;
		EnsureFactories();

		const WbUi3Palette pal = ResolveUi3Palette(theme_);
		const D2D1_RECT_F fullRect{ 0.0f, 0.0f, static_cast<float>(client_.cx), static_cast<float>(client_.cy) };

		D2D1_MATRIX_3X2_F savedXf{};
		dc->GetTransform(&savedXf);
		dc->SetTransform(D2D1::Matrix3x2F::Identity());

		RenderPageObjects(dc, store_.Document(), store_.ActivePageIndex(), fullRect, interaction_.Viewport(), true,
			inlineEditObjectId_, inlineEditMindMapNodeId_);
		DrawSelectionAndOverlays(dc, pal);
		DrawSubjectTools(dc, pal);
		DrawCurtainOverlay(dc, pal);
		DrawSpotlightOverlay(dc, pal);
		DrawMagnifierOverlay(dc, pal);
		DrawMiniBoards(dc, pal);
		DrawContextActionBar(dc, pal);
		DrawSubStrip(dc, pal);
		DrawTimerHud(dc, pal);
		DrawRollCallHud(dc, pal);
		DrawDiceHud(dc, pal);
		DrawPageDrawer(dc, pal);
		DrawToast(dc, pal);

		dc->SetTransform(savedXf);
	}
}

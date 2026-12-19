#include "WhiteboardPro.OverlayHost.h"

#include <commdlg.h>
#include <shellapi.h>
#include <windowsx.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cwchar>
#include <cwctype>

#include "WhiteboardPro.Patterns.h"
#include "WhiteboardPro.Serialize.h"

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		using Microsoft::WRL::ComPtr;

		constexpr wchar_t kOverlayClassName[] = L"InkeysWhiteboardProOverlayClass";
		constexpr UINT_PTR kOverlayTimerId = 0x5742;
		constexpr UINT kOverlayTimerMs = 100;
		constexpr float kRow1HeightBase = 44.0f;
		constexpr float kRow2HeightBase = 38.0f;
		constexpr float kTopBarTotalBase = kRow1HeightBase + kRow2HeightBase;
		constexpr float kMiniBoardTitleH = 32.0f;

		[[nodiscard]] double NowSeconds() noexcept
		{
			using clock = std::chrono::steady_clock;
			return std::chrono::duration<double>(clock::now().time_since_epoch()).count();
		}

		[[nodiscard]] D2D1_COLOR_F ToD2D(WbColor c, float alphaMul = 1.0f) noexcept
		{
			return D2D1::ColorF(
				static_cast<float>(c.r) / 255.0f,
				static_cast<float>(c.g) / 255.0f,
				static_cast<float>(c.b) / 255.0f,
				std::clamp((static_cast<float>(c.a) / 255.0f) * alphaMul, 0.0f, 1.0f));
		}

		[[nodiscard]] bool RectContains(D2D1_RECT_F r, WbVec2 p) noexcept
		{
			return p.x >= r.left && p.x <= r.right && p.y >= r.top && p.y <= r.bottom;
		}

		[[nodiscard]] bool IsSupportedImageExt(std::wstring ext)
		{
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

		[[nodiscard]] const wchar_t* ShapeShortName(WbShapeKind k) noexcept
		{
			switch (k)
			{
			case WbShapeKind::Line: return L"\u7ebf";           // 线
			case WbShapeKind::DashedLine: return L"\u865a";     // 虚
			case WbShapeKind::Arrow: return L"\u2192";
			case WbShapeKind::DoubleArrow: return L"\u2194";
			case WbShapeKind::Rect: return L"\u77e9";           // 矩
			case WbShapeKind::RoundRect: return L"\u5706\u77e9"; // 圆矩
			case WbShapeKind::Circle: return L"\u5706";         // 圆
			case WbShapeKind::Ellipse: return L"\u692d";        // 椭
			case WbShapeKind::Triangle: return L"\u4e09";       // 三
			case WbShapeKind::RightTriangle: return L"\u76f4";  // 直
			case WbShapeKind::Diamond: return L"\u83f1";        // 菱
			case WbShapeKind::Parallelogram: return L"\u5e73";  // 平
			case WbShapeKind::Trapezoid: return L"\u68af";      // 梯
			case WbShapeKind::RegularPolygon: return L"\u591a"; // 多
			case WbShapeKind::Star5: return L"\u2605";
			case WbShapeKind::FunctionPlot: return L"f(x)";
			case WbShapeKind::SolidCube: return L"\u65b9\u4f53";    // 方体
			case WbShapeKind::SolidCylinder: return L"\u67f1";      // 柱
			case WbShapeKind::SolidCone: return L"\u9525";          // 锥
			case WbShapeKind::SolidPyramid: return L"\u68f1\u9525"; // 棱锥
			case WbShapeKind::SolidSphere: return L"\u7403";        // 球
			default: return L"\u56fe";
			}
		}

		[[nodiscard]] const std::array<WbColor, 6>& ThemePresetColors() noexcept
		{
			// Matches Inkeys UI::WhiteboardVisual::ThemeColors order.
			static const std::array<WbColor, 6> kThemes{
				WbColor::FromRgbHex(0x123B32),
				WbColor::FromRgbHex(0x172A46),
				WbColor::FromRgbHex(0x000000),
				WbColor::FromRgbHex(0xFFFFFF),
				WbColor::FromRgbHex(0xE5E7EB),
				WbColor::FromRgbHex(0xF5F1E6)
			};
			return kThemes;
		}
	}

	OverlayHost::OverlayHost()
	{
		SeedDefaultClassroomData();
		lastTickSec_ = NowSeconds();
	}

	OverlayHost::~OverlayHost()
	{
		Close();
	}

	OverlayHost& OverlayHost::Instance()
	{
		static OverlayHost s_instance;
		return s_instance;
	}

	bool OverlayHost::CreateGlobal(HWND ownerHwnd)
	{
		return Instance().Create(ownerHwnd);
	}

	void OverlayHost::ShowGlobal(HWND ownerHwnd)
	{
		OverlayHost& host = Instance();
		if (ownerHwnd) host.SetParentOwner(ownerHwnd);
		if (!host.hwnd_) host.Create(ownerHwnd);
		host.Show();
	}

	void OverlayHost::ToggleGlobal(HWND ownerHwnd)
	{
		OverlayHost& host = Instance();
		if (ownerHwnd) host.SetParentOwner(ownerHwnd);
		if (!host.hwnd_)
		{
			if (!host.Create(ownerHwnd)) return;
			host.Show();
			return;
		}
		host.Toggle();
	}

	void OverlayHost::CloseGlobal()
	{
		Instance().Close();
	}

	void OverlayHost::SeedDefaultClassroomData()
	{
		rollCall_.SetRosterFromText(
			"\u5f20\u4e09\n\u674e\u56db\n\u738b\u4e94\n\u8d75\u516d\n\u9648\u4e03\n\u6768\u516b\n\u9ec4\u4e5d\n\u5468\u5341");
		lotDraw_.SetOptionsFromText(
			"\u7b2c 1 \u7ec4\n\u7b2c 2 \u7ec4\n\u7b2c 3 \u7ec4\n\u7b2c 4 \u7ec4\n\u5168\u73ed\u9f50\u8bfb\n\u4e0a\u53f0\u6f14\u793a");
		timer_.SetCountdown(300.0);
		if (auto* pg = store_.ActivePage())
		{
			pg->bgColor = WbColor::FromRgbHex(0xF5F1E6);
			pg->pattern = WbExtendedPattern::Blank;
			activeColor_ = WbColor::FromRgbHex(0x1E293B);
		}
	}

	bool OverlayHost::Create(HWND ownerHwnd)
	{
		if (hwnd_ && IsWindow(hwnd_)) return true;
		if (ownerHwnd) ownerHwnd_ = ownerHwnd;

		const HRESULT coHr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
		if (SUCCEEDED(coHr)) comInitialized_ = true;

		if (!renderer_.EnsureFactories())
		{
			ShowToast("Direct2D initialization failed", 3.0);
			return false;
		}

		HINSTANCE hInst = GetModuleHandleW(nullptr);
		if (!classRegistered_)
		{
			WNDCLASSEXW wc{};
			wc.cbSize = sizeof(wc);
			wc.style = CS_DBLCLKS | CS_HREDRAW | CS_VREDRAW;
			wc.lpfnWndProc = &OverlayHost::WindowProc;
			wc.hInstance = hInst;
			wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
			wc.hbrBackground = nullptr;
			wc.lpszClassName = kOverlayClassName;
			if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
			{
				return false;
			}
			classRegistered_ = true;
		}

		hwnd_ = CreateWindowExW(
			WS_EX_TOPMOST | WS_EX_ACCEPTFILES,
			kOverlayClassName,
			L"Inkeys WhiteboardPro",
			WS_POPUP | WS_CLIPCHILDREN,
			0, 0, 1280, 720,
			ownerHwnd_, nullptr, hInst, this);
		if (!hwnd_) return false;

		DragAcceptFiles(hwnd_, TRUE);
		UpdateDpiScale();
		ResizeToCurrentMonitor();
		timerId_ = SetTimer(hwnd_, kOverlayTimerId, kOverlayTimerMs, nullptr);
		lastTickSec_ = NowSeconds();
		return true;
	}

	void OverlayHost::Show()
	{
		if (!hwnd_ && !Create(ownerHwnd_)) return;
		ResizeToCurrentMonitor();
		ShowWindow(hwnd_, SW_SHOW);
		SetForegroundWindow(hwnd_);
		UpdateWindow(hwnd_);
		isOpen_ = true;
		RequestRepaint();
	}

	void OverlayHost::Hide()
	{
		CommitInlineEdit(false);
		if (hwnd_ && IsWindow(hwnd_))
		{
			ShowWindow(hwnd_, SW_HIDE);
		}
		isOpen_ = false;
	}

	void OverlayHost::Toggle()
	{
		if (IsOpen()) Hide();
		else Show();
	}

	void OverlayHost::Close()
	{
		CommitInlineEdit(true);
		if (timerId_ && hwnd_ && IsWindow(hwnd_))
		{
			KillTimer(hwnd_, timerId_);
			timerId_ = 0;
		}
		if (inlineEditFont_)
		{
			DeleteObject(inlineEditFont_);
			inlineEditFont_ = nullptr;
		}
		DiscardRenderTarget();
		renderer_.ReleaseResources();
		if (hwnd_ && IsWindow(hwnd_))
		{
			DestroyWindow(hwnd_);
		}
		hwnd_ = nullptr;
		isOpen_ = false;
		if (comInitialized_)
		{
			CoUninitialize();
			comInitialized_ = false;
		}
	}

	bool OverlayHost::IsOpen() const noexcept
	{
		return isOpen_ && hwnd_ && IsWindow(hwnd_) && IsWindowVisible(hwnd_);
	}

	void OverlayHost::SetThemeCallback(WbThemeCallback callback)
	{
		themeCallback_ = std::move(callback);
	}

	void OverlayHost::SetTheme(WbColor bgColor, WbExtendedPattern pattern)
	{
		const std::size_t idx = store_.ActivePageIndex();
		store_.SetPageStyle(idx, bgColor, pattern, WbColor::FromRgba(0, 0, 0, 0));
		if (!bgColor.IsLight() && !activeColor_.IsLight())
		{
			activeColor_ = WbColor::White();
		}
		else if (bgColor.IsLight() && activeColor_ == WbColor::White())
		{
			activeColor_ = WbColor::FromRgbHex(0x1E293B);
		}
		if (themeCallback_) themeCallback_(bgColor, pattern);
		RequestRepaint();
	}

	void OverlayHost::UpdateDpiScale()
	{
		if (!hwnd_) return;
		using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
		static GetDpiForWindowFn s_getDpi = []() noexcept -> GetDpiForWindowFn {
			if (HMODULE user32 = GetModuleHandleW(L"user32.dll"))
			{
				return reinterpret_cast<GetDpiForWindowFn>(
					reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
			}
			return nullptr;
		}();
		UINT dpi = 0;
		if (s_getDpi)
		{
			dpi = s_getDpi(hwnd_);
		}
		if (dpi == 0)
		{
			if (HDC hdc = GetDC(hwnd_))
			{
				dpi = static_cast<UINT>(GetDeviceCaps(hdc, LOGPIXELSX));
				ReleaseDC(hwnd_, hdc);
			}
		}
		dpiScale_ = dpi > 0 ? (static_cast<float>(dpi) / 96.0f) : 1.0f;
	}

	void OverlayHost::ResizeToCurrentMonitor()
	{
		if (!hwnd_) return;
		HWND ref = ownerHwnd_ && IsWindow(ownerHwnd_) ? ownerHwnd_ : hwnd_;
		HMONITOR mon = MonitorFromWindow(ref, MONITOR_DEFAULTTOPRIMARY);
		MONITORINFO mi{};
		mi.cbSize = sizeof(mi);
		if (GetMonitorInfoW(mon, &mi))
		{
			const int w = mi.rcMonitor.right - mi.rcMonitor.left;
			const int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
			SetWindowPos(hwnd_, HWND_TOPMOST, mi.rcMonitor.left, mi.rcMonitor.top, w, h, SWP_NOACTIVATE);
			clientW_ = (std::max)(w, 1);
			clientH_ = (std::max)(h, 1);
			UpdateDpiScale();
			if (hwndRt_)
			{
				hwndRt_->Resize(D2D1::SizeU(static_cast<UINT32>(clientW_), static_cast<UINT32>(clientH_)));
			}
		}
	}

	bool OverlayHost::EnsureRenderTarget()
	{
		if (hwndRt_) return true;
		if (!hwnd_ || !renderer_.EnsureFactories()) return false;

		RECT rc{};
		GetClientRect(hwnd_, &rc);
		clientW_ = (std::max)(static_cast<int>(rc.right - rc.left), 1);
		clientH_ = (std::max)(static_cast<int>(rc.bottom - rc.top), 1);

		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
			96.0f, 96.0f);
		const D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
			hwnd_,
			D2D1::SizeU(static_cast<UINT32>(clientW_), static_cast<UINT32>(clientH_)),
			D2D1_PRESENT_OPTIONS_NONE);

		HRESULT hr = renderer_.D2DFactory()->CreateHwndRenderTarget(&props, &hwndProps, &hwndRt_);
		if (FAILED(hr) || !hwndRt_)
		{
			// Explicit WARP/software fallback.
			props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
			hr = renderer_.D2DFactory()->CreateHwndRenderTarget(&props, &hwndProps, &hwndRt_);
			if (FAILED(hr) || !hwndRt_) return false;
		}
		return true;
	}

	void OverlayHost::DiscardRenderTarget() noexcept
	{
		renderer_.InvalidateDeviceResources();
		hwndRt_.Reset();
	}

	void OverlayHost::RequestRepaint() const noexcept
	{
		if (hwnd_ && IsWindow(hwnd_))
		{
			InvalidateRect(hwnd_, nullptr, FALSE);
		}
	}

	void OverlayHost::ShowToast(std::string utf8Msg, double durationSec)
	{
		toastText_ = std::move(utf8Msg);
		toastRemainingSec_ = (std::max)(durationSec, 0.5);
		RequestRepaint();
	}

	D2D1_RECT_F OverlayHost::GetClientRectDip() const noexcept
	{
		return D2D1::RectF(0.0f, 0.0f, static_cast<float>(clientW_), static_cast<float>(clientH_));
	}

	D2D1_RECT_F OverlayHost::GetCanvasRect() const noexcept
	{
		const float topH = kTopBarTotalBase * (std::max)(dpiScale_, 0.75f);
		return D2D1::RectF(0.0f, topH, static_cast<float>(clientW_), static_cast<float>(clientH_));
	}

	std::vector<OverlayHost::ToolbarButton> OverlayHost::BuildToolbarButtons() const
	{
		std::vector<ToolbarButton> btns;
		const float s = (std::max)(dpiScale_, 0.75f);
		const float r1H = kRow1HeightBase * s;
		const float r2H = kRow2HeightBase * s;
		const float pad = 4.0f * s;
		const float gap = 3.0f * s;

		// Row 1: main tool strip.
		float x = 8.0f * s;
		auto add1 = [&](ToolbarCmd cmd, const wchar_t* label, float w, bool active = false, bool danger = false) {
			const float bw = w * s;
			btns.push_back({ cmd, D2D1::RectF(x, pad + 2.0f * s, x + bw, r1H - pad), label, active, danger, 0, {} });
			x += bw + gap;
		};

		const WbToolMode t = interaction_.Tool();
		add1(ToolbarCmd::ToolSelect, L"\u9009\u62e9", 44, t == WbToolMode::Select);         // 选择
		add1(ToolbarCmd::ToolLasso, L"\u5957\u7d22", 44, t == WbToolMode::Lasso);           // 套索
		add1(ToolbarCmd::ToolPan, L"\u6f2b\u6e38", 44, t == WbToolMode::Pan);               // 漫游
		x += 4.0f * s;
		add1(ToolbarCmd::ToolPen, L"\u753b\u7b14", 44, t == WbToolMode::Pen && !smartPenActive_); // 画笔
		add1(ToolbarCmd::ToolHighlighter, L"\u8367\u5149", 44, t == WbToolMode::Highlighter); // 荧光
		add1(ToolbarCmd::ToolBrush, L"\u6bdb\u7b14", 44, t == WbToolMode::Brush);           // 毛笔
		add1(ToolbarCmd::ToolSmartPen, L"\u667a\u80fd", 44, smartPenActive_);               // 智能
		add1(ToolbarCmd::ToolEraser, L"\u6a61\u76ae", 44, IsEraserTool(t));                 // 橡皮
		add1(ToolbarCmd::ToolMask, L"\u8499\u5c42", 44, IsMaskTool(t));                     // 蒙层
		x += 4.0f * s;
		add1(ToolbarCmd::ToolShape, L"\u56fe\u5f62", 44, t == WbToolMode::Shape);           // 图形
		add1(ToolbarCmd::ToolText, L"\u6587\u672c", 44, t == WbToolMode::Text);             // 文本
		add1(ToolbarCmd::ToolSticky, L"\u4fbf\u7b7e", 44, t == WbToolMode::StickyNote);     // 便签
		add1(ToolbarCmd::ToolMindMap, L"\u5bfc\u56fe", 44, t == WbToolMode::MindMap);       // 导图
		add1(ToolbarCmd::InsertImage, L"\u56fe\u7247", 44, false);                          // 图片
		x += 4.0f * s;
		add1(ToolbarCmd::ToggleSubjectBar, L"\u5b66\u79d1", 44, subBarMode_ == SubBarMode::SubjectTools); // 学科
		add1(ToolbarCmd::ToggleClassroomBar, L"\u8bfe\u5802", 44, subBarMode_ == SubBarMode::Classroom);  // 课堂
		add1(ToolbarCmd::ToggleBgBar, L"\u80cc\u666f", 44, subBarMode_ == SubBarMode::Background);        // 背景
		add1(ToolbarCmd::ToggleDrawer, L"\u9875\u9762", 44, pageDrawerOpen_);               // 页面

		// Right-aligned file / undo / close cluster on Row 1.
		float rx = static_cast<float>(clientW_) - 8.0f * s;
		auto addRight1 = [&](ToolbarCmd cmd, const wchar_t* label, float w, bool danger = false) {
			const float bw = w * s;
			rx -= bw;
			btns.push_back({ cmd, D2D1::RectF(rx, pad + 2.0f * s, rx + bw, r1H - pad), label, false, danger, 0, {} });
			rx -= gap;
		};
		addRight1(ToolbarCmd::CloseOverlay, L"\u5173\u95ed", 46, true);  // 关闭
		addRight1(ToolbarCmd::ExportFile, L"\u5bfc\u51fa", 44);          // 导出
		addRight1(ToolbarCmd::SaveFile, L"\u4fdd\u5b58", 44);            // 保存
		addRight1(ToolbarCmd::OpenFile, L"\u6253\u5f00", 44);            // 打开
		addRight1(ToolbarCmd::FitAll, L"\u9002\u5e94", 44);              // 适应
		addRight1(ToolbarCmd::Redo, L"\u91cd\u505a", 42);                // 重做
		addRight1(ToolbarCmd::Undo, L"\u64a4\u9500", 42);                // 撤销

		// Row 2: contextual sub-bar.
		float x2 = 10.0f * s;
		const float y2t = r1H + 4.0f * s;
		const float y2b = r1H + r2H - 4.0f * s;
		auto add2 = [&](ToolbarCmd cmd, const wchar_t* label, float w, bool active = false,
			int payload = 0, WbColor sw = {}, bool danger = false) {
			const float bw = w * s;
			btns.push_back({ cmd, D2D1::RectF(x2, y2t, x2 + bw, y2b), label, active, danger, payload, sw });
			x2 += bw + gap;
		};

		switch (subBarMode_)
		{
		case SubBarMode::Stroke:
		{
			static const std::array<WbColor, 8> kInkColors{
				WbColor::FromRgbHex(0x1E293B), WbColor::White(), WbColor::Red(),
				WbColor::Blue(), WbColor::Green(), WbColor::Orange(),
				WbColor::Purple(), WbColor::Yellow()
			};
			for (std::size_t i = 0; i < kInkColors.size(); ++i)
			{
				add2(ToolbarCmd::ColorSwatch, L"", 26, activeColor_ == kInkColors[i],
					static_cast<int>(i), kInkColors[i]);
			}
			x2 += 8.0f * s;
			static const std::array<float, 4> kWidths{ 2.0f, 4.0f, 7.0f, 12.0f };
			static const std::array<const wchar_t*, 4> kWLabels{ L"2px", L"4px", L"7px", L"12px" };
			for (std::size_t i = 0; i < kWidths.size(); ++i)
			{
				add2(ToolbarCmd::StrokeWidth, kWLabels[i], 40, std::fabs(activeStrokeWidth_ - kWidths[i]) < 0.25f,
					static_cast<int>(kWidths[i]));
			}
			x2 += 8.0f * s;
			add2(ToolbarCmd::ZoomOut, L"-", 28);
			wchar_t zbuf[16]{};
			std::swprintf(zbuf, 16, L"%.0f%%", interaction_.Viewport().zoom * 100.0f);
			add2(ToolbarCmd::ZoomReset, zbuf, 54);
			add2(ToolbarCmd::ZoomIn, L"+", 28);
			add2(ToolbarCmd::ClearPage, L"\u6e05\u7a7a\u672c\u9875", 66, false, 0, {}, true); // 清空本页
			break;
		}
		case SubBarMode::Eraser:
			add2(ToolbarCmd::EraserModePoint, L"\u70b9\u64e6", 58, eraserMode_ == WbToolMode::EraserPoint);
			add2(ToolbarCmd::EraserModeArea, L"\u6846\u64e6", 58, eraserMode_ == WbToolMode::EraserArea);
			add2(ToolbarCmd::EraserModeStroke, L"\u6574\u7b14\u64e6", 68, eraserMode_ == WbToolMode::EraserStroke);
			add2(ToolbarCmd::ClearPage, L"\u6e05\u7a7a\u672c\u9875", 68, false, 0, {}, true);
			break;
		case SubBarMode::Mask:
			add2(ToolbarCmd::MaskModeRect, L"\u6846\u9009\u8499\u5c42", 74, maskMode_ == WbToolMode::MaskRect);
			add2(ToolbarCmd::MaskModeBrush, L"\u522e\u5f00\u7b14", 66, maskMode_ == WbToolMode::MaskBrush);
			add2(ToolbarCmd::MaskRevealAll, L"\u5168\u90e8\u63ed\u5f00", 74);
			break;
		case SubBarMode::Shape:
		{
			static const std::array<WbShapeKind, 21> kShapes{
				WbShapeKind::Line, WbShapeKind::DashedLine, WbShapeKind::Arrow, WbShapeKind::DoubleArrow,
				WbShapeKind::Rect, WbShapeKind::RoundRect, WbShapeKind::Circle, WbShapeKind::Ellipse,
				WbShapeKind::Triangle, WbShapeKind::RightTriangle, WbShapeKind::Diamond,
				WbShapeKind::Parallelogram, WbShapeKind::Trapezoid, WbShapeKind::RegularPolygon,
				WbShapeKind::Star5, WbShapeKind::FunctionPlot,
				WbShapeKind::SolidCube, WbShapeKind::SolidCylinder, WbShapeKind::SolidCone,
				WbShapeKind::SolidPyramid, WbShapeKind::SolidSphere
			};
			for (WbShapeKind sk : kShapes)
			{
				const float w = (sk == WbShapeKind::FunctionPlot || sk == WbShapeKind::RoundRect ||
					sk == WbShapeKind::SolidCube || sk == WbShapeKind::SolidPyramid) ? 42.0f : 32.0f;
				add2(ToolbarCmd::ShapeKindSelect, ShapeShortName(sk), w, activeShapeKind_ == sk,
					static_cast<int>(sk));
			}
			break;
		}
		case SubBarMode::Background:
		{
			const auto& themes = ThemePresetColors();
			for (std::size_t i = 0; i < themes.size(); ++i)
			{
				const bool cur = store_.ActivePage() && store_.ActivePage()->bgColor == themes[i];
				add2(ToolbarCmd::ThemeBgSelect, L"", 26, cur, static_cast<int>(i), themes[i]);
			}
			x2 += 8.0f * s;
			for (int i = 0; i < 11; ++i)
			{
				const auto p = static_cast<WbExtendedPattern>(i);
				const bool cur = store_.ActivePage() && store_.ActivePage()->pattern == p;
				const float w = (i >= 4 && i != 8) ? 58.0f : 44.0f;
				add2(ToolbarCmd::PatternSelect, PatternDisplayName(p), w, cur, i);
			}
			break;
		}
		case SubBarMode::SubjectTools:
			add2(ToolbarCmd::ToolRuler, L"\u76f4\u5c3a", 54, ruler_.visible);
			add2(ToolbarCmd::ToolSetSquare, L"\u4e09\u89d2\u5c3a", 62, setSquare_.visible);
			add2(ToolbarCmd::ToolSetSquareToggle, setSquare_.kind == WbSetSquareKind::Deg45_45_90 ? L"45\u00b0" : L"30/60\u00b0", 54);
			add2(ToolbarCmd::ToolProtractor, L"\u91cf\u89d2\u5668", 62, protractor_.visible);
			add2(ToolbarCmd::ToolCompass, L"\u5706\u89c4", 54, compass_.visible);
			add2(ToolbarCmd::CompassStampCircle, L"\u753b\u5706", 54);
			break;
		case SubBarMode::Classroom:
			add2(ToolbarCmd::ClassroomCurtain, L"\u5e55\u5e03", 52, curtain_.active);
			add2(ToolbarCmd::CurtainPeek, L"\u900f\u89c6", 50, curtain_.peekMode);
			add2(ToolbarCmd::CurtainReset, L"\u91cd\u7f6e\u5e55", 58);
			add2(ToolbarCmd::ClassroomSpotlight, L"\u805a\u5149\u706f", 62, spotlight_.active);
			add2(ToolbarCmd::SpotlightShape, spotlight_.shape == WbSpotlightShape::Circle ? L"\u5706\u5f62" : L"\u77e9\u5f62", 50);
			add2(ToolbarCmd::ClassroomMagnifier, L"\u653e\u5927\u955c", 62, magnifier_.active);
			add2(ToolbarCmd::MagnifierShape, magnifier_.shape == WbMagnifierShape::Circle ? L"\u5706\u955c" : L"\u65b9\u955c", 50);
			add2(ToolbarCmd::AddMiniBoard, L"+\u5c0f\u9ed1\u677f", 72);
			add2(ToolbarCmd::ToggleTimerHud, L"\u8ba1\u65f6\u5668", 62, timerHudOpen_);
			add2(ToolbarCmd::ToggleRollCallHud, L"\u70b9\u540d", 52, rollCallHudOpen_);
			add2(ToolbarCmd::ToggleDiceHud, L"\u9ab0\u5b50/\u62bd\u7b7e", 78, diceHudOpen_);
			break;
		}
		return btns;
	}

	void OverlayHost::DrawToolbar(ID2D1RenderTarget* rt)
	{
		if (!rt || !renderer_.DWriteFactory()) return;
		const float s = (std::max)(dpiScale_, 0.75f);
		const float r1H = kRow1HeightBase * s;
		const float totalH = kTopBarTotalBase * s;

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.09f, 0.12f, 0.17f, 0.98f), &br)) || !br) return;

		rt->FillRectangle(D2D1::RectF(0, 0, static_cast<float>(clientW_), r1H), br.Get());
		br->SetColor(D2D1::ColorF(0.13f, 0.16f, 0.22f, 0.97f));
		rt->FillRectangle(D2D1::RectF(0, r1H, static_cast<float>(clientW_), totalH), br.Get());
		br->SetColor(D2D1::ColorF(1, 1, 1, 0.12f));
		rt->DrawLine(D2D1::Point2F(0, r1H), D2D1::Point2F(static_cast<float>(clientW_), r1H), br.Get(), 1.0f);
		rt->DrawLine(D2D1::Point2F(0, totalH), D2D1::Point2F(static_cast<float>(clientW_), totalH), br.Get(), 1.2f);

		ComPtr<IDWriteTextFormat> fmt;
		renderer_.DWriteFactory()->CreateTextFormat(
			L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
			DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
			11.5f * s, L"zh-CN", &fmt);
		if (fmt)
		{
			fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
			fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
		}

		const auto btns = BuildToolbarButtons();
		for (const auto& b : btns)
		{
			if (b.cmd == ToolbarCmd::ColorSwatch || b.cmd == ToolbarCmd::ThemeBgSelect)
			{
				br->SetColor(ToD2D(b.swatchColor));
				rt->FillRoundedRectangle(D2D1::RoundedRect(b.rect, 5.0f * s, 5.0f * s), br.Get());
				br->SetColor(b.active
					? D2D1::ColorF(0.24f, 0.62f, 1.0f, 1.0f)
					: D2D1::ColorF(1, 1, 1, 0.35f));
				rt->DrawRoundedRectangle(D2D1::RoundedRect(b.rect, 5.0f * s, 5.0f * s), br.Get(), (b.active ? 2.4f : 1.0f) * s);
				continue;
			}

			D2D1_COLOR_F bg = D2D1::ColorF(1, 1, 1, 0.08f);
			D2D1_COLOR_F fg = D2D1::ColorF(0.93f, 0.96f, 0.99f, 1.0f);
			if (b.active) bg = D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f);
			else if (b.danger)
			{
				bg = D2D1::ColorF(0.84f, 0.22f, 0.22f, 0.42f);
				fg = D2D1::ColorF(1.0f, 0.86f, 0.86f, 1.0f);
			}
			br->SetColor(bg);
			rt->FillRoundedRectangle(D2D1::RoundedRect(b.rect, 6.0f * s, 6.0f * s), br.Get());
			if (fmt && !b.label.empty())
			{
				br->SetColor(fg);
				rt->DrawText(b.label.c_str(), static_cast<UINT32>(b.label.size()), fmt.Get(), b.rect, br.Get(),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}
	}

	void OverlayHost::Render()
	{
		if (!EnsureRenderTarget()) return;

		WbOverlayState state;
		state.store = &store_;
		state.interaction = &interaction_;
		state.liveStroke = (dragTarget_ == ActiveDragTarget::DrawingStroke) ? &liveStroke_ : nullptr;
		state.hasLiveShapePreview = hasLiveShape_;
		state.liveShape = liveShape_;
		state.liveShapeBounds = liveShapeBounds_;
		state.hasLiveMaskRectPreview = hasLiveMaskRect_;
		state.liveMaskRect = liveMaskRect_;
		state.ruler = &ruler_;
		state.setSquare = &setSquare_;
		state.protractor = &protractor_;
		state.compass = &compass_;
		state.curtain = &curtain_;
		state.spotlight = &spotlight_;
		state.magnifier = &magnifier_;
		state.miniBoards = &miniBoards_;
		state.timer = &timer_;
		state.timerHudOpen = timerHudOpen_;
		state.timerHudPos = timerHudPos_;
		state.rollCall = &rollCall_;
		state.rollCallHudOpen = rollCallHudOpen_;
		state.rollCallHudPos = rollCallHudPos_;
		state.dice = &dice_;
		state.lotDraw = &lotDraw_;
		state.diceHudOpen = diceHudOpen_;
		state.diceHudPos = diceHudPos_;
		state.pageDrawerOpen = pageDrawerOpen_;
		state.pageDrawerOnLeft = pageDrawerOnLeft_;
		state.pageDrawerScrollY = pageDrawerScrollY_;
		state.inlineEditObjectId = inlineEditObjectId_;
		state.inlineEditMindMapNodeId = inlineEditMindMapNodeId_;
		state.toastText = toastText_;
		state.toastAlpha = static_cast<float>(std::clamp(toastRemainingSec_, 0.0, 1.0));

		hwndRt_->BeginDraw();
		hwndRt_->SetTransform(D2D1::Matrix3x2F::Identity());
		renderer_.RenderFrame(hwndRt_.Get(), GetClientRectDip(), GetCanvasRect(), dpiScale_, state);
		DrawToolbar(hwndRt_.Get());
		const HRESULT hr = hwndRt_->EndDraw();
		if (hr == D2DERR_RECREATE_TARGET)
		{
			DiscardRenderTarget();
		}
	}

	void OverlayHost::ExecuteToolbarCommand(const ToolbarButton& btn)
	{
		CommitInlineEdit(false);
		switch (btn.cmd)
		{
		case ToolbarCmd::ToolSelect:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Select);
			subBarMode_ = SubBarMode::Stroke;
			break;
		case ToolbarCmd::ToolLasso:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Lasso);
			break;
		case ToolbarCmd::ToolPan:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Pan);
			break;
		case ToolbarCmd::ToolPen:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Pen);
			subBarMode_ = SubBarMode::Stroke;
			break;
		case ToolbarCmd::ToolHighlighter:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Highlighter);
			subBarMode_ = SubBarMode::Stroke;
			break;
		case ToolbarCmd::ToolBrush:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Brush);
			subBarMode_ = SubBarMode::Stroke;
			break;
		case ToolbarCmd::ToolSmartPen:
			smartPenActive_ = true;
			interaction_.SetTool(WbToolMode::Pen);
			subBarMode_ = SubBarMode::Stroke;
			ShowToast("\u667a\u80fd\u7b14\u5df2\u5f00\u542f", 1.5);
			break;
		case ToolbarCmd::ToolEraser:
			smartPenActive_ = false;
			interaction_.SetTool(eraserMode_);
			subBarMode_ = SubBarMode::Eraser;
			break;
		case ToolbarCmd::ToolMask:
			smartPenActive_ = false;
			interaction_.SetTool(maskMode_);
			subBarMode_ = SubBarMode::Mask;
			break;
		case ToolbarCmd::ToolShape:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Shape);
			subBarMode_ = SubBarMode::Shape;
			break;
		case ToolbarCmd::ToolText:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::Text);
			break;
		case ToolbarCmd::ToolSticky:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::StickyNote);
			break;
		case ToolbarCmd::ToolMindMap:
			smartPenActive_ = false;
			interaction_.SetTool(WbToolMode::MindMap);
			break;
		case ToolbarCmd::InsertImage:
			InsertImageDialog();
			break;
		case ToolbarCmd::ToggleSubjectBar:
			subBarMode_ = (subBarMode_ == SubBarMode::SubjectTools) ? SubBarMode::Stroke : SubBarMode::SubjectTools;
			break;
		case ToolbarCmd::ToggleClassroomBar:
			subBarMode_ = (subBarMode_ == SubBarMode::Classroom) ? SubBarMode::Stroke : SubBarMode::Classroom;
			break;
		case ToolbarCmd::ToggleBgBar:
			subBarMode_ = (subBarMode_ == SubBarMode::Background) ? SubBarMode::Stroke : SubBarMode::Background;
			break;
		case ToolbarCmd::ToggleDrawer:
			pageDrawerOpen_ = !pageDrawerOpen_;
			break;
		case ToolbarCmd::FitAll:
		{
			const D2D1_RECT_F cr = GetCanvasRect();
			interaction_.FitAll(store_, cr.right - cr.left, cr.bottom - cr.top, 48.0f * dpiScale_);
			break;
		}
		case ToolbarCmd::Undo:
			if (store_.Undo())
			{
				interaction_.PruneMissingSelection(store_);
				ShowToast("\u5df2\u64a4\u9500", 1.0);
			}
			break;
		case ToolbarCmd::Redo:
			if (store_.Redo())
			{
				interaction_.PruneMissingSelection(store_);
				ShowToast("\u5df2\u91cd\u505a", 1.0);
			}
			break;
		case ToolbarCmd::OpenFile:
			OpenDocumentDialog();
			break;
		case ToolbarCmd::SaveFile:
			SaveDocumentDialog(false);
			break;
		case ToolbarCmd::ExportFile:
			ExportDialog(WbExportFormat::Pdf);
			break;
		case ToolbarCmd::CloseOverlay:
			Hide();
			break;
		case ToolbarCmd::ColorSwatch:
			activeColor_ = btn.swatchColor;
			break;
		case ToolbarCmd::StrokeWidth:
			activeStrokeWidth_ = static_cast<float>(btn.payload);
			break;
		case ToolbarCmd::EraserModePoint:
			eraserMode_ = WbToolMode::EraserPoint;
			interaction_.SetTool(eraserMode_);
			break;
		case ToolbarCmd::EraserModeArea:
			eraserMode_ = WbToolMode::EraserArea;
			interaction_.SetTool(eraserMode_);
			break;
		case ToolbarCmd::EraserModeStroke:
			eraserMode_ = WbToolMode::EraserStroke;
			interaction_.SetTool(eraserMode_);
			break;
		case ToolbarCmd::MaskModeRect:
			maskMode_ = WbToolMode::MaskRect;
			interaction_.SetTool(maskMode_);
			break;
		case ToolbarCmd::MaskModeBrush:
			maskMode_ = WbToolMode::MaskBrush;
			interaction_.SetTool(maskMode_);
			break;
		case ToolbarCmd::MaskRevealAll:
			if (auto* pg = store_.ActivePage())
			{
				store_.BeginTransaction("Reveal Masks");
				for (auto& obj : pg->objects)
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
			break;
		case ToolbarCmd::ShapeKindSelect:
			activeShapeKind_ = static_cast<WbShapeKind>(btn.payload);
			interaction_.SetTool(WbToolMode::Shape);
			break;
		case ToolbarCmd::ThemeBgSelect:
			if (const auto* pg = store_.ActivePage())
			{
				SetTheme(btn.swatchColor, pg->pattern);
			}
			break;
		case ToolbarCmd::PatternSelect:
			if (const auto* pg = store_.ActivePage())
			{
				SetTheme(pg->bgColor, static_cast<WbExtendedPattern>(btn.payload));
			}
			break;
		case ToolbarCmd::ToolRuler:
			ruler_.visible = !ruler_.visible;
			break;
		case ToolbarCmd::ToolSetSquare:
			setSquare_.visible = !setSquare_.visible;
			break;
		case ToolbarCmd::ToolSetSquareToggle:
			setSquare_.ToggleKind();
			setSquare_.visible = true;
			break;
		case ToolbarCmd::ToolProtractor:
			protractor_.visible = !protractor_.visible;
			break;
		case ToolbarCmd::ToolCompass:
			compass_.visible = !compass_.visible;
			break;
		case ToolbarCmd::CompassStampCircle:
		{
			if (!compass_.visible) compass_.visible = true;
			WbObject obj;
			obj.kind = WbObjectKind::StrokeGroup;
			obj.name = "Compass Circle";
			WbStrokeData st;
			st.style = WbPenStyle::Ballpoint;
			st.color = activeColor_;
			st.baseWidth = activeStrokeWidth_;
			const auto pts = compass_.GenerateFullCircle(96);
			for (const auto& p : pts) st.points.push_back({ p.x, p.y, 1.0f, 0.0f });
			obj.localBounds = { compass_.pivot.x - compass_.radiusPx, compass_.pivot.y - compass_.radiusPx,
				compass_.radiusPx * 2.0f, compass_.radiusPx * 2.0f };
			obj.strokes.push_back(std::move(st));
			store_.AddObject(std::move(obj), true);
			ShowToast("\u5df2\u7ed8\u5236\u5706\u5468", 1.2);
			break;
		}
		case ToolbarCmd::ClassroomCurtain:
			if (!curtain_.active) { curtain_.Reset(); curtain_.active = true; }
			else curtain_.active = false;
			break;
		case ToolbarCmd::CurtainPeek:
			curtain_.TogglePeek();
			break;
		case ToolbarCmd::CurtainReset:
			curtain_.Reset();
			break;
		case ToolbarCmd::ClassroomSpotlight:
			spotlight_.active = !spotlight_.active;
			if (spotlight_.active)
			{
				const D2D1_RECT_F cr = GetCanvasRect();
				spotlight_.center = { (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f };
			}
			break;
		case ToolbarCmd::SpotlightShape:
			spotlight_.ToggleShape();
			spotlight_.active = true;
			break;
		case ToolbarCmd::ClassroomMagnifier:
			magnifier_.active = !magnifier_.active;
			if (magnifier_.active)
			{
				const D2D1_RECT_F cr = GetCanvasRect();
				magnifier_.center = { (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f };
			}
			break;
		case ToolbarCmd::MagnifierShape:
			magnifier_.ToggleShape();
			magnifier_.active = true;
			break;
		case ToolbarCmd::AddMiniBoard:
		{
			const float offset = static_cast<float>(miniBoards_.Boards().size() % 5) * 28.0f;
			WbMiniBoard& mb = miniBoards_.AddBoard("Mini Board",
				{ 140.0f + offset, 150.0f + offset, 440.0f, 300.0f }, WbColor::DarkBoard());
			activeMiniBoardId_ = mb.id;
			break;
		}
		case ToolbarCmd::ToggleTimerHud:
			timerHudOpen_ = !timerHudOpen_;
			break;
		case ToolbarCmd::ToggleRollCallHud:
			rollCallHudOpen_ = !rollCallHudOpen_;
			break;
		case ToolbarCmd::ToggleDiceHud:
			diceHudOpen_ = !diceHudOpen_;
			break;
		case ToolbarCmd::ZoomOut:
		{
			const D2D1_RECT_F cr = GetCanvasRect();
			interaction_.Viewport().ZoomBy({ (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f }, 0.8f);
			break;
		}
		case ToolbarCmd::ZoomIn:
		{
			const D2D1_RECT_F cr = GetCanvasRect();
			interaction_.Viewport().ZoomBy({ (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f }, 1.25f);
			break;
		}
		case ToolbarCmd::ZoomReset:
			interaction_.ResetViewport100(true);
			break;
		case ToolbarCmd::ClearPage:
			store_.ClearActivePage(true);
			interaction_.ClearSelection();
			break;
		case ToolbarCmd::None:
		default:
			break;
		}
		RequestRepaint();
	}

	void OverlayHost::ExecuteContextAction(WbContextAction action)
	{
		switch (action)
		{
		case WbContextAction::Clone:
			interaction_.DuplicateSelection(store_);
			break;
		case WbContextAction::ToggleInfiniteClone:
			interaction_.ToggleSelectionInfiniteClone(store_);
			break;
		case WbContextAction::GroupToggle:
			if (interaction_.SelectionIsGrouped(store_)) interaction_.UngroupSelection(store_);
			else interaction_.GroupSelection(store_);
			break;
		case WbContextAction::LockToggle:
			interaction_.SetSelectionLocked(store_, !interaction_.SelectionContainsLocked(store_));
			break;
		case WbContextAction::BringFront:
			interaction_.SetSelectionZOrder(store_, WbZOrderOp::BringToFront);
			break;
		case WbContextAction::SendBack:
			interaction_.SetSelectionZOrder(store_, WbZOrderOp::SendToBack);
			break;
		case WbContextAction::AlignLeft:
			interaction_.AlignSelection(store_, WbAlignOp::Left);
			break;
		case WbContextAction::AlignCenterX:
			interaction_.AlignSelection(store_, WbAlignOp::CenterX);
			break;
		case WbContextAction::AddMask:
		{
			const WbRect wb = interaction_.GetSelectionWorldBounds(store_);
			if (!wb.Empty())
			{
				WbObject m;
				m.kind = WbObjectKind::Mask;
				m.name = "Scratch Mask";
				m.localBounds = wb.Expand(8.0f);
				WbScratchMask::InitMask(m.mask, m.localBounds, 64, 36,
					WbColor::FromRgbHex(0x5B6472), "\u522e\u5f00\u67e5\u770b");
				const WbId mid = store_.AddObject(std::move(m), true);
				interaction_.SelectSingle(mid, &store_);
			}
			break;
		}
		case WbContextAction::Delete:
			interaction_.DeleteSelection(store_);
			break;
		case WbContextAction::None:
		default:
			break;
		}
		RequestRepaint();
	}

	void OverlayHost::ExecuteDrawerAction(const WbDrawerHit& hit)
	{
		switch (hit.action)
		{
		case WbDrawerAction::ToggleDrawer:
			pageDrawerOpen_ = true;
			break;
		case WbDrawerAction::CloseDrawer:
			pageDrawerOpen_ = false;
			break;
		case WbDrawerAction::SelectPage:
			if (const auto* cur = store_.ActivePage())
			{
				(void)cur;
				store_.SetPageViewport(store_.ActivePageIndex(),
					interaction_.Viewport().panX, interaction_.Viewport().panY, interaction_.Viewport().zoom);
			}
			store_.SetActivePageIndex(hit.pageIndex);
			if (const auto* np = store_.ActivePage())
			{
				interaction_.Viewport().LoadFromPage(*np);
			}
			interaction_.ClearSelection();
			break;
		case WbDrawerAction::AddPage:
		{
			WbColor bg = WbColor::FromRgbHex(0xF5F1E6);
			WbExtendedPattern pat = WbExtendedPattern::Blank;
			if (const auto* cur = store_.ActivePage()) { bg = cur->bgColor; pat = cur->pattern; }
			store_.AddPage({}, bg, pat, true);
			interaction_.ClearSelection();
			break;
		}
		case WbDrawerAction::DuplicatePage:
			store_.DuplicatePage(store_.ActivePageIndex(), true);
			interaction_.ClearSelection();
			break;
		case WbDrawerAction::MoveUp:
			if (store_.ActivePageIndex() > 0)
			{
				store_.MovePage(store_.ActivePageIndex(), store_.ActivePageIndex() - 1);
			}
			break;
		case WbDrawerAction::MoveDown:
			if (store_.ActivePageIndex() + 1 < store_.PageCount())
			{
				store_.MovePage(store_.ActivePageIndex(), store_.ActivePageIndex() + 1);
			}
			break;
		case WbDrawerAction::DeletePage:
			if (store_.PageCount() > 1)
			{
				store_.DeletePage(store_.ActivePageIndex());
				interaction_.ClearSelection();
			}
			break;
		case WbDrawerAction::None:
		default:
			break;
		}
		RequestRepaint();
	}

	WbVec2 OverlayHost::SnapPointToActiveStraightedge(WbVec2 worldPt) const noexcept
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

	void OverlayHost::ApplyEraserAt(WbVec2 worldPt, bool beginStroke)
	{
		auto* pg = store_.ActivePage();
		if (!pg) return;
		if (beginStroke && !eraserTransactionOpen_)
		{
			store_.BeginTransaction("Erase");
			eraserTransactionOpen_ = true;
		}

		const float radius = (eraserMode_ == WbToolMode::EraserArea ? 44.0f : 18.0f) / (std::max)(interaction_.Viewport().zoom, 0.2f);

		if (eraserMode_ == WbToolMode::EraserStroke)
		{
			const WbHitResult hit = HitTestPage(*pg, worldPt, interaction_.Viewport().zoom);
			if (hit.Hit() && !hit.hitLocked)
			{
				store_.RemoveObject(hit.objectId, false);
				interaction_.RemoveFromSelection(hit.objectId, &store_);
			}
			return;
		}

		// Point / Area eraser splits or trims stroke polylines.
		std::vector<WbId> removeIds;
		std::vector<WbObject> updated;
		for (const auto& obj : pg->objects)
		{
			if (obj.locked || obj.hidden) continue;
			if (obj.kind != WbObjectKind::StrokeGroup)
			{
				if (eraserMode_ == WbToolMode::EraserArea && obj.WorldBounds().Expand(radius).Contains(worldPt))
				{
					removeIds.push_back(obj.id);
				}
				continue;
			}
			const WbVec2 localPt = obj.transform.InverseTransformPoint(worldPt);
			const float localR = radius / (std::max)(std::fabs(obj.transform.scaleX), 0.1f);
			bool changed = false;
			std::vector<WbStrokeData> newStrokes;
			for (const auto& s : obj.strokes)
			{
				std::vector<WbStrokePoint> seg;
				for (const auto& p : s.points)
				{
					const float dx = p.x - localPt.x;
					const float dy = p.y - localPt.y;
					if (dx * dx + dy * dy <= localR * localR)
					{
						changed = true;
						if (seg.size() >= 2)
						{
							WbStrokeData ns = s;
							ns.points = std::move(seg);
							newStrokes.push_back(std::move(ns));
						}
						seg.clear();
					}
					else
					{
						seg.push_back(p);
					}
				}
				if (!seg.empty())
				{
					if (changed)
					{
						if (seg.size() >= 2)
						{
							WbStrokeData ns = s;
							ns.points = std::move(seg);
							newStrokes.push_back(std::move(ns));
						}
					}
					else
					{
						newStrokes.push_back(s);
					}
				}
			}
			if (changed)
			{
				if (newStrokes.empty()) removeIds.push_back(obj.id);
				else
				{
					WbObject copy = obj;
					copy.strokes = std::move(newStrokes);
					updated.push_back(std::move(copy));
				}
			}
		}
		if (!updated.empty()) store_.ReplaceObjects(updated, false);
		if (!removeIds.empty()) store_.RemoveObjects(removeIds, false);
	}

	void OverlayHost::ApplyMaskBrushAt(WbVec2 worldPt)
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

	void OverlayHost::StartInlineEdit(WbId objectId, WbId mindMapNodeId)
	{
		CommitInlineEdit(false);
		const WbObject* obj = store_.GetObjectOnActivePage(objectId);
		if (!obj || obj->locked) return;

		std::wstring initialText;
		WbRect targetWorldRect;
		float fontSize = 20.0f;

		if (obj->kind == WbObjectKind::Text || obj->kind == WbObjectKind::StickyNote)
		{
			initialText = Utf8ToWide(obj->text.text);
			targetWorldRect = obj->WorldBounds();
			fontSize = obj->text.style.fontSize;
		}
		else if (obj->kind == WbObjectKind::MindMap && mindMapNodeId != kWbInvalidId)
		{
			const WbMindMapNode* node = WbMindMapEngine::FindNode(const_cast<WbMindMapData&>(obj->mindMap), mindMapNodeId);
			if (!node) return;
			initialText = Utf8ToWide(node->text);
			const WbVec2 tl = obj->transform.TransformPoint({ node->rect.Left(), node->rect.Top() });
			const WbVec2 br = obj->transform.TransformPoint({ node->rect.Right(), node->rect.Bottom() });
			targetWorldRect = WbRect::FromLTRB(tl.x, tl.y, br.x, br.y);
			fontSize = 15.0f;
		}
		else
		{
			return;
		}

		inlineEditObjectId_ = objectId;
		inlineEditMindMapNodeId_ = mindMapNodeId;

		const WbRect sr = interaction_.Viewport().WorldRectToScreen(targetWorldRect);
		const int ex = static_cast<int>(std::lround(sr.Left()));
		const int ey = static_cast<int>(std::lround(sr.Top()));
		const int ew = (std::max)(static_cast<int>(std::lround(sr.width)), 120);
		const int eh = (std::max)(static_cast<int>(std::lround(sr.height)), 38);

		const DWORD style = WS_CHILD | WS_VISIBLE | WS_BORDER | ES_MULTILINE | ES_AUTOVSCROLL |
			(mindMapNodeId != kWbInvalidId ? ES_CENTER : ES_LEFT);
		inlineEditHwnd_ = CreateWindowExW(
			0, L"EDIT", initialText.c_str(), style,
			ex, ey, ew, eh, hwnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
		if (!inlineEditHwnd_)
		{
			inlineEditObjectId_ = kWbInvalidId;
			inlineEditMindMapNodeId_ = kWbInvalidId;
			return;
		}

		SetWindowLongPtrW(inlineEditHwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
		origEditProc_ = reinterpret_cast<WNDPROC>(SetWindowLongPtrW(
			inlineEditHwnd_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&OverlayHost::InlineEditSubclassProc)));

		if (inlineEditFont_) DeleteObject(inlineEditFont_);
		const int pxH = -std::clamp(static_cast<int>(std::lround(fontSize * interaction_.Viewport().zoom)), 12, 96);
		inlineEditFont_ = CreateFontW(pxH, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
			DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
			CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
		if (inlineEditFont_) SendMessageW(inlineEditHwnd_, WM_SETFONT, reinterpret_cast<WPARAM>(inlineEditFont_), TRUE);

		SendMessageW(inlineEditHwnd_, EM_SETSEL, 0, -1);
		SetFocus(inlineEditHwnd_);
		RequestRepaint();
	}

	void OverlayHost::CommitInlineEdit(bool cancel)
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
			const std::string utf8 = WideToUtf8(wbuf);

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

		if (origEditProc_ && IsWindow(edit))
		{
			SetWindowLongPtrW(edit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(origEditProc_));
		}
		origEditProc_ = nullptr;
		if (IsWindow(edit)) DestroyWindow(edit);
		if (hwnd_ && IsWindow(hwnd_)) SetFocus(hwnd_);
		committingEdit_ = false;
		RequestRepaint();
	}

	void OverlayHost::RepositionInlineEdit()
	{
		if (!inlineEditHwnd_ || inlineEditObjectId_ == kWbInvalidId) return;
		const WbObject* obj = store_.GetObjectOnActivePage(inlineEditObjectId_);
		if (!obj) return;
		WbRect target = obj->WorldBounds();
		if (obj->kind == WbObjectKind::MindMap && inlineEditMindMapNodeId_ != kWbInvalidId)
		{
			const WbMindMapNode* node = WbMindMapEngine::FindNode(const_cast<WbMindMapData&>(obj->mindMap), inlineEditMindMapNodeId_);
			if (!node) return;
			const WbVec2 tl = obj->transform.TransformPoint({ node->rect.Left(), node->rect.Top() });
			const WbVec2 br = obj->transform.TransformPoint({ node->rect.Right(), node->rect.Bottom() });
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

	void OverlayHost::OnPointerDown(WbVec2 screenPt, bool rightButton, bool middleButton, double timeSec)
	{
		if (hwnd_) SetCapture(hwnd_);
		dragStartScreen_ = screenPt;
		dragLastScreen_ = screenPt;
		dragStartWorld_ = interaction_.Viewport().ScreenToWorld(screenPt);

		// 1. Toolbar hit test.
		if (!middleButton && !rightButton)
		{
			for (const auto& btn : BuildToolbarButtons())
			{
				if (RectContains(btn.rect, screenPt))
				{
					ExecuteToolbarCommand(btn);
					dragTarget_ = ActiveDragTarget::None;
					return;
				}
			}
		}

		if (inlineEditHwnd_) CommitInlineEdit(false);

		const D2D1_RECT_F canvasRect = GetCanvasRect();
		WbOverlayState ovState;
		ovState.store = &store_;
		ovState.interaction = &interaction_;
		ovState.pageDrawerOpen = pageDrawerOpen_;
		ovState.pageDrawerOnLeft = pageDrawerOnLeft_;
		ovState.pageDrawerScrollY = pageDrawerScrollY_;

		// 2. Page drawer.
		if (!middleButton && !rightButton)
		{
			const WbDrawerHit dh = WbRenderer::HitTestPageDrawer(ovState, canvasRect, screenPt, dpiScale_);
			if (dh.action != WbDrawerAction::None)
			{
				ExecuteDrawerAction(dh);
				return;
			}
		}

		// 3. Floating classroom HUDs.
		if (timerHudOpen_)
		{
			const WbHudButton hb = WbRenderer::HitTestTimerHud(timerHudPos_, screenPt, dpiScale_);
			if (hb != WbHudButton::None)
			{
				if (hb == WbHudButton::Close) timerHudOpen_ = false;
				else if (hb == WbHudButton::HeaderDrag) dragTarget_ = ActiveDragTarget::TimerHudDrag;
				else if (hb == WbHudButton::TimerToggle) timer_.ToggleStartPause();
				else if (hb == WbHudButton::TimerReset) timer_.Reset();
				else if (hb == WbHudButton::TimerAddMinute) timer_.SetCountdown(timer_.RemainingSeconds() + 60.0);
				else if (hb == WbHudButton::TimerToggleMode)
				{
					if (timer_.Mode() == WbTimerMode::Countdown) timer_.SetStopwatch();
					else timer_.SetCountdown(300.0);
				}
				RequestRepaint();
				return;
			}
		}
		if (rollCallHudOpen_)
		{
			const WbHudButton hb = WbRenderer::HitTestRollCallHud(rollCallHudPos_, screenPt, dpiScale_);
			if (hb != WbHudButton::None)
			{
				if (hb == WbHudButton::Close) rollCallHudOpen_ = false;
				else if (hb == WbHudButton::HeaderDrag) dragTarget_ = ActiveDragTarget::RollCallHudDrag;
				else if (hb == WbHudButton::RollDraw1) rollCall_.Draw(1);
				else if (hb == WbHudButton::RollDraw3) rollCall_.Draw(3);
				else if (hb == WbHudButton::RollReset) rollCall_.ResetPool();
				RequestRepaint();
				return;
			}
		}
		if (diceHudOpen_)
		{
			const WbHudButton hb = WbRenderer::HitTestDiceHud(diceHudPos_, screenPt, dpiScale_);
			if (hb != WbHudButton::None)
			{
				if (hb == WbHudButton::Close) diceHudOpen_ = false;
				else if (hb == WbHudButton::HeaderDrag) dragTarget_ = ActiveDragTarget::DiceHudDrag;
				else if (hb == WbHudButton::DiceRoll) dice_.Roll();
				else if (hb == WbHudButton::DiceMinus) dice_.SetDiceCount(dice_.DiceCount() - 1);
				else if (hb == WbHudButton::DicePlus) dice_.SetDiceCount(dice_.DiceCount() + 1);
				else if (hb == WbHudButton::LotDraw) lotDraw_.DrawOne();
				RequestRepaint();
				return;
			}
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
			if (!mb) return;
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
				const WbVec2 wpos = interaction_.Viewport().ScreenToWorld(
					{ mb->rect.Left() + 20.0f, mb->rect.Top() + 20.0f });
				WbObject stamped = mb->ExportStampObject(store_.AllocateId(), wpos, mb->rect.width, kMiniBoardTitleH);
				store_.AddObject(std::move(stamped), true);
				ShowToast("\u5df2\u8d34\u56de\u4e3b\u753b\u5e03", 1.5);
				break;
			}
			case WbMiniBoardHit::TitleBar:
				dragTarget_ = ActiveDragTarget::MiniBoardDrag;
				break;
			case WbMiniBoardHit::ResizeSE:
				dragTarget_ = ActiveDragTarget::MiniBoardResize;
				break;
			case WbMiniBoardHit::Canvas:
			{
				dragTarget_ = ActiveDragTarget::MiniBoardDraw;
				const WbRect cr = mb->CanvasRect(kMiniBoardTitleH);
				liveStroke_ = {};
				liveStroke_.style = WbPenStyle::Ballpoint;
				liveStroke_.color = mb->penColor;
				liveStroke_.baseWidth = mb->penWidth;
				liveStroke_.points.push_back({ screenPt.x - cr.Left(), screenPt.y - cr.Top(), 1.0f, static_cast<float>(timeSec) });
				mb->AddStroke(liveStroke_);
				break;
			}
			case WbMiniBoardHit::None:
			default:
				break;
			}
			RequestRepaint();
			return;
		}

		// 5. Floating selection context action bar.
		if (!middleButton && !rightButton && interaction_.HasSelection())
		{
			const WbContextAction ca = WbRenderer::HitTestContextBar(ovState, canvasRect, screenPt, dpiScale_);
			if (ca != WbContextAction::None)
			{
				ExecuteContextAction(ca);
				return;
			}
		}

		// 6. Curtain / Spotlight / Magnifier drags.
		if (curtain_.active)
		{
			const WbRect cr{ canvasRect.left, canvasRect.top,
				canvasRect.right - canvasRect.left, canvasRect.bottom - canvasRect.top };
			const WbCurtainEdge edge = curtain_.HitTestEdge(cr, screenPt, 20.0f * dpiScale_);
			if (edge != WbCurtainEdge::None)
			{
				activeCurtainEdge_ = edge;
				dragTarget_ = ActiveDragTarget::CurtainEdge;
				return;
			}
		}
		if (spotlight_.active)
		{
			const WbSpotlightHit sh = spotlight_.HitTest(screenPt, 18.0f * dpiScale_);
			if (sh != WbSpotlightHit::None)
			{
				activeSpotlightHit_ = sh;
				dragTarget_ = (sh == WbSpotlightHit::Move) ? ActiveDragTarget::SpotlightMove : ActiveDragTarget::SpotlightResize;
				return;
			}
		}
		if (magnifier_.active && magnifier_.ContainsPoint(screenPt))
		{
			dragTarget_ = ActiveDragTarget::MagnifierMove;
			return;
		}

		const WbToolMode tool = interaction_.Tool();
		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(screenPt);

		// 7. Subject tools hit-test (when not actively drawing with a pen along straightedge).
		if (!IsDrawingTool(tool))
		{
			if (compass_.visible)
			{
				const float hr = 20.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
				if (compass_.HitTestStylus(worldPt, hr)) { dragTarget_ = ActiveDragTarget::CompassStylus; return; }
				if (compass_.HitTestPivot(worldPt, hr)) { dragTarget_ = ActiveDragTarget::CompassPivot; return; }
			}
			if (protractor_.visible)
			{
				const float hr = 20.0f / (std::max)(interaction_.Viewport().zoom, 0.25f);
				if (WbVec2::Distance(worldPt, protractor_.RayEndpointA()) <= hr) { dragTarget_ = ActiveDragTarget::ProtractorRayA; return; }
				if (WbVec2::Distance(worldPt, protractor_.RayEndpointB()) <= hr) { dragTarget_ = ActiveDragTarget::ProtractorRayB; return; }
				if (protractor_.ContainsPoint(worldPt)) { dragTarget_ = ActiveDragTarget::ProtractorMove; return; }
			}
			if (setSquare_.visible && setSquare_.ContainsPoint(worldPt))
			{
				dragTarget_ = ActiveDragTarget::SetSquareMove;
				return;
			}
			if (ruler_.visible && ruler_.ContainsPoint(worldPt))
			{
				dragTarget_ = ActiveDragTarget::RulerMove;
				return;
			}
		}

		// 8. Active canvas tool.
		if (middleButton || interaction_.IsSpacePanActive())
		{
			dragTarget_ = ActiveDragTarget::Interaction;
			WbPointerInput pi{ screenPt, timeSec, {}, !rightButton, middleButton };
			interaction_.OnPointerDown(store_, pi);
			return;
		}

		if (IsDrawingTool(tool))
		{
			dragTarget_ = ActiveDragTarget::DrawingStroke;
			const WbVec2 snapped = SnapPointToActiveStraightedge(worldPt);
			liveStroke_ = {};
			liveStroke_.color = activeColor_;
			liveStroke_.baseWidth = tool == WbToolMode::Highlighter ? (std::max)(activeStrokeWidth_ * 3.5f, 16.0f) : activeStrokeWidth_;
			liveStroke_.opacity = 1.0f;
			liveStroke_.smoothed = true;
			if (tool == WbToolMode::Highlighter) liveStroke_.style = WbPenStyle::Highlighter;
			else if (tool == WbToolMode::Brush) liveStroke_.style = WbPenStyle::Brush;
			else liveStroke_.style = smartPenActive_ ? WbPenStyle::SmartPen : WbPenStyle::Ballpoint;
			liveStroke_.points.push_back({ snapped.x, snapped.y, 1.0f, 0.0f });
			RequestRepaint();
			return;
		}

		if (IsEraserTool(tool))
		{
			dragTarget_ = ActiveDragTarget::Erasing;
			ApplyEraserAt(worldPt, true);
			RequestRepaint();
			return;
		}

		if (tool == WbToolMode::MaskBrush)
		{
			dragTarget_ = ActiveDragTarget::MaskBrushing;
			ApplyMaskBrushAt(worldPt);
			RequestRepaint();
			return;
		}

		if (tool == WbToolMode::MaskRect)
		{
			dragTarget_ = ActiveDragTarget::DrawingMaskRect;
			hasLiveMaskRect_ = true;
			liveMaskRect_ = { worldPt.x, worldPt.y, 0.0f, 0.0f };
			RequestRepaint();
			return;
		}

		if (tool == WbToolMode::Shape)
		{
			dragTarget_ = ActiveDragTarget::DrawingShape;
			hasLiveShape_ = true;
			liveShape_ = {};
			liveShape_.kind = activeShapeKind_;
			liveShape_.strokeColor = activeColor_;
			liveShape_.strokeWidth = (std::max)(activeStrokeWidth_, 2.0f);
			liveShape_.fillColor = activeShapeKind_ == WbShapeKind::FunctionPlot
				? WbColor::FromRgba(255, 255, 255, 220)
				: WbColor::Transparent();
			if (activeShapeKind_ == WbShapeKind::FunctionPlot)
			{
				liveShape_.functionKind = WbFunctionKind::Sine;
				liveShape_.fnA = 2.0f;
				liveShape_.fnB = 1.0f;
				liveShape_.auxiliaryFlags =
					static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowAxes) |
					static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowGrid) |
					static_cast<std::uint32_t>(WbShapeAuxiliaryFlag::ShowLabels);
			}
			liveShapeBounds_ = { worldPt.x, worldPt.y, 0.0f, 0.0f };
			RequestRepaint();
			return;
		}

		if (tool == WbToolMode::Text || tool == WbToolMode::StickyNote)
		{
			WbObject obj;
			obj.kind = (tool == WbToolMode::StickyNote) ? WbObjectKind::StickyNote : WbObjectKind::Text;
			obj.transform.tx = worldPt.x;
			obj.transform.ty = worldPt.y;
			obj.localBounds = (tool == WbToolMode::StickyNote)
				? WbRect{ 0.0f, 0.0f, 220.0f, 180.0f }
				: WbRect{ 0.0f, 0.0f, 260.0f, 56.0f };
			obj.text.style.fontSize = 22.0f;
			obj.text.style.textColor = (tool == WbToolMode::StickyNote) ? WbColor::FromRgbHex(0x1E293B) : activeColor_;
			if (tool == WbToolMode::StickyNote) obj.text.style.bgColor = WbColor::StickyYellow();
			obj.text.text = (tool == WbToolMode::StickyNote) ? "\u4fbf\u7b7e\u5185\u5bb9" : "";
			const WbId nid = store_.AddObject(std::move(obj), true);
			interaction_.SelectSingle(nid, &store_);
			interaction_.SetTool(WbToolMode::Select);
			StartInlineEdit(nid);
			return;
		}

		if (tool == WbToolMode::MindMap)
		{
			WbObject obj;
			obj.kind = WbObjectKind::MindMap;
			obj.transform.tx = worldPt.x;
			obj.transform.ty = worldPt.y;
			WbMindMapEngine::InitDefaultMap(obj.mindMap, "\u4e2d\u5fc3\u4e3b\u9898", 1);
			WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 1");
			WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 2");
			WbMindMapEngine::AddChild(obj.mindMap, 1, "\u5206\u652f 3");
			const auto res = WbMindMapEngine::ComputeLayout(obj.mindMap, { 0.0f, 0.0f });
			obj.localBounds = res.boundingBox;
			const WbId nid = store_.AddObject(std::move(obj), true);
			interaction_.SelectSingle(nid, &store_);
			interaction_.SetTool(WbToolMode::Select);
			RequestRepaint();
			return;
		}

		// Default: forward to WbInteractionController (Select / Lasso / Pan).
		dragTarget_ = ActiveDragTarget::Interaction;
		WbPointerInput pi;
		pi.screenPos = screenPt;
		pi.timeSec = timeSec;
		pi.mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
		pi.mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		pi.mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
		pi.primaryButton = !rightButton;
		pi.middleButton = middleButton;
		const WbInteractionEvent ev = interaction_.OnPointerDown(store_, pi);
		if (ev.kind == WbInteractionEventKind::RequestInlineEdit)
		{
			dragTarget_ = ActiveDragTarget::None;
			StartInlineEdit(ev.objectId, ev.mindMapNodeId);
		}
		RequestRepaint();
	}

	void OverlayHost::OnPointerMove(WbVec2 screenPt, double timeSec)
	{
		const WbVec2 deltaScreen = screenPt - dragLastScreen_;
		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(screenPt);
		const WbVec2 prevWorld = interaction_.Viewport().ScreenToWorld(dragLastScreen_);
		const WbVec2 deltaWorld = worldPt - prevWorld;
		dragLastScreen_ = screenPt;

		if (dragTarget_ == ActiveDragTarget::None) return;

		switch (dragTarget_)
		{
		case ActiveDragTarget::TimerHudDrag:
			timerHudPos_ += deltaScreen;
			break;
		case ActiveDragTarget::RollCallHudDrag:
			rollCallHudPos_ += deltaScreen;
			break;
		case ActiveDragTarget::DiceHudDrag:
			diceHudPos_ += deltaScreen;
			break;
		case ActiveDragTarget::MiniBoardDrag:
			if (auto* mb = miniBoards_.FindBoard(activeMiniBoardId_)) mb->MoveBy(deltaScreen);
			break;
		case ActiveDragTarget::MiniBoardResize:
			if (auto* mb = miniBoards_.FindBoard(activeMiniBoardId_))
			{
				mb->ResizeTo(mb->rect.width + deltaScreen.x, mb->rect.height + deltaScreen.y);
			}
			break;
		case ActiveDragTarget::MiniBoardDraw:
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
		case ActiveDragTarget::CurtainEdge:
		{
			const D2D1_RECT_F cr = GetCanvasRect();
			const float w = (std::max)(cr.right - cr.left, 1.0f);
			const float h = (std::max)(cr.bottom - cr.top, 1.0f);
			float norm = 0.0f;
			if (activeCurtainEdge_ == WbCurtainEdge::Top) norm = deltaScreen.y / h;
			else if (activeCurtainEdge_ == WbCurtainEdge::Bottom) norm = -deltaScreen.y / h;
			else if (activeCurtainEdge_ == WbCurtainEdge::Left) norm = deltaScreen.x / w;
			else if (activeCurtainEdge_ == WbCurtainEdge::Right) norm = -deltaScreen.x / w;
			curtain_.DragEdgeByNormalized(activeCurtainEdge_, norm);
			break;
		}
		case ActiveDragTarget::SpotlightMove:
			spotlight_.MoveTo(spotlight_.center + deltaScreen);
			break;
		case ActiveDragTarget::SpotlightResize:
			spotlight_.ApplyDrag(activeSpotlightHit_, deltaScreen);
			break;
		case ActiveDragTarget::MagnifierMove:
			magnifier_.MoveBy(deltaScreen);
			break;
		case ActiveDragTarget::RulerMove:
			ruler_.MoveBy(deltaWorld);
			break;
		case ActiveDragTarget::SetSquareMove:
			setSquare_.MoveBy(deltaWorld);
			break;
		case ActiveDragTarget::ProtractorMove:
			protractor_.MoveBy(deltaWorld);
			break;
		case ActiveDragTarget::ProtractorRayA:
			protractor_.SetRayAToWorldPoint(worldPt);
			break;
		case ActiveDragTarget::ProtractorRayB:
			protractor_.SetRayBToWorldPoint(worldPt);
			break;
		case ActiveDragTarget::CompassPivot:
			compass_.MoveBy(deltaWorld);
			break;
		case ActiveDragTarget::CompassStylus:
			compass_.SetStylusFromPoint(worldPt);
			break;
		case ActiveDragTarget::DrawingStroke:
		{
			const WbVec2 snapped = SnapPointToActiveStraightedge(worldPt);
			liveStroke_.points.push_back({ snapped.x, snapped.y, 1.0f, static_cast<float>(timeSec) });
			break;
		}
		case ActiveDragTarget::DrawingShape:
			liveShapeBounds_ = { dragStartWorld_.x, dragStartWorld_.y,
				worldPt.x - dragStartWorld_.x, worldPt.y - dragStartWorld_.y };
			break;
		case ActiveDragTarget::DrawingMaskRect:
			liveMaskRect_ = WbRect::FromLTRB(dragStartWorld_.x, dragStartWorld_.y, worldPt.x, worldPt.y);
			break;
		case ActiveDragTarget::Erasing:
			ApplyEraserAt(worldPt, false);
			break;
		case ActiveDragTarget::MaskBrushing:
			ApplyMaskBrushAt(worldPt);
			break;
		case ActiveDragTarget::Interaction:
		{
			WbPointerInput pi;
			pi.screenPos = screenPt;
			pi.timeSec = timeSec;
			pi.mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
			pi.mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			pi.mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
			interaction_.OnPointerMove(store_, pi);
			if (inlineEditHwnd_) RepositionInlineEdit();
			break;
		}
		case ActiveDragTarget::None:
		default:
			break;
		}
		RequestRepaint();
	}

	void OverlayHost::OnPointerUp(WbVec2 screenPt, double timeSec)
	{
		if (GetCapture() == hwnd_) ReleaseCapture();
		const WbVec2 worldPt = interaction_.Viewport().ScreenToWorld(screenPt);

		switch (dragTarget_)
		{
		case ActiveDragTarget::DrawingStroke:
		{
			if (!liveStroke_.points.empty())
			{
				bool converted = false;
				if (smartPenActive_ && liveStroke_.points.size() >= 4)
				{
					const WbRecognizedShape rec = RecognizeSmartStroke(liveStroke_);
					if (rec.kind != WbRecognizedShapeKind::None)
					{
						WbObject sh;
						sh.kind = WbObjectKind::Shape;
						sh.name = "Smart Shape";
						sh.shape = rec.suggestedShape;
						sh.localBounds = rec.localBounds;
						if (rec.kind == WbRecognizedShapeKind::Line || rec.kind == WbRecognizedShapeKind::Arrow)
						{
							sh.localBounds = { rec.startPoint.x, rec.startPoint.y,
								rec.endPoint.x - rec.startPoint.x, rec.endPoint.y - rec.startPoint.y };
						}
						store_.AddObject(std::move(sh), true);
						converted = true;
						ShowToast("\u667a\u80fd\u8bc6\u522b\u5df2\u89c4\u6574", 1.2);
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
		case ActiveDragTarget::DrawingShape:
		{
			if (hasLiveShape_)
			{
				const bool isLine = liveShape_.kind == WbShapeKind::Line ||
					liveShape_.kind == WbShapeKind::DashedLine ||
					liveShape_.kind == WbShapeKind::Arrow ||
					liveShape_.kind == WbShapeKind::DoubleArrow;
				const float span = std::hypot(liveShapeBounds_.width, liveShapeBounds_.height);
				if (span >= 8.0f)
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
		}
		case ActiveDragTarget::DrawingMaskRect:
		{
			if (hasLiveMaskRect_ && liveMaskRect_.width >= 16.0f && liveMaskRect_.height >= 16.0f)
			{
				WbObject m;
				m.kind = WbObjectKind::Mask;
				m.name = "Scratch Mask";
				m.localBounds = liveMaskRect_.Normalized();
				WbScratchMask::InitMask(m.mask, m.localBounds, 64, 36,
					WbColor::FromRgbHex(0x5B6472), "\u522e\u5f00\u67e5\u770b");
				store_.AddObject(std::move(m), true);
			}
			hasLiveMaskRect_ = false;
			break;
		}
		case ActiveDragTarget::Erasing:
			if (eraserTransactionOpen_)
			{
				store_.CommitTransaction();
				eraserTransactionOpen_ = false;
			}
			break;
		case ActiveDragTarget::MaskBrushing:
			if (maskTransactionOpen_)
			{
				store_.CommitTransaction();
				maskTransactionOpen_ = false;
			}
			break;
		case ActiveDragTarget::Interaction:
		{
			WbPointerInput pi;
			pi.screenPos = screenPt;
			pi.timeSec = timeSec;
			pi.mods.shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
			pi.mods.ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			pi.mods.alt = (GetKeyState(VK_MENU) & 0x8000) != 0;
			interaction_.OnPointerUp(store_, pi);
			break;
		}
		default:
			break;
		}
		(void)worldPt;
		dragTarget_ = ActiveDragTarget::None;
		RequestRepaint();
	}

	void OverlayHost::OnMouseWheel(WbVec2 screenPt, int wheelDelta)
	{
		const float steps = static_cast<float>(wheelDelta) / static_cast<float>(WHEEL_DELTA);
		const D2D1_RECT_F cr = GetCanvasRect();

		// Scroll page drawer when hovered.
		if (pageDrawerOpen_)
		{
			const D2D1_RECT_F dr = WbRenderer::ComputeDrawerRect(cr, pageDrawerOnLeft_, true, dpiScale_);
			if (RectContains(dr, screenPt))
			{
				const float maxScroll = (std::max)(0.0f, static_cast<float>(store_.PageCount()) * 102.0f * dpiScale_ - 320.0f * dpiScale_);
				pageDrawerScrollY_ = std::clamp(pageDrawerScrollY_ - steps * 64.0f * dpiScale_, 0.0f, maxScroll);
				RequestRepaint();
				return;
			}
		}

		if (magnifier_.active && magnifier_.ContainsPoint(screenPt))
		{
			magnifier_.AdjustZoomByWheel(steps);
			RequestRepaint();
			return;
		}
		if (spotlight_.active && spotlight_.IsPointInsideAperture(screenPt))
		{
			spotlight_.SetDimOpacity(spotlight_.dimOpacity + steps * 0.05f);
			RequestRepaint();
			return;
		}

		const WbVec2 wp = interaction_.Viewport().ScreenToWorld(screenPt);
		if (ruler_.visible && ruler_.ContainsPoint(wp))
		{
			ruler_.RotateAroundCenter(steps * 0.0872665f); // 5 deg
			RequestRepaint();
			return;
		}
		if (setSquare_.visible && setSquare_.ContainsPoint(wp))
		{
			setSquare_.RotateAroundCenter(steps * 0.0872665f);
			RequestRepaint();
			return;
		}
		if (protractor_.visible && protractor_.ContainsPoint(wp))
		{
			protractor_.RotateBy(steps * 0.0872665f);
			RequestRepaint();
			return;
		}

		// Zoom canvas at cursor anchor.
		interaction_.Viewport().ZoomBy(screenPt, steps > 0 ? 1.12f : (1.0f / 1.12f));
		if (inlineEditHwnd_) RepositionInlineEdit();
		RequestRepaint();
	}

	void OverlayHost::OnKeyDown(WPARAM vk)
	{
		if (inlineEditHwnd_) return;
		const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
		const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;

		if (vk == VK_SPACE)
		{
			interaction_.SetSpacePanActive(true);
			return;
		}

		if (ctrl)
		{
			switch (vk)
			{
			case 'A': interaction_.SelectAll(store_); break;
			case 'C': interaction_.CopySelection(store_); ShowToast("\u5df2\u590d\u5236", 1.0); break;
			case 'X': interaction_.CutSelection(store_); break;
			case 'V': OnPasteCommand(); break;
			case 'D': interaction_.DuplicateSelection(store_); break;
			case 'G':
				if (shift) interaction_.UngroupSelection(store_);
				else interaction_.GroupSelection(store_);
				break;
			case 'Z':
				if (shift) store_.Redo();
				else store_.Undo();
				interaction_.PruneMissingSelection(store_);
				break;
			case 'Y':
				store_.Redo();
				interaction_.PruneMissingSelection(store_);
				break;
			case 'S':
				SaveDocumentDialog(shift);
				break;
			case 'O':
				OpenDocumentDialog();
				break;
			case 'E':
				ExportDialog(WbExportFormat::Pdf);
				break;
			default:
				break;
			}
			RequestRepaint();
			return;
		}

		switch (vk)
		{
		case VK_DELETE:
		case VK_BACK:
			interaction_.DeleteSelection(store_);
			break;
		case VK_LEFT: interaction_.NudgeByArrowKey(store_, -1, 0, shift); break;
		case VK_RIGHT: interaction_.NudgeByArrowKey(store_, 1, 0, shift); break;
		case VK_UP: interaction_.NudgeByArrowKey(store_, 0, -1, shift); break;
		case VK_DOWN: interaction_.NudgeByArrowKey(store_, 0, 1, shift); break;
		case VK_ESCAPE:
			if (dragTarget_ != ActiveDragTarget::None)
			{
				interaction_.CancelActiveGesture(store_);
				dragTarget_ = ActiveDragTarget::None;
				hasLiveShape_ = false;
				hasLiveMaskRect_ = false;
				liveStroke_ = {};
			}
			else if (interaction_.HasSelection())
			{
				interaction_.ClearSelection();
			}
			else if (curtain_.active || spotlight_.active || magnifier_.active)
			{
				curtain_.active = false;
				spotlight_.active = false;
				magnifier_.active = false;
			}
			else
			{
				Hide();
			}
			break;
		default:
			break;
		}
		RequestRepaint();
	}

	void OverlayHost::OnKeyUp(WPARAM vk)
	{
		if (vk == VK_SPACE)
		{
			interaction_.SetSpacePanActive(false);
		}
	}

	void OverlayHost::OnPasteCommand()
	{
		WbDecodedImage img;
		if (LoadImageFromClipboard(hwnd_, img) && img.buffer.IsValid())
		{
			InsertDecodedImage(img, "Clipboard Image");
			ShowToast("\u5df2\u7c98\u8d34\u56fe\u7247", 1.2);
			return;
		}
		const auto pasted = interaction_.PasteClipboard(store_);
		if (!pasted.empty()) ShowToast("\u5df2\u7c98\u8d34\u5bf9\u8c61", 1.0);
	}

	bool OverlayHost::InsertDecodedImage(const WbDecodedImage& img, const std::string& name, WbVec2 screenPos)
	{
		if (!img.buffer.IsValid()) return false;
		std::vector<std::uint8_t> embed = img.pngBytes;
		std::string mime = "image/png";
		if (embed.empty())
		{
			embed = EncodeBmpBytes(img.buffer);
			mime = "image/bmp";
		}
		if (embed.empty()) return false;

		const WbId aid = store_.AddAsset(mime, std::move(embed), name);
		const float w = static_cast<float>(img.buffer.width);
		const float h = static_cast<float>(img.buffer.height);
		const float maxDim = 560.0f;
		const float scale = (w > maxDim || h > maxDim) ? (maxDim / (std::max)(w, h)) : 1.0f;
		const float dw = (std::max)(w * scale, 24.0f);
		const float dh = (std::max)(h * scale, 24.0f);

		const D2D1_RECT_F cr = GetCanvasRect();
		const WbVec2 sp = (screenPos.x >= 0.0f && screenPos.y >= 0.0f)
			? screenPos
			: WbVec2{ (cr.left + cr.right) * 0.5f, (cr.top + cr.bottom) * 0.5f };
		const WbVec2 wp = interaction_.Viewport().ScreenToWorld(sp);

		WbObject obj;
		obj.kind = WbObjectKind::Image;
		obj.name = name;
		obj.transform.tx = wp.x - dw * 0.5f;
		obj.transform.ty = wp.y - dh * 0.5f;
		obj.localBounds = { 0.0f, 0.0f, dw, dh };
		obj.image.assetId = aid;
		obj.image.pixelWidth = img.buffer.width;
		obj.image.pixelHeight = img.buffer.height;
		const WbId nid = store_.AddObject(std::move(obj), true);
		interaction_.SelectSingle(nid, &store_);
		RequestRepaint();
		return true;
	}

	bool OverlayHost::InsertImageFromFile(const std::filesystem::path& path, WbVec2 screenPos)
	{
		WbDecodedImage img;
		if (!DecodeImageWicFromFile(path, img))
		{
			ShowToast("\u56fe\u7247\u89e3\u7801\u5931\u8d25", 2.0);
			return false;
		}
		return InsertDecodedImage(img, WideToUtf8(path.filename().wstring()), screenPos);
	}

	void OverlayHost::OnDropFiles(HDROP hDrop)
	{
		POINT pt{};
		DragQueryPoint(hDrop, &pt);
		const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
		for (UINT i = 0; i < count; ++i)
		{
			const UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
			std::wstring pathBuf(static_cast<std::size_t>(len), L'\0');
			if (DragQueryFileW(hDrop, i, pathBuf.data(), len + 1) > 0)
			{
				const std::filesystem::path p(pathBuf);
				const std::wstring ext = ToLowerExt(p);
				if (ext == L".inkb")
				{
					WbDocument doc;
					if (LoadFromFile(p, doc))
					{
						store_.ReplaceDocument(std::move(doc), true);
						currentFilePath_ = p;
						interaction_.ClearSelection();
						if (const auto* pg = store_.ActivePage()) interaction_.Viewport().LoadFromPage(*pg);
						ShowToast("\u5df2\u6253\u5f00\u767d\u677f\u6587\u4ef6", 1.8);
					}
				}
				else if (IsSupportedImageExt(ext))
				{
					const float off = static_cast<float>(i) * 24.0f;
					InsertImageFromFile(p, { static_cast<float>(pt.x) + off, static_cast<float>(pt.y) + off });
				}
			}
		}
		DragFinish(hDrop);
		RequestRepaint();
	}

	bool OverlayHost::OpenDocumentDialog()
	{
		wchar_t fileBuf[MAX_PATH * 2]{};
		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = hwnd_;
		ofn.lpstrFilter = L"Inkeys Whiteboard (*.inkb)\0*.inkb\0All Files (*.*)\0*.*\0";
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
		if (!GetOpenFileNameW(&ofn)) return false;

		const std::filesystem::path path(fileBuf);
		WbDocument doc;
		const WbSerializeResult res = LoadFromFile(path, doc);
		if (!res)
		{
			ShowToast("\u6253\u5f00\u5931\u8d25: " + res.error, 3.0);
			return false;
		}
		store_.ReplaceDocument(std::move(doc), true);
		currentFilePath_ = path;
		interaction_.ClearSelection();
		if (const auto* pg = store_.ActivePage()) interaction_.Viewport().LoadFromPage(*pg);
		ShowToast("\u5df2\u6253\u5f00\u6587\u4ef6", 1.5);
		RequestRepaint();
		return true;
	}

	bool OverlayHost::SaveDocumentDialog(bool saveAs)
	{
		std::filesystem::path target = currentFilePath_;
		if (saveAs || target.empty())
		{
			wchar_t fileBuf[MAX_PATH * 2] = L"whiteboard.inkb";
			OPENFILENAMEW ofn{};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = hwnd_;
			ofn.lpstrFilter = L"Inkeys Whiteboard (*.inkb)\0*.inkb\0";
			ofn.lpstrDefExt = L"inkb";
			ofn.lpstrFile = fileBuf;
			ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
			ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
			if (!GetSaveFileNameW(&ofn)) return false;
			target = fileBuf;
		}

		store_.SetPageViewport(store_.ActivePageIndex(),
			interaction_.Viewport().panX, interaction_.Viewport().panY, interaction_.Viewport().zoom);
		const WbSerializeResult res = SaveToFile(store_.Document(), target, false);
		if (!res)
		{
			ShowToast("\u4fdd\u5b58\u5931\u8d25: " + res.error, 3.0);
			return false;
		}
		store_.ClearDirty();
		currentFilePath_ = target;
		ShowToast("\u5df2\u4fdd\u5b58 .inkb", 1.5);
		return true;
	}

	bool OverlayHost::InsertImageDialog()
	{
		wchar_t fileBuf[MAX_PATH * 2]{};
		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = hwnd_;
		ofn.lpstrFilter = L"Images (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.webp\0All Files (*.*)\0*.*\0";
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
		if (!GetOpenFileNameW(&ofn)) return false;
		return InsertImageFromFile(fileBuf);
	}

	bool OverlayHost::ExportDialog(WbExportFormat defaultFormat)
	{
		wchar_t fileBuf[MAX_PATH * 2] = L"whiteboard_export.pdf";
		OPENFILENAMEW ofn{};
		ofn.lStructSize = sizeof(ofn);
		ofn.hwndOwner = hwnd_;
		ofn.lpstrFilter =
			L"PDF Document (*.pdf)\0*.pdf\0"
			L"PNG Image (*.png)\0*.png\0"
			L"JPEG Image (*.jpg)\0*.jpg\0"
			L"BMP Image (*.bmp)\0*.bmp\0";
		ofn.nFilterIndex = static_cast<DWORD>(defaultFormat == WbExportFormat::Png ? 2 :
			(defaultFormat == WbExportFormat::Jpg ? 3 : (defaultFormat == WbExportFormat::Bmp ? 4 : 1)));
		ofn.lpstrDefExt = L"pdf";
		ofn.lpstrFile = fileBuf;
		ofn.nMaxFile = static_cast<DWORD>(std::size(fileBuf));
		ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST;
		if (!GetSaveFileNameW(&ofn)) return false;

		WbExportOptions opts;
		opts.scale = 2;
		opts.baseWidth = (std::max)(clientW_, 1280);
		opts.baseHeight = (std::max)(static_cast<int>(GetCanvasRect().bottom - GetCanvasRect().top), 720);
		opts.includeBackground = true;
		opts.includePattern = true;
		opts.pdfTitle = store_.Title();
		opts.pdfAuthor = "Inkeys WhiteboardPro";

		if (ofn.nFilterIndex == 2) opts.exportFormat = WbExportFormat::Png;
		else if (ofn.nFilterIndex == 3) opts.exportFormat = WbExportFormat::Jpg;
		else if (ofn.nFilterIndex == 4) opts.exportFormat = WbExportFormat::Bmp;
		else opts.exportFormat = WbExportFormat::Pdf;

		if (opts.exportFormat != WbExportFormat::Pdf)
		{
			opts.pageIndices = { store_.ActivePageIndex() };
		}

		// Use ultra-crisp Direct2D + DirectWrite WIC offscreen render callback.
		auto d2dRenderCb = [this](const WbDocument& doc, std::size_t pageIdx, const WbExportOptions& eo) {
			return renderer_.RenderPageToPixelBuffer(doc, pageIdx, eo);
		};

		std::vector<std::filesystem::path> written;
		const bool ok = ExportDocumentToFiles(store_.Document(), fileBuf, opts, d2dRenderCb, &written);
		ShowToast(ok ? "\u5bfc\u51fa\u6210\u529f" : "\u5bfc\u51fa\u5931\u8d25", 2.0);
		return ok;
	}

	LRESULT CALLBACK OverlayHost::InlineEditSubclassProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		auto* self = reinterpret_cast<OverlayHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		if (!self || !self->origEditProc_) return DefWindowProcW(hwnd, msg, wParam, lParam);
		if (msg == WM_KEYDOWN)
		{
			if (wParam == VK_ESCAPE)
			{
				self->CommitInlineEdit(true);
				return 0;
			}
			const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
			if (wParam == VK_RETURN && (ctrl || self->inlineEditMindMapNodeId_ != kWbInvalidId))
			{
				self->CommitInlineEdit(false);
				return 0;
			}
		}
		return CallWindowProcW(self->origEditProc_, hwnd, msg, wParam, lParam);
	}

	LRESULT CALLBACK OverlayHost::WindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		OverlayHost* self = nullptr;
		if (msg == WM_NCCREATE)
		{
			const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
			self = static_cast<OverlayHost*>(cs->lpCreateParams);
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
			if (self) self->hwnd_ = hwnd;
		}
		else
		{
			self = reinterpret_cast<OverlayHost*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		}
		if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
		return self->HandleMessage(hwnd, msg, wParam, lParam);
	}

	LRESULT OverlayHost::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		switch (msg)
		{
		case WM_SIZE:
			clientW_ = (std::max)(static_cast<int>(LOWORD(lParam)), 1);
			clientH_ = (std::max)(static_cast<int>(HIWORD(lParam)), 1);
			if (hwndRt_)
			{
				hwndRt_->Resize(D2D1::SizeU(static_cast<UINT32>(clientW_), static_cast<UINT32>(clientH_)));
			}
			return 0;

		case WM_DPICHANGED:
			UpdateDpiScale();
			if (const auto* prc = reinterpret_cast<const RECT*>(lParam))
			{
				SetWindowPos(hwnd, nullptr, prc->left, prc->top,
					prc->right - prc->left, prc->bottom - prc->top, SWP_NOZORDER | SWP_NOACTIVATE);
			}
			RequestRepaint();
			return 0;

		case WM_ERASEBKGND:
			return 1;

		case WM_PAINT:
		{
			PAINTSTRUCT ps{};
			BeginPaint(hwnd, &ps);
			Render();
			EndPaint(hwnd, &ps);
			return 0;
		}

		case WM_TIMER:
			if (wParam == kOverlayTimerId)
			{
				const double now = NowSeconds();
				const double dt = std::clamp(now - lastTickSec_, 0.0, 0.5);
				lastTickSec_ = now;
				bool dirty = false;
				if (timer_.Tick(dt))
				{
					MessageBeep(MB_ICONASTERISK);
					ShowToast("\u8ba1\u65f6\u7ed3\u675f!", 3.0);
					dirty = true;
				}
				else if (timerHudOpen_ && timer_.IsRunning())
				{
					dirty = true;
				}
				if (toastRemainingSec_ > 0.0)
				{
					toastRemainingSec_ = (std::max)(0.0, toastRemainingSec_ - dt);
					dirty = true;
				}
				if (dirty) RequestRepaint();
			}
			return 0;

		case WM_COMMAND:
			if (HIWORD(wParam) == EN_KILLFOCUS && reinterpret_cast<HWND>(lParam) == inlineEditHwnd_)
			{
				CommitInlineEdit(false);
				return 0;
			}
			break;

		case WM_LBUTTONDOWN:
		case WM_LBUTTONDBLCLK:
			OnPointerDown({ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) },
				false, false, NowSeconds());
			return 0;

		case WM_RBUTTONDOWN:
			OnPointerDown({ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) },
				true, false, NowSeconds());
			return 0;

		case WM_MBUTTONDOWN:
			OnPointerDown({ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) },
				false, true, NowSeconds());
			return 0;

		case WM_MOUSEMOVE:
			OnPointerMove({ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) },
				NowSeconds());
			return 0;

		case WM_LBUTTONUP:
		case WM_RBUTTONUP:
		case WM_MBUTTONUP:
			OnPointerUp({ static_cast<float>(GET_X_LPARAM(lParam)), static_cast<float>(GET_Y_LPARAM(lParam)) },
				NowSeconds());
			return 0;

		case WM_MOUSEWHEEL:
		{
			POINT pt{ GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
			ScreenToClient(hwnd, &pt);
			OnMouseWheel({ static_cast<float>(pt.x), static_cast<float>(pt.y) }, GET_WHEEL_DELTA_WPARAM(wParam));
			return 0;
		}

		case WM_KEYDOWN:
			OnKeyDown(wParam);
			return 0;

		case WM_KEYUP:
			OnKeyUp(wParam);
			return 0;

		case WM_DROPFILES:
			OnDropFiles(reinterpret_cast<HDROP>(wParam));
			return 0;

		case WM_CLOSE:
			Hide();
			return 0;

		case WM_NCDESTROY:
			DiscardRenderTarget();
			hwnd_ = nullptr;
			isOpen_ = false;
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
			break;

		default:
			break;
		}
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}
}

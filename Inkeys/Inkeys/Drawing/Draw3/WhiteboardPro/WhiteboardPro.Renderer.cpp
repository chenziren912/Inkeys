#include "WhiteboardPro.Renderer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		using Microsoft::WRL::ComPtr;

		constexpr float kTitleBarHeightBase = 32.0f;

		[[nodiscard]] D2D1_COLOR_F ToD2D(WbColor c, float opacityMul = 1.0f) noexcept
		{
			return D2D1::ColorF(
				static_cast<float>(c.r) / 255.0f,
				static_cast<float>(c.g) / 255.0f,
				static_cast<float>(c.b) / 255.0f,
				std::clamp((static_cast<float>(c.a) / 255.0f) * opacityMul, 0.0f, 1.0f));
		}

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
			// Matches WbTransform: scale(scaleX, scaleY) -> rotate(rotationRad) -> translate(tx, ty)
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

		[[nodiscard]] bool RectContainsPt(D2D1_RECT_F r, WbVec2 pt) noexcept
		{
			return pt.x >= r.left && pt.x <= r.right && pt.y >= r.top && pt.y <= r.bottom;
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

		void DrawShadowRoundRect(
			ID2D1RenderTarget* rt, D2D1_RECT_F rect, float radius, float dpiScale, float alpha = 0.22f)
		{
			ComPtr<ID2D1SolidColorBrush> sh;
			if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha * 0.45f), &sh)) || !sh) return;
			const float off = 3.0f * dpiScale;
			D2D1_RECT_F outer{ rect.left - off * 0.5f, rect.top + off * 0.7f, rect.right + off * 0.5f, rect.bottom + off * 1.6f };
			rt->FillRoundedRectangle(D2D1::RoundedRect(outer, radius + off * 0.4f, radius + off * 0.4f), sh.Get());
			sh->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha));
			D2D1_RECT_F inner{ rect.left, rect.top + off * 0.8f, rect.right, rect.bottom + off };
			rt->FillRoundedRectangle(D2D1::RoundedRect(inner, radius, radius), sh.Get());
		}

		void DrawMiniButton(
			ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, IDWriteTextFormat* fmt,
			D2D1_RECT_F r, const wchar_t* label, D2D1_COLOR_F bg, D2D1_COLOR_F fg,
			float radius = 5.0f, D2D1_COLOR_F border = D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f))
		{
			brush->SetColor(bg);
			rt->FillRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush);
			if (border.a > 0.01f)
			{
				brush->SetColor(border);
				rt->DrawRoundedRectangle(D2D1::RoundedRect(r, radius, radius), brush, 1.0f);
			}
			if (fmt && label && label[0] != L'\0')
			{
				brush->SetColor(fg);
				rt->DrawText(label, static_cast<UINT32>(std::wcslen(label)), fmt, r, brush,
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}
		}

		[[nodiscard]] const wchar_t* AngleClassLabel(WbAngleClassification cls) noexcept
		{
			switch (cls)
			{
			case WbAngleClassification::Zero: return L"0\u00b0";
			case WbAngleClassification::Acute: return L"\u9510\u89d2";    // 锐角
			case WbAngleClassification::Right: return L"\u76f4\u89d2";    // 直角
			case WbAngleClassification::Obtuse: return L"\u949d\u89d2";   // 钝角
			case WbAngleClassification::Straight: return L"\u5e73\u89d2"; // 平角
			case WbAngleClassification::Reflex: return L"\u4f18\u89d2";   // 优角
			case WbAngleClassification::Full: return L"\u5468\u89d2";     // 周角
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
	}

	std::wstring Utf8ToWide(std::string_view utf8)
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

	std::string WideToUtf8(std::wstring_view wide)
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

	WbRenderer::~WbRenderer()
	{
		ReleaseResources();
	}

	bool WbRenderer::EnsureFactories()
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
			(void)coHr; // RPC_E_CHANGED_MODE or S_FALSE are benign; caller owns COM lifetime.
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

	void WbRenderer::InvalidateDeviceResources() noexcept
	{
		imageCache_.clear();
		maskCache_.clear();
		cachedTarget_ = nullptr;
	}

	void WbRenderer::ReleaseResources() noexcept
	{
		InvalidateDeviceResources();
		wicFactory_.Reset();
		dwriteFactory_.Reset();
		d2dFactory_.Reset();
	}

	ComPtr<ID2D1StrokeStyle> WbRenderer::CreateStrokeStyle(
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

	ComPtr<IDWriteTextFormat> WbRenderer::CreateTextFormat(const WbTextStyle& style, float dpiScale) const
	{
		if (!dwriteFactory_) return nullptr;
		std::wstring fam = Utf8ToWide(style.fontFamily);
		if (fam.empty()) fam = L"Microsoft YaHei UI";
		const DWRITE_FONT_WEIGHT weight = style.bold ? DWRITE_FONT_WEIGHT_BOLD : DWRITE_FONT_WEIGHT_NORMAL;
		const DWRITE_FONT_STYLE fstyle = style.italic ? DWRITE_FONT_STYLE_ITALIC : DWRITE_FONT_STYLE_NORMAL;
		const float fontSize = (std::max)(style.fontSize * dpiScale, 4.0f);

		ComPtr<IDWriteTextFormat> fmt;
		if (FAILED(dwriteFactory_->CreateTextFormat(
			fam.c_str(), nullptr, weight, fstyle, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"zh-CN", &fmt)))
		{
			if (FAILED(dwriteFactory_->CreateTextFormat(
				L"Microsoft YaHei UI", nullptr, weight, fstyle, DWRITE_FONT_STRETCH_NORMAL, fontSize, L"zh-CN", &fmt)))
			{
				return nullptr;
			}
		}
		switch (style.align)
		{
		case WbTextAlign::Center: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER); break;
		case WbTextAlign::Right: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING); break;
		case WbTextAlign::Left:
		default: fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING); break;
		}
		fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
		fmt->SetWordWrapping(style.wordWrap ? DWRITE_WORD_WRAPPING_WRAP : DWRITE_WORD_WRAPPING_NO_WRAP);
		return fmt;
	}

	ComPtr<IDWriteTextFormat> WbRenderer::CreateUiFormat(
		float sizePx, bool bold,
		DWRITE_TEXT_ALIGNMENT align,
		DWRITE_PARAGRAPH_ALIGNMENT valign,
		const wchar_t* fontName) const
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

	ID2D1Bitmap* WbRenderer::GetOrCreateAssetBitmap(CacheContext& cache, const WbAsset& asset)
	{
		if (!cache.rt || !cache.imageCache || asset.bytes.empty()) return nullptr;
		const std::uint64_t hash = asset.contentHash != 0
			? asset.contentHash
			: HashBytesFnv1a(asset.bytes.data(), asset.bytes.size());

		auto it = cache.imageCache->find(asset.id);
		if (it != cache.imageCache->end() && it->second.contentHash == hash && it->second.bitmap)
		{
			return it->second.bitmap.Get();
		}

		if (!EnsureFactories()) return nullptr;

		ComPtr<ID2D1Bitmap> bmp;
		// Try WIC decode from memory stream first (PNG/JPG/BMP/GIF/TIFF/WebP).
		ComPtr<IWICStream> stream;
		if (SUCCEEDED(wicFactory_->CreateStream(&stream)) && stream &&
			SUCCEEDED(stream->InitializeFromMemory(
				const_cast<BYTE*>(asset.bytes.data()),
				static_cast<DWORD>(asset.bytes.size()))))
		{
			ComPtr<IWICBitmapDecoder> decoder;
			if (SUCCEEDED(wicFactory_->CreateDecoderFromStream(
				stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) && decoder)
			{
				ComPtr<IWICBitmapFrameDecode> frame;
				if (SUCCEEDED(decoder->GetFrame(0, &frame)) && frame)
				{
					ComPtr<IWICFormatConverter> converter;
					if (SUCCEEDED(wicFactory_->CreateFormatConverter(&converter)) && converter &&
						SUCCEEDED(converter->Initialize(
							frame.Get(), GUID_WICPixelFormat32bppPBGRA,
							WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
					{
						cache.rt->CreateBitmapFromWicBitmap(converter.Get(), nullptr, &bmp);
					}
				}
			}
		}

		// Fallback to built-in BMP decoder if WIC failed.
		if (!bmp)
		{
			WbPixelBuffer decoded;
			if (DecodeBmpBytes(asset.bytes, decoded) && decoded.IsValid())
			{
				const auto premul = decoded.ToPremultiplied();
				const auto bgra = premul.ToBgraBytes();
				const D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
					D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
				cache.rt->CreateBitmap(
					D2D1::SizeU(static_cast<UINT32>(decoded.width), static_cast<UINT32>(decoded.height)),
					bgra.data(),
					static_cast<UINT32>(decoded.width * 4),
					&props,
					&bmp);
			}
		}

		if (!bmp) return nullptr;
		CachedBitmap entry;
		entry.contentHash = hash;
		entry.bitmap = bmp;
		(*cache.imageCache)[asset.id] = std::move(entry);
		return bmp.Get();
	}

	ID2D1Bitmap* WbRenderer::GetOrCreateMaskBitmap(CacheContext& cache, WbId objId, const WbMaskData& mask)
	{
		if (!cache.rt || !cache.maskCache || mask.gridW <= 0 || mask.gridH <= 0) return nullptr;
		const std::size_t expected = static_cast<std::size_t>(mask.gridW) * static_cast<std::size_t>(mask.gridH);
		if (mask.alpha.size() < expected) return nullptr;

		const std::uint64_t alphaHash = HashBytesFnv1a(mask.alpha.data(), expected);
		auto it = cache.maskCache->find(objId);
		if (it != cache.maskCache->end() &&
			it->second.gridW == mask.gridW &&
			it->second.gridH == mask.gridH &&
			it->second.color == mask.color &&
			it->second.alphaHash == alphaHash &&
			it->second.bitmap)
		{
			return it->second.bitmap.Get();
		}

		// Build premultiplied BGRA bitmap with subtle diagonal scratch shimmer.
		std::vector<std::uint8_t> bgra(expected * 4u, 0);
		for (int y = 0; y < mask.gridH; ++y)
		{
			for (int x = 0; x < mask.gridW; ++x)
			{
				const std::size_t idx = static_cast<std::size_t>(y) * static_cast<std::size_t>(mask.gridW) + static_cast<std::size_t>(x);
				const float a = (static_cast<float>(mask.alpha[idx]) / 255.0f) * (static_cast<float>(mask.color.a) / 255.0f);
				const int stripe = ((x + y) % 8 < 2) ? 10 : 0;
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
			bgra.data(),
			static_cast<UINT32>(mask.gridW * 4),
			&props,
			&bmp)) || !bmp)
		{
			return nullptr;
		}

		CachedMask entry;
		entry.gridW = mask.gridW;
		entry.gridH = mask.gridH;
		entry.color = mask.color;
		entry.alphaHash = alphaHash;
		entry.bitmap = bmp;
		(*cache.maskCache)[objId] = std::move(entry);
		return bmp.Get();
	}

	void WbRenderer::DrawStroke(ID2D1RenderTarget* rt, const WbStrokeData& stroke, float opacityMul)
	{
		if (!rt || stroke.points.empty()) return;
		const bool isHighlighter = stroke.style == WbPenStyle::Highlighter;
		const bool isBrush = stroke.style == WbPenStyle::Brush;
		const bool isDashed = stroke.style == WbPenStyle::Dashed;
		const float effOpacity = std::clamp(stroke.opacity * opacityMul * (isHighlighter ? 0.36f : 1.0f), 0.0f, 1.0f);
		const D2D1_COLOR_F color = ToD2D(stroke.color, effOpacity);

		ComPtr<ID2D1SolidColorBrush> brush;
		if (FAILED(rt->CreateSolidColorBrush(color, &brush)) || !brush) return;

		const float baseW = (std::max)(stroke.baseWidth, 0.5f);
		if (stroke.points.size() == 1)
		{
			const auto& p = stroke.points[0];
			const float rad = baseW * 0.5f * std::clamp(p.pressure, 0.35f, 1.8f);
			rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(p.x, p.y), rad, rad), brush.Get());
			return;
		}

		if (isBrush)
		{
			// Variable-width pressure ink with smooth start/end taper.
			const std::size_t n = stroke.points.size();
			ComPtr<ID2D1StrokeStyle> roundStyle = CreateStrokeStyle(rt, false, true);
			for (std::size_t i = 1; i < n; ++i)
			{
				const auto& a = stroke.points[i - 1];
				const auto& b = stroke.points[i];
				const float pAvg = 0.5f * (a.pressure + b.pressure);
				float taper = 1.0f;
				if (n >= 6)
				{
					const float tHead = static_cast<float>(i) / 3.0f;
					const float tTail = static_cast<float>(n - i) / 3.0f;
					taper = std::clamp((std::min)(tHead, tTail), 0.38f, 1.0f);
				}
				const float segW = baseW * std::clamp(0.35f + 1.15f * pAvg, 0.25f, 1.9f) * taper;
				rt->DrawLine(D2D1::Point2F(a.x, a.y), D2D1::Point2F(b.x, b.y), brush.Get(), segW, roundStyle.Get());
			}
			return;
		}

		ComPtr<ID2D1StrokeStyle> style = CreateStrokeStyle(rt, isDashed, !isHighlighter, 5.0f, 3.8f);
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
				const auto& curr = stroke.points[i];
				const auto& next = stroke.points[i + 1];
				const D2D1_POINT_2F mid{ 0.5f * (curr.x + next.x), 0.5f * (curr.y + next.y) };
				sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(D2D1::Point2F(curr.x, curr.y), mid));
			}
			const auto& last = stroke.points.back();
			sink->AddLine(D2D1::Point2F(last.x, last.y));
		}
		else
		{
			for (std::size_t i = 1; i < stroke.points.size(); ++i)
			{
				sink->AddLine(D2D1::Point2F(stroke.points[i].x, stroke.points[i].y));
			}
		}
		sink->EndFigure(D2D1_FIGURE_END_OPEN);
		if (SUCCEEDED(sink->Close()))
		{
			rt->DrawGeometry(geo.Get(), brush.Get(), baseW, style.Get());
		}
	}

	void WbRenderer::DrawFunctionPlot(
		ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		const WbRect r = localBounds.Normalized();
		if (r.Empty()) return;

		ComPtr<ID2D1SolidColorBrush> brush;
		if (FAILED(rt->CreateSolidColorBrush(ToD2D(shape.strokeColor, opacityMul), &brush)) || !brush) return;

		// Soft card background if fill explicitly provided or faint translucent card.
		if (shape.fillColor.a > 0)
		{
			brush->SetColor(ToD2D(shape.fillColor, opacityMul));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), brush.Get());
		}
		else
		{
			brush->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.72f * opacityMul));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), brush.Get());
		}

		const WbFunctionPlotResult plot = PlotFunctionInRect(shape, r, 360);
		const float mapX = (plot.xMax - plot.xMin) > 1e-9
			? static_cast<float>((0.0 - plot.xMin) / (plot.xMax - plot.xMin))
			: 0.5f;
		const float mapY = (plot.yMax - plot.yMin) > 1e-9
			? static_cast<float>((0.0 - plot.yMin) / (plot.yMax - plot.yMin))
			: 0.5f;
		const float originX = r.Left() + mapX * r.width;
		const float originY = r.Bottom() - mapY * r.height;

		rt->PushAxisAlignedClip(ToD2DRect(r), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowGrid))
		{
			brush->SetColor(D2D1::ColorF(0.2f, 0.3f, 0.45f, 0.14f * opacityMul));
			for (int i = 1; i < 10; ++i)
			{
				const float gx = r.Left() + r.width * static_cast<float>(i) / 10.0f;
				const float gy = r.Top() + r.height * static_cast<float>(i) / 10.0f;
				rt->DrawLine(D2D1::Point2F(gx, r.Top()), D2D1::Point2F(gx, r.Bottom()), brush.Get(), 0.75f);
				rt->DrawLine(D2D1::Point2F(r.Left(), gy), D2D1::Point2F(r.Right(), gy), brush.Get(), 0.75f);
			}
		}

		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowAxes))
		{
			brush->SetColor(D2D1::ColorF(0.15f, 0.20f, 0.28f, 0.72f * opacityMul));
			if (originY >= r.Top() && originY <= r.Bottom())
			{
				rt->DrawLine(D2D1::Point2F(r.Left(), originY), D2D1::Point2F(r.Right(), originY), brush.Get(), 1.3f);
				DrawFilledArrowHead(rt, brush.Get(), { r.Right() - 2.0f, originY }, { 1.0f, 0.0f }, 8.0f);
			}
			if (originX >= r.Left() && originX <= r.Right())
			{
				rt->DrawLine(D2D1::Point2F(originX, r.Bottom()), D2D1::Point2F(originX, r.Top()), brush.Get(), 1.3f);
				DrawFilledArrowHead(rt, brush.Get(), { originX, r.Top() + 2.0f }, { 0.0f, -1.0f }, 8.0f);
			}
		}

		// Curve segments (asymptotes already split by PlotFunctionInRect).
		brush->SetColor(ToD2D(shape.strokeColor, opacityMul));
		ComPtr<ID2D1StrokeStyle> curveStyle = CreateStrokeStyle(rt, shape.dashed, true);
		for (const auto& seg : plot.segments)
		{
			if (seg.points.size() < 2) continue;
			DrawPolygonGeometry(rt, seg.points, false, nullptr, brush.Get(), (std::max)(shape.strokeWidth, 1.5f), curveStyle.Get());
		}

		if (HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowLabels) && !plot.formulaLabel.empty())
		{
			const std::wstring wlabel = Utf8ToWide(plot.formulaLabel);
			ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(13.0f, true, DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
			if (fmt)
			{
				brush->SetColor(ToD2D(shape.strokeColor, 0.92f * opacityMul));
				rt->DrawText(wlabel.c_str(), static_cast<UINT32>(wlabel.size()), fmt.Get(),
					D2D1::RectF(r.Left() + 10.0f, r.Top() + 8.0f, r.Right() - 10.0f, r.Top() + 30.0f), brush.Get());
			}
		}

		rt->PopAxisAlignedClip();

		// Subtle frame border.
		brush->SetColor(D2D1::ColorF(0.25f, 0.33f, 0.44f, 0.32f * opacityMul));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), brush.Get(), 1.0f);
	}

	void WbRenderer::DrawSolidShape(
		ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		const WbRect r = localBounds.Normalized();
		if (r.Empty()) return;

		const WbProjectedSolid proj = ProjectSolid(shape, r);
		ComPtr<ID2D1SolidColorBrush> solidBrush;
		ComPtr<ID2D1SolidColorBrush> hiddenBrush;
		ComPtr<ID2D1SolidColorBrush> auxBrush;
		if (FAILED(rt->CreateSolidColorBrush(ToD2D(shape.strokeColor, opacityMul), &solidBrush)) || !solidBrush) return;
		rt->CreateSolidColorBrush(ToD2D(shape.strokeColor, 0.45f * opacityMul), &hiddenBrush);
		rt->CreateSolidColorBrush(D2D1::ColorF(0.92f, 0.34f, 0.34f, 0.78f * opacityMul), &auxBrush);

		ComPtr<ID2D1StrokeStyle> dashStyle = CreateStrokeStyle(rt, true, true, 4.5f, 3.8f);
		ComPtr<ID2D1StrokeStyle> solidStyle = CreateStrokeStyle(rt, shape.dashed, true);
		const float lw = (std::max)(shape.strokeWidth, 1.2f);
		const bool showHidden = HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowHiddenEdges);

		// Draw subtle translucent fill bounding tint if fillColor requested.
		if (shape.fillColor.a > 0)
		{
			ComPtr<ID2D1SolidColorBrush> fb;
			if (SUCCEEDED(rt->CreateSolidColorBrush(ToD2D(shape.fillColor, 0.16f * opacityMul), &fb)) && fb)
			{
				rt->FillEllipse(D2D1::Ellipse(ToD2DPt(r.Center()), r.width * 0.36f, r.height * 0.36f), fb.Get());
			}
		}

		// Hidden dashed back edges first.
		if (showHidden && hiddenBrush)
		{
			for (const auto& e : proj.edges)
			{
				if (e.hidden && !e.auxiliary)
				{
					rt->DrawLine(ToD2DPt(e.a), ToD2DPt(e.b), hiddenBrush.Get(), lw * 0.85f, dashStyle.Get());
				}
			}
		}

		// Auxiliary height axis line.
		if (auxBrush)
		{
			for (const auto& e : proj.edges)
			{
				if (e.auxiliary)
				{
					rt->DrawLine(ToD2DPt(e.a), ToD2DPt(e.b), auxBrush.Get(), lw * 0.9f, dashStyle.Get());
				}
			}
		}

		// Visible solid front edges.
		for (const auto& e : proj.edges)
		{
			if (!e.hidden && !e.auxiliary)
			{
				rt->DrawLine(ToD2DPt(e.a), ToD2DPt(e.b), solidBrush.Get(), lw, solidStyle.Get());
			}
		}

		// Crisp tiny vertex anchors for polyhedra.
		if (shape.kind != WbShapeKind::SolidSphere && proj.vertices2D.size() <= 24)
		{
			for (const auto& v : proj.vertices2D)
			{
				rt->FillEllipse(D2D1::Ellipse(ToD2DPt(v), lw * 0.95f, lw * 0.95f), solidBrush.Get());
			}
		}
	}

	void WbRenderer::DrawShape(
		ID2D1RenderTarget* rt, const WbShapeData& shape, const WbRect& localBounds, float opacityMul)
	{
		if (!rt) return;
		if (shape.kind == WbShapeKind::FunctionPlot)
		{
			DrawFunctionPlot(rt, shape, localBounds, opacityMul);
			return;
		}
		if (IsSolidShape(shape.kind))
		{
			DrawSolidShape(rt, shape, localBounds, opacityMul);
			return;
		}

		const WbRect r = localBounds.Normalized();
		const float lw = (std::max)(shape.strokeWidth, 0.5f);
		const bool dashed = shape.dashed || shape.kind == WbShapeKind::DashedLine;

		ComPtr<ID2D1SolidColorBrush> fillBrush;
		ComPtr<ID2D1SolidColorBrush> strokeBrush;
		if (shape.fillColor.a > 0)
		{
			rt->CreateSolidColorBrush(ToD2D(shape.fillColor, opacityMul), &fillBrush);
		}
		if (shape.strokeColor.a > 0)
		{
			rt->CreateSolidColorBrush(ToD2D(shape.strokeColor, opacityMul), &strokeBrush);
		}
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
			if (strokeBrush)
			{
				rt->DrawLine(ToD2DPt(p0), ToD2DPt(p1), strokeBrush.Get(), lw, style.Get());
				const float arrowSz = std::clamp(lw * 4.2f, 10.0f, 32.0f);
				if (shape.kind == WbShapeKind::Arrow || shape.kind == WbShapeKind::DoubleArrow)
				{
					DrawFilledArrowHead(rt, strokeBrush.Get(), p1, p1 - p0, arrowSz);
				}
				if (shape.kind == WbShapeKind::DoubleArrow)
				{
					DrawFilledArrowHead(rt, strokeBrush.Get(), p0, p0 - p1, arrowSz);
				}
			}
			break;
		}
		case WbShapeKind::Rect:
			if (fillBrush) rt->FillRectangle(ToD2DRect(r), fillBrush.Get());
			if (strokeBrush) rt->DrawRectangle(ToD2DRect(r), strokeBrush.Get(), lw, style.Get());
			break;
		case WbShapeKind::RoundRect:
		{
			const float rad = (std::min)({ (std::max)(shape.cornerRadius, 0.0f), r.width * 0.5f, r.height * 0.5f });
			const D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(ToD2DRect(r), rad, rad);
			if (fillBrush) rt->FillRoundedRectangle(rr, fillBrush.Get());
			if (strokeBrush) rt->DrawRoundedRectangle(rr, strokeBrush.Get(), lw, style.Get());
			break;
		}
		case WbShapeKind::Circle:
		{
			const float rad = 0.5f * (std::min)(r.width, r.height);
			const D2D1_ELLIPSE el = D2D1::Ellipse(ToD2DPt(r.Center()), rad, rad);
			if (fillBrush) rt->FillEllipse(el, fillBrush.Get());
			if (strokeBrush) rt->DrawEllipse(el, strokeBrush.Get(), lw, style.Get());
			break;
		}
		case WbShapeKind::Ellipse:
		{
			const D2D1_ELLIPSE el = D2D1::Ellipse(ToD2DPt(r.Center()), r.width * 0.5f, r.height * 0.5f);
			if (fillBrush) rt->FillEllipse(el, fillBrush.Get());
			if (strokeBrush) rt->DrawEllipse(el, strokeBrush.Get(), lw, style.Get());
			break;
		}
		default:
		{
			const std::vector<WbVec2> poly = BuildShapeLocalPolygon(shape, r);
			DrawPolygonGeometry(rt, poly, true, fillBrush.Get(), strokeBrush.Get(), lw, style.Get());

			if (strokeBrush && shape.kind == WbShapeKind::RightTriangle &&
				HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowRightAngleMark))
			{
				const float m = (std::min)({ 16.0f, r.width * 0.25f, r.height * 0.25f });
				const D2D1_POINT_2F a{ r.Left(), r.Bottom() - m };
				const D2D1_POINT_2F b{ r.Left() + m, r.Bottom() - m };
				const D2D1_POINT_2F c{ r.Left() + m, r.Bottom() };
				rt->DrawLine(a, b, strokeBrush.Get(), (std::max)(1.0f, lw * 0.7f));
				rt->DrawLine(b, c, strokeBrush.Get(), (std::max)(1.0f, lw * 0.7f));
			}
			if (strokeBrush && HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowDiagonals) && poly.size() == 4)
			{
				ComPtr<ID2D1StrokeStyle> auxDash = CreateStrokeStyle(rt, true, true, 4.0f, 3.0f);
				rt->DrawLine(ToD2DPt(poly[0]), ToD2DPt(poly[2]), strokeBrush.Get(), (std::max)(1.0f, lw * 0.6f), auxDash.Get());
				rt->DrawLine(ToD2DPt(poly[1]), ToD2DPt(poly[3]), strokeBrush.Get(), (std::max)(1.0f, lw * 0.6f), auxDash.Get());
			}
			if (strokeBrush && HasFlag(shape.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowHeightLine) &&
				(shape.kind == WbShapeKind::Triangle || shape.kind == WbShapeKind::IsoscelesTriangle ||
					shape.kind == WbShapeKind::Trapezoid || shape.kind == WbShapeKind::Parallelogram))
			{
				ComPtr<ID2D1StrokeStyle> auxDash = CreateStrokeStyle(rt, true, true, 4.0f, 3.0f);
				const WbVec2 top = poly.empty() ? WbVec2{ r.CenterX(), r.Top() } : poly[0];
				rt->DrawLine(D2D1::Point2F(top.x, r.Top()), D2D1::Point2F(top.x, r.Bottom()),
					strokeBrush.Get(), (std::max)(1.0f, lw * 0.65f), auxDash.Get());
			}
			break;
		}
		}
	}

	void WbRenderer::DrawImageObject(CacheContext& cache, const WbDocument& doc, const WbObject& obj)
	{
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty() || !cache.rt) return;

		const WbAsset* asset = FindAsset(doc, obj.image.assetId);
		ID2D1Bitmap* bmp = asset ? GetOrCreateAssetBitmap(cache, *asset) : nullptr;
		const float effOpacity = std::clamp(obj.opacity * obj.image.opacity, 0.0f, 1.0f);

		if (!bmp)
		{
			ComPtr<ID2D1SolidColorBrush> br;
			if (SUCCEEDED(cache.rt->CreateSolidColorBrush(D2D1::ColorF(0.88f, 0.91f, 0.95f, effOpacity), &br)) && br)
			{
				cache.rt->FillRectangle(ToD2DRect(r), br.Get());
				br->SetColor(D2D1::ColorF(0.55f, 0.60f, 0.68f, effOpacity));
				cache.rt->DrawRectangle(ToD2DRect(r), br.Get(), 1.5f);
				cache.rt->DrawLine(D2D1::Point2F(r.Left(), r.Top()), D2D1::Point2F(r.Right(), r.Bottom()), br.Get(), 1.0f);
				cache.rt->DrawLine(D2D1::Point2F(r.Right(), r.Top()), D2D1::Point2F(r.Left(), r.Bottom()), br.Get(), 1.0f);
			}
			return;
		}

		const D2D1_SIZE_F bmpSize = bmp->GetSize();
		const WbRect cn = obj.image.cropRect.Normalized();
		const float sx = std::clamp(cn.Left(), 0.0f, 1.0f) * bmpSize.width;
		const float sy = std::clamp(cn.Top(), 0.0f, 1.0f) * bmpSize.height;
		const float sr = std::clamp(cn.Right(), 0.0f, 1.0f) * bmpSize.width;
		const float sb = std::clamp(cn.Bottom(), 0.0f, 1.0f) * bmpSize.height;
		const D2D1_RECT_F srcRect = (sr > sx && sb > sy)
			? D2D1::RectF(sx, sy, sr, sb)
			: D2D1::RectF(0.0f, 0.0f, bmpSize.width, bmpSize.height);

		D2D1_MATRIX_3X2_F oldXf{};
		cache.rt->GetTransform(&oldXf);
		if (obj.image.flipX || obj.image.flipY)
		{
			const D2D1_POINT_2F center = ToD2DPt(r.Center());
			const D2D1_MATRIX_3X2_F flip = D2D1::Matrix3x2F::Scale(
				obj.image.flipX ? -1.0f : 1.0f,
				obj.image.flipY ? -1.0f : 1.0f,
				center);
			cache.rt->SetTransform(flip * oldXf);
		}
		cache.rt->DrawBitmap(bmp, ToD2DRect(r), effOpacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR, srcRect);
		if (obj.image.flipX || obj.image.flipY)
		{
			cache.rt->SetTransform(oldXf);
		}
	}

	void WbRenderer::DrawTextObject(ID2D1RenderTarget* rt, const WbObject& obj, bool isSticky, bool suppressText)
	{
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty() || !rt) return;

		const auto& style = obj.text.style;
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(ToD2D(style.textColor, obj.opacity), &br)) || !br) return;

		if (isSticky)
		{
			DrawShadowRoundRect(rt, ToD2DRect(r), 8.0f, 1.0f, 0.24f * obj.opacity);
			const WbColor bg = style.bgColor.a > 0 ? style.bgColor : WbColor::StickyYellow();
			br->SetColor(ToD2D(bg, obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get());

			// Top sticky header strip.
			br->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.07f * obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.Left(), r.Top(), r.Right(), r.Top() + (std::min)(22.0f, r.height * 0.25f)), 8.0f, 8.0f), br.Get());

			const WbColor bdr = style.borderColor.a > 0 ? style.borderColor : WbColor::FromRgba(180, 145, 30, 110);
			br->SetColor(ToD2D(bdr, obj.opacity));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 8.0f, 8.0f), br.Get(), (std::max)(style.borderWidth, 1.0f));

			// Folded corner dog-ear.
			const float ear = (std::min)({ 16.0f, r.width * 0.16f, r.height * 0.16f });
			std::vector<WbVec2> fold{ { r.Right() - ear, r.Bottom() }, { r.Right(), r.Bottom() - ear }, { r.Right() - ear, r.Bottom() - ear } };
			ComPtr<ID2D1SolidColorBrush> earBrush;
			if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f * obj.opacity), &earBrush)))
			{
				DrawPolygonGeometry(rt, fold, true, earBrush.Get(), nullptr, 0.0f, nullptr);
			}
		}
		else
		{
			if (style.bgColor.a > 0)
			{
				br->SetColor(ToD2D(style.bgColor, obj.opacity));
				rt->FillRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 4.0f, 4.0f), br.Get());
			}
			if (style.borderColor.a > 0 && style.borderWidth > 0.0f)
			{
				br->SetColor(ToD2D(style.borderColor, obj.opacity));
				rt->DrawRoundedRectangle(D2D1::RoundedRect(ToD2DRect(r), 4.0f, 4.0f), br.Get(), style.borderWidth);
			}
		}

		if (suppressText || obj.text.text.empty()) return;

		const float pad = (std::max)(style.padding, 2.0f);
		const float topExtra = isSticky ? 12.0f : 0.0f;
		const float maxW = (std::max)(r.width - pad * 2.0f, 10.0f);
		const float maxH = (std::max)(r.height - pad * 2.0f - topExtra, 10.0f);

		ComPtr<IDWriteTextFormat> fmt = CreateTextFormat(style, 1.0f);
		if (!fmt || !dwriteFactory_) return;

		const std::wstring wtext = Utf8ToWide(obj.text.text);
		ComPtr<IDWriteTextLayout> layout;
		if (SUCCEEDED(dwriteFactory_->CreateTextLayout(
			wtext.c_str(), static_cast<UINT32>(wtext.size()), fmt.Get(), maxW, maxH, &layout)) && layout)
		{
			if (style.underline && !wtext.empty())
			{
				DWRITE_TEXT_RANGE range{ 0u, static_cast<UINT32>(wtext.size()) };
				layout->SetUnderline(TRUE, range);
			}
			br->SetColor(ToD2D(style.textColor, obj.opacity));
			rt->DrawTextLayout(
				D2D1::Point2F(r.Left() + pad, r.Top() + pad + topExtra),
				layout.Get(), br.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
	}

	void WbRenderer::DrawMindMapObject(ID2D1RenderTarget* rt, const WbObject& obj, WbId hideNodeId)
	{
		if (!rt || obj.mindMap.nodes.empty()) return;

		// Work on a copy if any rect is empty so we can stay const-correct during render.
		WbMindMapData localCopy = obj.mindMap;
		bool needsLayout = false;
		for (const auto& n : localCopy.nodes)
		{
			if (n.rect.Empty()) { needsLayout = true; break; }
		}
		WbMindMapLayoutResult layoutRes;
		if (needsLayout)
		{
			layoutRes = WbMindMapEngine::ComputeLayout(localCopy, { 0.0f, 0.0f });
		}
		else
		{
			// Build bezier edges matching current stored rects and collapsed state.
			std::vector<WbId> stack{ localCopy.rootId };
			while (!stack.empty())
			{
				const WbId pid = stack.back();
				stack.pop_back();
				const WbMindMapNode* pnode = WbMindMapEngine::FindNode(localCopy, pid);
				if (!pnode) continue;
				layoutRes.visibleNodeIds.push_back(pid);
				if (pnode->collapsed) continue;
				for (const auto& cn : localCopy.nodes)
				{
					if (cn.parentId != pid) continue;
					WbMindMapEdge edge;
					edge.parentId = pid;
					edge.childId = cn.id;
					if (localCopy.layout == WbMindMapLayout::OrgChartDown)
					{
						edge.p0 = { pnode->rect.CenterX(), pnode->rect.Bottom() };
						edge.p3 = { cn.rect.CenterX(), cn.rect.Top() };
						const float midY = 0.5f * (edge.p0.y + edge.p3.y);
						edge.c1 = { edge.p0.x, midY };
						edge.c2 = { edge.p3.x, midY };
					}
					else
					{
						const bool toLeft = cn.rect.CenterX() < pnode->rect.CenterX();
						edge.p0 = { toLeft ? pnode->rect.Left() : pnode->rect.Right(), pnode->rect.CenterY() };
						edge.p3 = { toLeft ? cn.rect.Right() : cn.rect.Left(), cn.rect.CenterY() };
						const float midX = 0.5f * (edge.p0.x + edge.p3.x);
						edge.c1 = { midX, edge.p0.y };
						edge.c2 = { midX, edge.p3.y };
					}
					layoutRes.edges.push_back(edge);
					stack.push_back(cn.id);
				}
			}
		}

		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		ComPtr<ID2D1SolidColorBrush> br;
		if (!factory || FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.2f, 0.4f, 0.9f, obj.opacity), &br)) || !br) return;

		// Smooth cubic Bezier edges.
		for (const auto& edge : layoutRes.edges)
		{
			const WbMindMapNode* child = WbMindMapEngine::FindNode(localCopy, edge.childId);
			const WbColor ec = child ? child->color : WbColor::Blue();
			br->SetColor(ToD2D(ec, 0.85f * obj.opacity));

			ComPtr<ID2D1PathGeometry> geo;
			if (SUCCEEDED(factory->CreatePathGeometry(&geo)) && geo)
			{
				ComPtr<ID2D1GeometrySink> sink;
				if (SUCCEEDED(geo->Open(&sink)) && sink)
				{
					sink->BeginFigure(ToD2DPt(edge.p0), D2D1_FIGURE_BEGIN_HOLLOW);
					sink->AddBezier(D2D1::BezierSegment(ToD2DPt(edge.c1), ToD2DPt(edge.c2), ToD2DPt(edge.p3)));
					sink->EndFigure(D2D1_FIGURE_END_OPEN);
					if (SUCCEEDED(sink->Close()))
					{
						rt->DrawGeometry(geo.Get(), br.Get(), 2.6f);
					}
				}
			}
		}

		// Rounded themed nodes + fold badges (+/-).
		ComPtr<IDWriteTextFormat> nodeFmt = CreateUiFormat(14.0f, true);
		ComPtr<IDWriteTextFormat> badgeFmt = CreateUiFormat(12.0f, true);
		for (WbId nid : layoutRes.visibleNodeIds)
		{
			const WbMindMapNode* node = WbMindMapEngine::FindNode(localCopy, nid);
			if (!node) continue;
			const D2D1_RECT_F nr = ToD2DRect(node->rect);
			const bool isRoot = (node->id == localCopy.rootId);
			const float rad = isRoot ? 12.0f : 9.0f;

			DrawShadowRoundRect(rt, nr, rad, 1.0f, 0.16f * obj.opacity);
			br->SetColor(ToD2D(node->color, obj.opacity));
			rt->FillRoundedRectangle(D2D1::RoundedRect(nr, rad, rad), br.Get());

			br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, (isRoot ? 0.45f : 0.25f) * obj.opacity));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(nr, rad, rad), br.Get(), isRoot ? 2.0f : 1.0f);

			if (nid != hideNodeId && nodeFmt && !node->text.empty())
			{
				const std::wstring wt = Utf8ToWide(node->text);
				br->SetColor(ToD2D(node->textColor, obj.opacity));
				rt->DrawText(wt.c_str(), static_cast<UINT32>(wt.size()), nodeFmt.Get(), nr, br.Get(),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}

			// Fold badge +/- when node has children.
			const auto children = FindMindMapChildren(localCopy, node->id);
			if (!children.empty() && !isRoot)
			{
				const D2D1_POINT_2F bc = (localCopy.layout == WbMindMapLayout::OrgChartDown)
					? D2D1::Point2F((nr.left + nr.right) * 0.5f, nr.bottom + 1.0f)
					: D2D1::Point2F(node->rect.CenterX() < 0.0f ? nr.left - 1.0f : nr.right + 1.0f, (nr.top + nr.bottom) * 0.5f);
				br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, obj.opacity));
				rt->FillEllipse(D2D1::Ellipse(bc, 8.5f, 8.5f), br.Get());
				br->SetColor(ToD2D(node->color, obj.opacity));
				rt->DrawEllipse(D2D1::Ellipse(bc, 8.5f, 8.5f), br.Get(), 1.5f);
				if (badgeFmt)
				{
					const wchar_t* sym = node->collapsed ? L"+" : L"-";
					rt->DrawText(sym, 1, badgeFmt.Get(),
						D2D1::RectF(bc.x - 8.0f, bc.y - 8.0f, bc.x + 8.0f, bc.y + 8.0f), br.Get());
				}
			}
		}
	}

	void WbRenderer::DrawMaskObject(CacheContext& cache, const WbObject& obj)
	{
		if (!cache.rt) return;
		const WbRect r = obj.localBounds.Normalized();
		if (r.Empty()) return;

		ID2D1Bitmap* bmp = GetOrCreateMaskBitmap(cache, obj.id, obj.mask);
		if (bmp)
		{
			cache.rt->DrawBitmap(bmp, ToD2DRect(r), obj.opacity, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
		}
		else
		{
			ComPtr<ID2D1SolidColorBrush> br;
			if (SUCCEEDED(cache.rt->CreateSolidColorBrush(ToD2D(obj.mask.color, obj.opacity), &br)) && br)
			{
				cache.rt->FillRectangle(ToD2DRect(r), br.Get());
			}
		}

		// Subtle border frame and label badge if mostly covered.
		const float revealed = WbScratchMask::RevealedRatio(obj.mask);
		ComPtr<ID2D1SolidColorBrush> br;
		if (SUCCEEDED(cache.rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.35f * obj.opacity), &br)) && br)
		{
			ComPtr<ID2D1StrokeStyle> dash = CreateStrokeStyle(cache.rt, true, false, 6.0f, 4.0f);
			cache.rt->DrawRectangle(ToD2DRect(r), br.Get(), 1.4f, dash.Get());
			if (revealed < 0.7f && !obj.mask.label.empty())
			{
				ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(15.0f, true);
				if (fmt)
				{
					const std::wstring wlabel = Utf8ToWide(obj.mask.label);
					br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.85f * (1.0f - revealed) * obj.opacity));
					cache.rt->DrawText(wlabel.c_str(), static_cast<UINT32>(wlabel.size()), fmt.Get(), ToD2DRect(r), br.Get());
				}
			}
		}
	}

	void WbRenderer::DrawObject(
		CacheContext& cache, const WbDocument& doc, const WbObject& obj,
		WbId hideTextObjectId, WbId hideMindMapNodeId)
	{
		if (!cache.rt || obj.hidden || obj.kind == WbObjectKind::Group) return;

		D2D1_MATRIX_3X2_F prevXf{};
		cache.rt->GetTransform(&prevXf);
		cache.rt->SetTransform(ToD2DMatrix(obj.transform) * prevXf);

		switch (obj.kind)
		{
		case WbObjectKind::StrokeGroup:
			for (const auto& s : obj.strokes)
			{
				DrawStroke(cache.rt, s, obj.opacity);
			}
			break;
		case WbObjectKind::Shape:
			DrawShape(cache.rt, obj.shape, obj.localBounds, obj.opacity);
			break;
		case WbObjectKind::Image:
			DrawImageObject(cache, doc, obj);
			break;
		case WbObjectKind::Text:
			DrawTextObject(cache.rt, obj, false, obj.id == hideTextObjectId);
			break;
		case WbObjectKind::StickyNote:
			DrawTextObject(cache.rt, obj, true, obj.id == hideTextObjectId);
			break;
		case WbObjectKind::MindMap:
			DrawMindMapObject(cache.rt, obj, obj.id == hideTextObjectId ? hideMindMapNodeId : kWbInvalidId);
			break;
		case WbObjectKind::Mask:
			DrawMaskObject(cache, obj);
			break;
		case WbObjectKind::Group:
		default:
			break;
		}

		cache.rt->SetTransform(prevXf);
	}

	void WbRenderer::RenderPageContent(
		ID2D1RenderTarget* rt,
		const WbDocument& doc,
		std::size_t pageIndex,
		D2D1_RECT_F targetRect,
		const WbViewport& viewport,
		float dpiScale,
		bool includeBackground,
		bool includePattern,
		WbId hideTextObjectId,
		WbId hideMindMapNodeId)
	{
		if (!rt || pageIndex >= doc.pages.size()) return;
		const WbPage& page = doc.pages[pageIndex];

		if (cachedTarget_ != rt)
		{
			InvalidateDeviceResources();
			cachedTarget_ = rt;
		}

		CacheContext cache;
		cache.rt = rt;
		cache.imageCache = &imageCache_;
		cache.maskCache = &maskCache_;

		rt->PushAxisAlignedClip(targetRect, D2D1_ANTIALIAS_MODE_ALIASED);

		if (includeBackground)
		{
			ComPtr<ID2D1SolidColorBrush> bgBrush;
			if (SUCCEEDED(rt->CreateSolidColorBrush(ToD2D(page.bgColor), &bgBrush)) && bgBrush)
			{
				rt->FillRectangle(targetRect, bgBrush.Get());
			}
			if (const WbAsset* bgAsset = FindAsset(doc, page.bgImageAssetId))
			{
				if (ID2D1Bitmap* bgBmp = GetOrCreateAssetBitmap(cache, *bgAsset))
				{
					rt->DrawBitmap(bgBmp, targetRect, std::clamp(page.bgImageOpacity, 0.0f, 1.0f),
						D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
				}
			}
		}

		if (includePattern && page.pattern != WbExtendedPattern::Blank)
		{
			// Convert Interaction WbViewport (screen = world * zoom + pan) to Patterns world center.
			const float cx = (targetRect.left + targetRect.right) * 0.5f;
			const float cy = (targetRect.top + targetRect.bottom) * 0.5f;
			const double z = (std::max)(static_cast<double>(viewport.zoom), 0.05);
			WbPatternRenderParams pp;
			pp.viewRect = targetRect;
			pp.panX = (static_cast<double>(cx) - viewport.panX) / z;
			pp.panY = (static_cast<double>(cy) - viewport.panY) / z;
			pp.zoom = viewport.zoom;
			pp.dpiScale = dpiScale;
			pp.bgColor = page.bgColor;
			pp.patternColor = page.patternColor;
			pp.pattern = page.pattern;
			DrawBackgroundPattern(rt, dwriteFactory_.Get(), pp);
		}

		// Sort objects by zOrder without mutating doc.
		std::vector<const WbObject*> sorted;
		sorted.reserve(page.objects.size());
		for (const auto& o : page.objects) sorted.push_back(&o);
		std::stable_sort(sorted.begin(), sorted.end(), [](const WbObject* a, const WbObject* b) {
			return a->zOrder < b->zOrder;
		});

		D2D1_MATRIX_3X2_F oldXf{};
		rt->GetTransform(&oldXf);
		rt->SetTransform(ViewportMatrix(viewport) * oldXf);
		for (const WbObject* o : sorted)
		{
			DrawObject(cache, doc, *o, hideTextObjectId, hideMindMapNodeId);
		}
		rt->SetTransform(oldXf);

		rt->PopAxisAlignedClip();
	}

	WbPixelBuffer WbRenderer::RenderPageToPixelBuffer(
		const WbDocument& doc,
		std::size_t pageIndex,
		const WbExportOptions& options)
	{
		WbPixelBuffer result;
		if (pageIndex >= doc.pages.size()) return result;
		if (!EnsureFactories()) return result;

		const int scale = std::clamp(options.scale, 1, 4);
		const int w = (std::max)(1, options.baseWidth * scale);
		const int h = (std::max)(1, options.baseHeight * scale);
		if (w > 16384 || h > 16384) return result;

		ComPtr<IWICBitmap> wicBmp;
		if (FAILED(wicFactory_->CreateBitmap(
			static_cast<UINT>(w), static_cast<UINT>(h),
			GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &wicBmp)) || !wicBmp)
		{
			return result;
		}

		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
			96.0f, 96.0f);
		ComPtr<ID2D1RenderTarget> rt;
		HRESULT hr = d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &rt);
		if (FAILED(hr) || !rt)
		{
			props.type = D2D1_RENDER_TARGET_TYPE_SOFTWARE;
			hr = d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &rt);
			if (FAILED(hr) || !rt) return result;
		}

		// Local bitmap caches bound to this temporary WIC render target (never disturbs live caches).
		std::unordered_map<WbId, CachedBitmap> localImages;
		std::unordered_map<WbId, CachedMask> localMasks;
		CacheContext cache{ rt.Get(), &localImages, &localMasks };

		const WbPage& page = doc.pages[pageIndex];
		const float margin = static_cast<float>((std::max)(0, options.marginPx) * scale);
		WbViewport vp;
		if (!options.sourceWorldBounds.Empty())
		{
			vp.FitBounds(options.sourceWorldBounds, static_cast<float>(w), static_cast<float>(h), margin);
		}
		else
		{
			vp.LoadFromPage(page);
			vp.zoom *= static_cast<float>(scale);
			vp.panX *= static_cast<double>(scale);
			vp.panY *= static_cast<double>(scale);
		}

		const D2D1_RECT_F fullRect = D2D1::RectF(0.0f, 0.0f, static_cast<float>(w), static_cast<float>(h));
		rt->BeginDraw();
		rt->Clear(options.includeBackground ? ToD2D(page.bgColor) : D2D1::ColorF(0, 0, 0, 0));

		if (options.includeBackground)
		{
			if (const WbAsset* bgAsset = FindAsset(doc, page.bgImageAssetId))
			{
				if (ID2D1Bitmap* bgBmp = GetOrCreateAssetBitmap(cache, *bgAsset))
				{
					rt->DrawBitmap(bgBmp, fullRect, std::clamp(page.bgImageOpacity, 0.0f, 1.0f),
						D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
				}
			}
		}

		if (options.includePattern && page.pattern != WbExtendedPattern::Blank)
		{
			const float cx = static_cast<float>(w) * 0.5f;
			const float cy = static_cast<float>(h) * 0.5f;
			const double z = (std::max)(static_cast<double>(vp.zoom), 0.05);
			WbPatternRenderParams pp;
			pp.viewRect = fullRect;
			pp.panX = (static_cast<double>(cx) - vp.panX) / z;
			pp.panY = (static_cast<double>(cy) - vp.panY) / z;
			pp.zoom = vp.zoom;
			pp.dpiScale = static_cast<float>(scale);
			pp.bgColor = page.bgColor;
			pp.patternColor = page.patternColor;
			pp.pattern = page.pattern;
			DrawBackgroundPattern(rt.Get(), dwriteFactory_.Get(), pp);
		}

		std::vector<const WbObject*> sorted;
		sorted.reserve(page.objects.size());
		for (const auto& o : page.objects) sorted.push_back(&o);
		std::stable_sort(sorted.begin(), sorted.end(), [](const WbObject* a, const WbObject* b) {
			return a->zOrder < b->zOrder;
		});

		rt->SetTransform(ViewportMatrix(vp));
		for (const WbObject* o : sorted)
		{
			DrawObject(cache, doc, *o, kWbInvalidId, kWbInvalidId);
		}
		rt->SetTransform(D2D1::Matrix3x2F::Identity());

		if (FAILED(rt->EndDraw()))
		{
			return result;
		}

		WICRect lockRect{ 0, 0, w, h };
		ComPtr<IWICBitmapLock> lock;
		if (FAILED(wicBmp->Lock(&lockRect, WICBitmapLockRead, &lock)) || !lock) return result;
		UINT cbBuf = 0;
		BYTE* pbBuf = nullptr;
		UINT stride = 0;
		if (FAILED(lock->GetStride(&stride)) || FAILED(lock->GetDataPointer(&cbBuf, &pbBuf)) || !pbBuf)
		{
			return result;
		}
		const std::size_t rowBytes = static_cast<std::size_t>(w) * 4u;
		std::vector<std::uint8_t> bgra(rowBytes * static_cast<std::size_t>(h));
		for (int y = 0; y < h; ++y)
		{
			std::memcpy(bgra.data() + static_cast<std::size_t>(y) * rowBytes,
				pbBuf + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride), rowBytes);
		}
		result = WbPixelBuffer::FromBgraBytes(w, h, bgra, true).ToStraight();
		return result;
	}

	std::vector<WbContextActionButton> WbRenderer::ComputeContextBarButtons(
		const WbOverlayState& state, D2D1_RECT_F canvasRect, float dpiScale)
	{
		std::vector<WbContextActionButton> buttons;
		if (!state.store || !state.interaction || !state.interaction->HasSelection()) return buttons;
		if (state.interaction->DragMode() == WbDragMode::Move ||
			state.interaction->DragMode() == WbDragMode::Resize ||
			state.interaction->DragMode() == WbDragMode::Rotate)
		{
			return buttons;
		}

		const WbRect wb = state.interaction->GetSelectionWorldBounds(*state.store);
		if (wb.Empty()) return buttons;
		const WbRect sb = state.interaction->Viewport().WorldRectToScreen(wb);

		const bool isLocked = state.interaction->SelectionContainsLocked(*state.store);
		const bool isInf = state.interaction->SelectionIsSingleInfiniteClone(*state.store);
		const bool isGrouped = state.interaction->SelectionIsGrouped(*state.store);
		const bool multi = state.interaction->SelectedIds().size() >= 2;

		struct Spec { WbContextAction a; const wchar_t* label; float w; bool active; bool danger; };
		std::vector<Spec> specs;
		specs.push_back({ WbContextAction::Clone, L"\u590d\u5236", 42.0f, false, false });          // 复制
		specs.push_back({ WbContextAction::ToggleInfiniteClone, L"\u221e\u514b\u9686", 54.0f, isInf, false }); // ∞克隆
		if (multi || isGrouped)
		{
			specs.push_back({ WbContextAction::GroupToggle, isGrouped ? L"\u89e3\u7ec4" : L"\u7ec4\u5408", 44.0f, isGrouped, false }); // 解组/组合
		}
		specs.push_back({ WbContextAction::LockToggle, isLocked ? L"\u89e3\u9501" : L"\u9501\u5b9a", 44.0f, isLocked, false }); // 解锁/锁定
		specs.push_back({ WbContextAction::BringFront, L"\u7f6e\u9876", 42.0f, false, false });     // 置顶
		specs.push_back({ WbContextAction::SendBack, L"\u7f6e\u5e95", 42.0f, false, false });       // 置底
		if (multi)
		{
			specs.push_back({ WbContextAction::AlignLeft, L"\u5de6\u9f50", 42.0f, false, false });     // 左齐
			specs.push_back({ WbContextAction::AlignCenterX, L"\u5c45\u4e2d", 42.0f, false, false });  // 居中
		}
		specs.push_back({ WbContextAction::AddMask, L"\u8499\u5c42", 42.0f, false, false });        // 蒙层
		specs.push_back({ WbContextAction::Delete, L"\u5220\u9664", 42.0f, false, true });          // 删除

		const float s = (std::max)(dpiScale, 0.75f);
		const float gap = 4.0f * s;
		const float pad = 5.0f * s;
		const float barH = 34.0f * s;
		float totalW = pad * 2.0f - gap;
		for (const auto& sp : specs) totalW += sp.w * s + gap;

		float barX = sb.CenterX() - totalW * 0.5f;
		barX = std::clamp(barX, canvasRect.left + 8.0f * s, (std::max)(canvasRect.left + 8.0f * s, canvasRect.right - totalW - 8.0f * s));
		float barY = sb.Top() - barH - 42.0f * s; // Above rotation handle.
		if (barY < canvasRect.top + 8.0f * s)
		{
			barY = (std::min)(sb.Bottom() + 14.0f * s, canvasRect.bottom - barH - 8.0f * s);
		}

		float x = barX + pad;
		for (const auto& sp : specs)
		{
			const float bw = sp.w * s;
			buttons.push_back({ sp.a, D2D1::RectF(x, barY + pad, x + bw, barY + barH - pad), sp.label, sp.active, sp.danger });
			x += bw + gap;
		}
		return buttons;
	}

	WbContextAction WbRenderer::HitTestContextBar(
		const WbOverlayState& state, D2D1_RECT_F canvasRect, WbVec2 screenPt, float dpiScale)
	{
		for (const auto& btn : ComputeContextBarButtons(state, canvasRect, dpiScale))
		{
			if (RectContainsPt(btn.rect, screenPt)) return btn.action;
		}
		return WbContextAction::None;
	}

	D2D1_RECT_F WbRenderer::ComputeDrawerRect(
		D2D1_RECT_F canvasRect, bool onLeft, bool open, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		const float w = open ? 188.0f * s : 32.0f * s;
		if (onLeft)
		{
			return D2D1::RectF(canvasRect.left, canvasRect.top, canvasRect.left + w, canvasRect.bottom);
		}
		return D2D1::RectF(canvasRect.right - w, canvasRect.top, canvasRect.right, canvasRect.bottom);
	}

	WbDrawerHit WbRenderer::HitTestPageDrawer(
		const WbOverlayState& state, D2D1_RECT_F canvasRect, WbVec2 screenPt, float dpiScale)
	{
		WbDrawerHit hit;
		if (!state.store) return hit;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F dr = ComputeDrawerRect(canvasRect, state.pageDrawerOnLeft, state.pageDrawerOpen, s);
		if (!RectContainsPt(dr, screenPt)) return hit;

		if (!state.pageDrawerOpen)
		{
			hit.action = WbDrawerAction::ToggleDrawer;
			return hit;
		}

		// Header close button.
		const D2D1_RECT_F closeBtn{ dr.right - 30.0f * s, dr.top + 8.0f * s, dr.right - 8.0f * s, dr.top + 30.0f * s };
		if (RectContainsPt(closeBtn, screenPt))
		{
			hit.action = WbDrawerAction::CloseDrawer;
			return hit;
		}

		// Bottom footer buttons: +, Dup, Up, Dn, Del
		const float footH = 42.0f * s;
		const float footTop = dr.bottom - footH;
		if (screenPt.y >= footTop)
		{
			const float bw = (dr.right - dr.left - 16.0f * s) / 5.0f;
			const int idx = std::clamp(static_cast<int>((screenPt.x - dr.left - 8.0f * s) / (std::max)(bw, 1.0f)), 0, 4);
			constexpr std::array<WbDrawerAction, 5> acts{
				WbDrawerAction::AddPage,
				WbDrawerAction::DuplicatePage,
				WbDrawerAction::MoveUp,
				WbDrawerAction::MoveDown,
				WbDrawerAction::DeletePage
			};
			hit.action = acts[static_cast<std::size_t>(idx)];
			hit.pageIndex = state.store->ActivePageIndex();
			return hit;
		}

		// Page thumbnail cards.
		const float listTop = dr.top + 40.0f * s;
		if (screenPt.y >= listTop && screenPt.y < footTop)
		{
			const float cardH = 92.0f * s;
			const float gap = 10.0f * s;
			const float relY = screenPt.y - listTop + state.pageDrawerScrollY;
			if (relY >= 0.0f)
			{
				const std::size_t idx = static_cast<std::size_t>(relY / (cardH + gap));
				if (idx < state.store->PageCount())
				{
					hit.action = WbDrawerAction::SelectPage;
					hit.pageIndex = idx;
				}
			}
		}
		return hit;
	}

	D2D1_RECT_F WbRenderer::ComputeTimerHudRect(WbVec2 pos, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		return D2D1::RectF(pos.x, pos.y, pos.x + 250.0f * s, pos.y + 150.0f * s);
	}

	WbHudButton WbRenderer::HitTestTimerHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeTimerHudRect(pos, s);
		if (!RectContainsPt(r, pt)) return WbHudButton::None;
		if (RectContainsPt(D2D1::RectF(r.right - 28.0f * s, r.top + 4.0f * s, r.right - 4.0f * s, r.top + 28.0f * s), pt))
			return WbHudButton::Close;
		if (pt.y <= r.top + 30.0f * s) return WbHudButton::HeaderDrag;
		const float by = r.bottom - 38.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 32.0f * s) / 4.0f;
			if (pt.x < x0 + bw) return WbHudButton::TimerToggle;
			if (pt.x < x0 + bw * 2.0f + 4.0f * s) return WbHudButton::TimerReset;
			if (pt.x < x0 + bw * 3.0f + 8.0f * s) return WbHudButton::TimerAddMinute;
			return WbHudButton::TimerToggleMode;
		}
		return WbHudButton::None;
	}

	D2D1_RECT_F WbRenderer::ComputeRollCallHudRect(WbVec2 pos, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		return D2D1::RectF(pos.x, pos.y, pos.x + 276.0f * s, pos.y + 188.0f * s);
	}

	WbHudButton WbRenderer::HitTestRollCallHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeRollCallHudRect(pos, s);
		if (!RectContainsPt(r, pt)) return WbHudButton::None;
		if (RectContainsPt(D2D1::RectF(r.right - 28.0f * s, r.top + 4.0f * s, r.right - 4.0f * s, r.top + 28.0f * s), pt))
			return WbHudButton::Close;
		if (pt.y <= r.top + 30.0f * s) return WbHudButton::HeaderDrag;
		const float by = r.bottom - 38.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 28.0f * s) / 3.0f;
			if (pt.x < x0 + bw) return WbHudButton::RollDraw1;
			if (pt.x < x0 + bw * 2.0f + 4.0f * s) return WbHudButton::RollDraw3;
			return WbHudButton::RollReset;
		}
		return WbHudButton::None;
	}

	D2D1_RECT_F WbRenderer::ComputeDiceHudRect(WbVec2 pos, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		return D2D1::RectF(pos.x, pos.y, pos.x + 278.0f * s, pos.y + 188.0f * s);
	}

	WbHudButton WbRenderer::HitTestDiceHud(WbVec2 pos, WbVec2 pt, float dpiScale) noexcept
	{
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeDiceHudRect(pos, s);
		if (!RectContainsPt(r, pt)) return WbHudButton::None;
		if (RectContainsPt(D2D1::RectF(r.right - 28.0f * s, r.top + 4.0f * s, r.right - 4.0f * s, r.top + 28.0f * s), pt))
			return WbHudButton::Close;
		if (pt.y <= r.top + 30.0f * s) return WbHudButton::HeaderDrag;
		const float by = r.bottom - 38.0f * s;
		if (pt.y >= by && pt.y <= r.bottom - 8.0f * s)
		{
			const float x0 = r.left + 10.0f * s;
			const float bw = (r.right - r.left - 32.0f * s) / 4.0f;
			if (pt.x < x0 + bw) return WbHudButton::DiceRoll;
			if (pt.x < x0 + bw * 2.0f + 4.0f * s) return WbHudButton::DiceMinus;
			if (pt.x < x0 + bw * 3.0f + 8.0f * s) return WbHudButton::DicePlus;
			return WbHudButton::LotDraw;
		}
		return WbHudButton::None;
	}

	void WbRenderer::DrawSelectionAndOverlays(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state)
	{
		if (!rt || !state.store || !state.interaction) return;
		const WbViewport& vp = state.interaction->Viewport();
		const float s = (std::max)(dpiScale, 0.75f);

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.18f, 0.50f, 0.93f, 1.0f), &br)) || !br) return;

		// Live drawing previews in world space.
		if (state.liveStroke || state.hasLiveShapePreview || state.hasLiveMaskRectPreview)
		{
			D2D1_MATRIX_3X2_F prev{};
			rt->GetTransform(&prev);
			rt->SetTransform(ViewportMatrix(vp) * prev);
			if (state.liveStroke) DrawStroke(rt, *state.liveStroke, 1.0f);
			if (state.hasLiveShapePreview) DrawShape(rt, state.liveShape, state.liveShapeBounds, 0.9f);
			if (state.hasLiveMaskRectPreview)
			{
				const D2D1_RECT_F mr = ToD2DRect(state.liveMaskRect);
				br->SetColor(D2D1::ColorF(0.36f, 0.39f, 0.45f, 0.65f));
				rt->FillRectangle(mr, br.Get());
				br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.9f));
				ComPtr<ID2D1StrokeStyle> ds = CreateStrokeStyle(rt, true, false, 6.0f, 4.0f);
				rt->DrawRectangle(mr, br.Get(), 1.5f / (std::max)(vp.zoom, 0.1f), ds.Get());
			}
			rt->SetTransform(prev);
		}

		// Smart snap guides (magenta for object align, cyan for grid snap).
		ComPtr<ID2D1StrokeStyle> guideDash = CreateStrokeStyle(rt, true, false, 5.0f, 4.0f);
		for (const auto& g : state.interaction->ActiveSnapGuides())
		{
			br->SetColor(g.isGrid
				? D2D1::ColorF(0.02f, 0.71f, 0.83f, 0.88f)
				: D2D1::ColorF(0.93f, 0.28f, 0.60f, 0.92f));
			if (g.vertical)
			{
				const WbVec2 a = vp.WorldToScreen({ g.position, g.spanStart });
				const WbVec2 b = vp.WorldToScreen({ g.position, g.spanEnd });
				rt->DrawLine(ToD2DPt(a), ToD2DPt(b), br.Get(), 1.25f * s, guideDash.Get());
			}
			else
			{
				const WbVec2 a = vp.WorldToScreen({ g.spanStart, g.position });
				const WbVec2 b = vp.WorldToScreen({ g.spanEnd, g.position });
				rt->DrawLine(ToD2DPt(a), ToD2DPt(b), br.Get(), 1.25f * s, guideDash.Get());
			}
		}

		// Selection bounding box + 8 resize handles + rotation handle.
		if (state.interaction->HasSelection())
		{
			const WbOrientedBox ob = state.interaction->GetSelectionOrientedBox(*state.store);
			const bool locked = state.interaction->SelectionContainsLocked(*state.store);
			const bool inf = state.interaction->SelectionIsSingleInfiniteClone(*state.store);
			const D2D1_COLOR_F boxCol = locked
				? D2D1::ColorF(0.92f, 0.45f, 0.14f, 0.92f)
				: D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.96f);

			if (ob.valid)
			{
				std::vector<WbVec2> screenCorners;
				screenCorners.reserve(4);
				for (const auto& c : ob.corners) screenCorners.push_back(vp.WorldToScreen(c));
				br->SetColor(boxCol);
				ComPtr<ID2D1StrokeStyle> selStyle = CreateStrokeStyle(rt, locked, false, 4.0f, 3.0f);
				DrawPolygonGeometry(rt, screenCorners, true, nullptr, br.Get(), 1.6f * s, selStyle.Get());

				if (!locked)
				{
					const auto handles = state.interaction->GetActiveHandles(*state.store);
					// Top center to rotate knob stem.
					const D2D1_POINT_2F topMid = ToD2DPt(handles[1].screenPos); // N
					const D2D1_POINT_2F rotPt = ToD2DPt(handles[8].screenPos);  // Rotate
					br->SetColor(boxCol);
					rt->DrawLine(topMid, rotPt, br.Get(), 1.35f * s);

					const float hr = 4.5f * s;
					for (std::size_t i = 0; i < 8; ++i)
					{
						const D2D1_POINT_2F hp = ToD2DPt(handles[i].screenPos);
						br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
						rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hp.x - hr, hp.y - hr, hp.x + hr, hp.y + hr), 2.0f * s, 2.0f * s), br.Get());
						br->SetColor(boxCol);
						rt->DrawRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(hp.x - hr, hp.y - hr, hp.x + hr, hp.y + hr), 2.0f * s, 2.0f * s), br.Get(), 1.4f * s);
					}
					// Rotation knob.
					br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f));
					rt->FillEllipse(D2D1::Ellipse(rotPt, 6.0f * s, 6.0f * s), br.Get());
					br->SetColor(boxCol);
					rt->DrawEllipse(D2D1::Ellipse(rotPt, 6.0f * s, 6.0f * s), br.Get(), 1.6f * s);
				}

				if (inf)
				{
					const D2D1_RECT_F badge{ screenCorners[1].x - 10.0f * s, screenCorners[1].y - 22.0f * s,
						screenCorners[1].x + 18.0f * s, screenCorners[1].y - 2.0f * s };
					ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(13.0f * s, true);
					DrawMiniButton(rt, br.Get(), fmt.Get(), badge, L"\u221e",
						D2D1::ColorF(0.49f, 0.23f, 0.93f, 0.95f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
				}
			}
		}

		// Marquee selection rectangle.
		if (state.interaction->IsMarqueeActive())
		{
			const WbRect sr = vp.WorldRectToScreen(state.interaction->MarqueeWorldRect());
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.14f));
			rt->FillRectangle(ToD2DRect(sr), br.Get());
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.90f));
			ComPtr<ID2D1StrokeStyle> ds = CreateStrokeStyle(rt, true, false, 4.0f, 3.0f);
			rt->DrawRectangle(ToD2DRect(sr), br.Get(), 1.3f * s, ds.Get());
		}

		// Freehand lasso polygon.
		if (state.interaction->IsLassoActive() && state.interaction->LassoWorldPolygon().size() >= 2)
		{
			std::vector<WbVec2> spts;
			spts.reserve(state.interaction->LassoWorldPolygon().size());
			for (const auto& p : state.interaction->LassoWorldPolygon()) spts.push_back(vp.WorldToScreen(p));
			ComPtr<ID2D1SolidColorBrush> fillBr;
			rt->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.71f, 0.83f, 0.12f), &fillBr);
			br->SetColor(D2D1::ColorF(0.02f, 0.71f, 0.83f, 0.95f));
			ComPtr<ID2D1StrokeStyle> ds = CreateStrokeStyle(rt, true, true, 5.0f, 4.0f);
			DrawPolygonGeometry(rt, spts, true, fillBr.Get(), br.Get(), 1.8f * s, ds.Get());
		}

		// Floating contextual action bar.
		DrawContextActionBar(rt, canvasRect, dpiScale, state);
	}

	void WbRenderer::DrawContextActionBar(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state)
	{
		const auto btns = ComputeContextBarButtons(state, canvasRect, dpiScale);
		if (btns.empty() || !rt) return;

		const float s = (std::max)(dpiScale, 0.75f);
		D2D1_RECT_F bar = btns.front().rect;
		bar.right = btns.back().rect.right;
		bar.left -= 5.0f * s;
		bar.right += 5.0f * s;
		bar.top -= 5.0f * s;
		bar.bottom += 5.0f * s;

		DrawShadowRoundRect(rt, bar, 9.0f * s, s, 0.25f);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.14f, 0.19f, 0.94f), &br)) || !br) return;
		rt->FillRoundedRectangle(D2D1::RoundedRect(bar, 9.0f * s, 9.0f * s), br.Get());
		br->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(bar, 9.0f * s, 9.0f * s), br.Get(), 1.0f);

		ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(11.5f * s, false);
		for (const auto& b : btns)
		{
			D2D1_COLOR_F bg = D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.08f);
			D2D1_COLOR_F fg = D2D1::ColorF(0.95f, 0.97f, 0.99f, 1.0f);
			if (b.active)
			{
				bg = D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.92f);
			}
			else if (b.danger)
			{
				bg = D2D1::ColorF(0.86f, 0.22f, 0.22f, 0.35f);
				fg = D2D1::ColorF(1.0f, 0.80f, 0.80f, 1.0f);
			}
			DrawMiniButton(rt, br.Get(), fmt.Get(), b.rect, b.label, bg, fg, 6.0f * s);
		}
	}

	void WbRenderer::DrawSubjectTools(
		ID2D1RenderTarget* rt, const WbViewport& vp, float dpiScale, const WbOverlayState& state)
	{
		if (!rt) return;
		const float s = (std::max)(dpiScale, 0.75f);
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 0.8f), &br)) || !br) return;
		ComPtr<IDWriteTextFormat> tickFmt = CreateUiFormat(10.5f * s, true);

		// Ruler.
		if (state.ruler && state.ruler->visible)
		{
			const auto wc = state.ruler->Corners();
			std::vector<WbVec2> sc;
			for (const auto& p : wc) sc.push_back(vp.WorldToScreen(p));
			ComPtr<ID2D1SolidColorBrush> fillBr;
			rt->CreateSolidColorBrush(D2D1::ColorF(0.96f, 0.98f, 1.0f, 0.84f), &fillBr);
			br->SetColor(D2D1::ColorF(0.24f, 0.36f, 0.52f, 0.78f));
			DrawPolygonGeometry(rt, sc, true, fillBr.Get(), br.Get(), 1.6f * s, nullptr);

			const auto ticks = state.ruler->GenerateTicks(true);
			for (const auto& t : ticks)
			{
				const WbVec2 a = vp.WorldToScreen(t.a);
				const WbVec2 b = vp.WorldToScreen(t.b);
				br->SetColor(t.major ? D2D1::ColorF(0.10f, 0.16f, 0.25f, 0.92f) : D2D1::ColorF(0.22f, 0.29f, 0.39f, 0.65f));
				rt->DrawLine(ToD2DPt(a), ToD2DPt(b), br.Get(), (t.major ? 1.4f : 0.9f) * s);
				if (t.major && !t.label.empty() && tickFmt)
				{
					const WbVec2 lp = b + (b - a).Normalized() * (10.0f * s);
					const std::wstring wl = Utf8ToWide(t.label);
					rt->DrawText(wl.c_str(), static_cast<UINT32>(wl.size()), tickFmt.Get(),
						D2D1::RectF(lp.x - 14.0f * s, lp.y - 8.0f * s, lp.x + 14.0f * s, lp.y + 8.0f * s), br.Get());
				}
			}
			const WbVec2 ctr = vp.WorldToScreen(state.ruler->Center());
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.80f));
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(ctr), 5.0f * s, 5.0f * s), br.Get());
		}

		// SetSquare (with triangular inner cutout via alternate fill!).
		if (state.setSquare && state.setSquare->visible)
		{
			const auto outerW = state.setSquare->Vertices();
			const auto innerW = state.setSquare->InnerCutoutVertices();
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
						sink->BeginFigure(ToD2DPt(vp.WorldToScreen(outerW[0])), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(ToD2DPt(vp.WorldToScreen(outerW[1])));
						sink->AddLine(ToD2DPt(vp.WorldToScreen(outerW[2])));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);

						sink->BeginFigure(ToD2DPt(vp.WorldToScreen(innerW[0])), D2D1_FIGURE_BEGIN_FILLED);
						sink->AddLine(ToD2DPt(vp.WorldToScreen(innerW[1])));
						sink->AddLine(ToD2DPt(vp.WorldToScreen(innerW[2])));
						sink->EndFigure(D2D1_FIGURE_END_CLOSED);

						if (SUCCEEDED(sink->Close()))
						{
							br->SetColor(D2D1::ColorF(0.84f, 0.94f, 0.98f, 0.72f));
							rt->FillGeometry(geo.Get(), br.Get());
							br->SetColor(D2D1::ColorF(0.11f, 0.44f, 0.62f, 0.88f));
							rt->DrawGeometry(geo.Get(), br.Get(), 1.5f * s);
						}
					}
				}
			}
			for (const auto& t : state.setSquare->GenerateTicks())
			{
				br->SetColor(D2D1::ColorF(0.08f, 0.25f, 0.36f, 0.85f));
				rt->DrawLine(ToD2DPt(vp.WorldToScreen(t.a)), ToD2DPt(vp.WorldToScreen(t.b)), br.Get(), (t.major ? 1.3f : 0.85f) * s);
			}
			if (tickFmt)
			{
				const auto degs = state.setSquare->AngleDegreesAtVertices();
				const WbVec2 ctr = vp.WorldToScreen(state.setSquare->Center());
				br->SetColor(D2D1::ColorF(0.06f, 0.24f, 0.36f, 0.92f));
				for (std::size_t i = 0; i < 3; ++i)
				{
					const WbVec2 vp0 = vp.WorldToScreen(outerW[i]);
					const WbVec2 p = vp0 + (ctr - vp0).Normalized() * (26.0f * s);
					wchar_t buf[16]{};
					std::swprintf(buf, 16, L"%.0f\u00b0", degs[i]);
					rt->DrawText(buf, static_cast<UINT32>(std::wcslen(buf)), tickFmt.Get(),
						D2D1::RectF(p.x - 18.0f * s, p.y - 10.0f * s, p.x + 18.0f * s, p.y + 10.0f * s), br.Get());
				}
			}
		}

		// Protractor (semi-circle + degree ticks + two rays + degree readout).
		if (state.protractor && state.protractor->visible)
		{
			const auto arcW = state.protractor->ArcPoints(72);
			std::vector<WbVec2> semi;
			semi.reserve(arcW.size());
			for (const auto& p : arcW) semi.push_back(vp.WorldToScreen(p));
			ComPtr<ID2D1SolidColorBrush> fillBr;
			rt->CreateSolidColorBrush(D2D1::ColorF(0.95f, 0.97f, 1.0f, 0.78f), &fillBr);
			br->SetColor(D2D1::ColorF(0.22f, 0.38f, 0.62f, 0.85f));
			DrawPolygonGeometry(rt, semi, true, fillBr.Get(), br.Get(), 1.6f * s, nullptr);

			for (const auto& t : state.protractor->GenerateDegreeTicks())
			{
				br->SetColor(t.major ? D2D1::ColorF(0.10f, 0.18f, 0.30f, 0.90f) : D2D1::ColorF(0.26f, 0.35f, 0.48f, 0.60f));
				rt->DrawLine(ToD2DPt(vp.WorldToScreen(t.a)), ToD2DPt(vp.WorldToScreen(t.b)), br.Get(), (t.major ? 1.3f : 0.8f) * s);
			}

			const WbVec2 c = vp.WorldToScreen(state.protractor->center);
			const WbVec2 rayA = vp.WorldToScreen(state.protractor->RayEndpointA());
			const WbVec2 rayB = vp.WorldToScreen(state.protractor->RayEndpointB());

			br->SetColor(D2D1::ColorF(0.93f, 0.28f, 0.60f, 0.95f));
			rt->DrawLine(ToD2DPt(c), ToD2DPt(rayA), br.Get(), 2.2f * s);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(rayA), 5.5f * s, 5.5f * s), br.Get());

			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f));
			rt->DrawLine(ToD2DPt(c), ToD2DPt(rayB), br.Get(), 2.2f * s);
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(rayB), 5.5f * s, 5.5f * s), br.Get());

			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(c), 4.5f * s, 4.5f * s), br.Get());

			const WbAngleMeasurement m = state.protractor->MeasureCurrentRays();
			wchar_t readout[64]{};
			std::swprintf(readout, 64, L"%.1f\u00b0 (%s)", m.acuteOrObtuseDeg, AngleClassLabel(m.classification));
			const D2D1_RECT_F pill{ c.x - 62.0f * s, c.y + 10.0f * s, c.x + 62.0f * s, c.y + 34.0f * s };
			ComPtr<IDWriteTextFormat> rFmt = CreateUiFormat(12.0f * s, true);
			DrawMiniButton(rt, br.Get(), rFmt.Get(), pill, readout,
				D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.90f), D2D1::ColorF(1, 1, 1, 1), 10.0f * s);
		}

		// Compass (pivot needle + hinge + pencil arm + live radius preview).
		if (state.compass && state.compass->visible)
		{
			const WbVec2 pvt = vp.WorldToScreen(state.compass->pivot);
			const WbVec2 sty = vp.WorldToScreen(state.compass->StylusPoint());
			const float sr = state.compass->radiusPx * vp.zoom;
			const WbVec2 mid = (pvt + sty) * 0.5f;
			const WbVec2 hinge{ mid.x, mid.y - (std::max)(85.0f * s, sr * 0.65f) };

			// Dashed circle radius guide.
			ComPtr<ID2D1StrokeStyle> dash = CreateStrokeStyle(rt, true, false, 5.0f, 4.0f);
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.45f));
			rt->DrawEllipse(D2D1::Ellipse(ToD2DPt(pvt), sr, sr), br.Get(), 1.2f * s, dash.Get());
			rt->DrawLine(ToD2DPt(pvt), ToD2DPt(sty), br.Get(), 1.2f * s, dash.Get());

			// Arms.
			br->SetColor(D2D1::ColorF(0.20f, 0.25f, 0.33f, 0.95f));
			rt->DrawLine(ToD2DPt(hinge), ToD2DPt(pvt), br.Get(), 4.2f * s);
			rt->DrawLine(ToD2DPt(hinge), ToD2DPt(sty), br.Get(), 4.2f * s);

			// Hinge knob.
			br->SetColor(D2D1::ColorF(0.32f, 0.38f, 0.48f, 1.0f));
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(hinge), 9.0f * s, 9.0f * s), br.Get());
			br->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(hinge), 3.5f * s, 3.5f * s), br.Get());

			// Pivot needle handle & stylus tip handle.
			br->SetColor(D2D1::ColorF(0.86f, 0.22f, 0.22f, 0.95f));
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(pvt), 6.0f * s, 6.0f * s), br.Get());
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f));
			rt->FillEllipse(D2D1::Ellipse(ToD2DPt(sty), 7.5f * s, 7.5f * s), br.Get());
			br->SetColor(D2D1::ColorF(1, 1, 1, 0.95f));
			rt->DrawEllipse(D2D1::Ellipse(ToD2DPt(sty), 7.5f * s, 7.5f * s), br.Get(), 1.5f * s);

			wchar_t rbuf[48]{};
			std::swprintf(rbuf, 48, L"r = %.1f cm", state.compass->RadiusCm());
			ComPtr<IDWriteTextFormat> rFmt = CreateUiFormat(11.5f * s, true);
			DrawMiniButton(rt, br.Get(), rFmt.Get(),
				D2D1::RectF(mid.x - 42.0f * s, mid.y - 24.0f * s, mid.x + 42.0f * s, mid.y - 2.0f * s),
				rbuf, D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.90f), D2D1::ColorF(1, 1, 1, 1), 8.0f * s);
		}
	}

	void WbRenderer::DrawCurtainOverlay(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbCurtain& curtain)
	{
		if (!rt || !curtain.active) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const WbRect cr{ canvasRect.left, canvasRect.top,
			canvasRect.right - canvasRect.left, canvasRect.bottom - canvasRect.top };
		const auto covered = curtain.CoveredRects(cr);
		const WbRect openRect = curtain.ApertureRect(cr);
		const float op = curtain.EffectiveOpacity();

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(ToD2D(curtain.color, op), &br)) || !br) return;

		for (const auto& r : covered)
		{
			rt->FillRectangle(ToD2DRect(r), br.Get());
		}

		// Draw 4 draggable edge grip bars.
		auto drawHandle = [&](float cx, float cy, bool horiz) {
			const float hw = horiz ? 38.0f * s : 7.0f * s;
			const float hh = horiz ? 7.0f * s : 38.0f * s;
			const D2D1_RECT_F hr{ cx - hw, cy - hh, cx + hw, cy + hh };
			br->SetColor(D2D1::ColorF(0.95f, 0.97f, 1.0f, 0.92f));
			rt->FillRoundedRectangle(D2D1::RoundedRect(hr, 5.0f * s, 5.0f * s), br.Get());
			br->SetColor(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(hr, 5.0f * s, 5.0f * s), br.Get(), 1.3f * s);
		};

		drawHandle(openRect.CenterX(), (std::max)(canvasRect.top + 8.0f * s, openRect.Top()), true);
		drawHandle(openRect.CenterX(), (std::min)(canvasRect.bottom - 8.0f * s, openRect.Bottom()), true);
		drawHandle((std::max)(canvasRect.left + 8.0f * s, openRect.Left()), openRect.CenterY(), false);
		drawHandle((std::min)(canvasRect.right - 8.0f * s, openRect.Right()), openRect.CenterY(), false);
	}

	void WbRenderer::DrawSpotlightOverlay(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbSpotlight& spotlight)
	{
		if (!rt || !spotlight.active) return;
		const float s = (std::max)(dpiScale, 0.75f);
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		if (!factory) return;

		ComPtr<ID2D1RectangleGeometry> outerGeo;
		if (FAILED(factory->CreateRectangleGeometry(canvasRect, &outerGeo)) || !outerGeo) return;

		ComPtr<ID2D1Geometry> holeGeo;
		if (spotlight.shape == WbSpotlightShape::Circle)
		{
			ComPtr<ID2D1EllipseGeometry> eg;
			if (SUCCEEDED(factory->CreateEllipseGeometry(
				D2D1::Ellipse(ToD2DPt(spotlight.center), spotlight.radiusPx, spotlight.radiusPx), &eg)))
			{
				holeGeo = eg;
			}
		}
		else
		{
			ComPtr<ID2D1RoundedRectangleGeometry> rg;
			const D2D1_RECT_F ar = ToD2DRect(spotlight.ApertureRect());
			if (SUCCEEDED(factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(ar, 12.0f * s, 12.0f * s), &rg)))
			{
				holeGeo = rg;
			}
		}

		ComPtr<ID2D1PathGeometry> combined;
		if (holeGeo && SUCCEEDED(factory->CreatePathGeometry(&combined)) && combined)
		{
			ComPtr<ID2D1GeometrySink> sink;
			if (SUCCEEDED(combined->Open(&sink)) && sink)
			{
				outerGeo->CombineWithGeometry(holeGeo.Get(), D2D1_COMBINE_MODE_EXCLUDE, nullptr, sink.Get());
				if (SUCCEEDED(sink->Close()))
				{
					ComPtr<ID2D1SolidColorBrush> br;
					if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.02f, 0.04f, 0.08f, spotlight.dimOpacity), &br)) && br)
					{
						rt->FillGeometry(combined.Get(), br.Get());
						// Luminous aperture ring.
						br->SetColor(D2D1::ColorF(1.0f, 0.92f, 0.56f, 0.88f));
						rt->DrawGeometry(holeGeo.Get(), br.Get(), 2.2f * s);
					}
				}
			}
		}
	}

	void WbRenderer::DrawMagnifierOverlay(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state)
	{
		if (!rt || !state.magnifier || !state.magnifier->active || !state.store || !state.interaction) return;
		if (!EnsureFactories()) return;
		const WbMagnifier& mag = *state.magnifier;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F lens = ToD2DRect(mag.LensRect());
		const int lensPx = std::clamp(static_cast<int>(std::ceil(mag.radiusPx * 2.0f)), 32, 768);

		// Render zoomed source region into an offscreen WIC bitmap target for razor-sharp magnification.
		ComPtr<IWICBitmap> wicBmp;
		if (FAILED(wicFactory_->CreateBitmap(
			static_cast<UINT>(lensPx), static_cast<UINT>(lensPx),
			GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnDemand, &wicBmp)) || !wicBmp)
		{
			return;
		}
		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_SOFTWARE,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
		ComPtr<ID2D1RenderTarget> magRt;
		if (FAILED(d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), &props, &magRt)) || !magRt) return;

		const WbViewport& baseVp = state.interaction->Viewport();
		const WbVec2 worldFocus = baseVp.ScreenToWorld(mag.center);
		WbViewport magVp;
		magVp.zoom = WbViewport::ClampZoom(baseVp.zoom * mag.zoom);
		magVp.panX = static_cast<double>(lensPx) * 0.5 - static_cast<double>(worldFocus.x) * magVp.zoom;
		magVp.panY = static_cast<double>(lensPx) * 0.5 - static_cast<double>(worldFocus.y) * magVp.zoom;

		const WbDocument& doc = state.store->Document();
		const std::size_t pageIdx = state.store->ActivePageIndex();
		const auto savedTarget = cachedTarget_;
		auto savedImg = std::move(imageCache_);
		auto savedMask = std::move(maskCache_);
		cachedTarget_ = magRt.Get();

		magRt->BeginDraw();
		magRt->Clear(D2D1::ColorF(1, 1, 1, 1));
		RenderPageContent(magRt.Get(), doc, pageIdx,
			D2D1::RectF(0, 0, static_cast<float>(lensPx), static_cast<float>(lensPx)),
			magVp, dpiScale, true, true);
		const HRESULT endHr = magRt->EndDraw();

		imageCache_ = std::move(savedImg);
		maskCache_ = std::move(savedMask);
		cachedTarget_ = savedTarget;

		if (FAILED(endHr)) return;
		ComPtr<ID2D1Bitmap> lensBmp;
		if (FAILED(rt->CreateBitmapFromWicBitmap(wicBmp.Get(), nullptr, &lensBmp)) || !lensBmp) return;

		// Clip to Circle or Square lens.
		ComPtr<ID2D1Factory> factory;
		rt->GetFactory(&factory);
		ComPtr<ID2D1Layer> layer;
		ComPtr<ID2D1Geometry> clipGeo;
		if (factory)
		{
			if (mag.shape == WbMagnifierShape::Circle)
			{
				ComPtr<ID2D1EllipseGeometry> eg;
				factory->CreateEllipseGeometry(D2D1::Ellipse(ToD2DPt(mag.center), mag.radiusPx, mag.radiusPx), &eg);
				clipGeo = eg;
			}
			else
			{
				ComPtr<ID2D1RoundedRectangleGeometry> rg;
				factory->CreateRoundedRectangleGeometry(D2D1::RoundedRect(lens, 14.0f * s, 14.0f * s), &rg);
				clipGeo = rg;
			}
		}

		if (clipGeo && SUCCEEDED(rt->CreateLayer(nullptr, &layer)) && layer)
		{
			rt->PushLayer(D2D1::LayerParameters(canvasRect, clipGeo.Get()), layer.Get());
			rt->DrawBitmap(lensBmp.Get(), lens, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
			rt->PopLayer();
		}

		ComPtr<ID2D1SolidColorBrush> br;
		if (SUCCEEDED(rt->CreateSolidColorBrush(D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f), &br)) && br)
		{
			if (clipGeo) rt->DrawGeometry(clipGeo.Get(), br.Get(), 3.2f * s);
			br->SetColor(D2D1::ColorF(1, 1, 1, 0.72f));
			if (clipGeo) rt->DrawGeometry(clipGeo.Get(), br.Get(), 1.0f * s);

			wchar_t zbuf[32]{};
			std::swprintf(zbuf, 32, L"%.1fx", mag.zoom);
			ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(11.5f * s, true);
			DrawMiniButton(rt, br.Get(), fmt.Get(),
				D2D1::RectF(mag.center.x - 24.0f * s, lens.bottom - 26.0f * s, mag.center.x + 24.0f * s, lens.bottom - 6.0f * s),
				zbuf, D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.88f), D2D1::ColorF(1, 1, 1, 1), 8.0f * s);
		}
	}

	void WbRenderer::DrawMiniBoards(
		ID2D1RenderTarget* rt, float dpiScale, const WbBoardInBoardManager& manager)
	{
		if (!rt) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const float titleH = kTitleBarHeightBase; // Matches WbMiniBoard::HitTest default 32px slots.

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.13f, 0.18f, 0.95f), &br)) || !br) return;
		ComPtr<IDWriteTextFormat> titleFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		ComPtr<IDWriteTextFormat> btnFmt = CreateUiFormat(11.0f * s, true);

		for (const auto& mb : manager.Boards())
		{
			const D2D1_RECT_F full = mb.minimized
				? D2D1::RectF(mb.rect.Left(), mb.rect.Top(), mb.rect.Right(), mb.rect.Top() + titleH)
				: ToD2DRect(mb.rect);

			DrawShadowRoundRect(rt, full, 10.0f * s, s, 0.30f);

			// Title bar.
			br->SetColor(D2D1::ColorF(0.12f, 0.16f, 0.22f, 0.96f));
			rt->FillRoundedRectangle(D2D1::RoundedRect(full, 10.0f * s, 10.0f * s), br.Get());

			wchar_t header[96]{};
			const std::wstring wt = Utf8ToWide(mb.title);
			std::swprintf(header, 96, L"%s  %zu/%zu", wt.c_str(), mb.activePage + 1, mb.pages.size());
			if (titleFmt)
			{
				br->SetColor(D2D1::ColorF(0.95f, 0.97f, 1.0f, 1.0f));
				rt->DrawText(header, static_cast<UINT32>(std::wcslen(header)), titleFmt.Get(),
					D2D1::RectF(full.left + 10.0f * s, full.top, full.right - 188.0f, full.top + titleH), br.Get(),
					D2D1_DRAW_TEXT_OPTIONS_CLIP);
			}

			// Exact 26px right-to-left slots matching WbMiniBoard::HitTest order.
			const float slotW = 26.0f;
			const float by = full.top + 4.0f;
			const float bh = titleH - 8.0f;
			float slotR = full.right;
			auto nextBtn = [&](const wchar_t* lbl, D2D1_COLOR_F bg) {
				const float slotL = slotR - slotW;
				DrawMiniButton(rt, br.Get(), btnFmt.Get(),
					D2D1::RectF(slotL + 2.0f, by, slotR - 2.0f, by + bh), lbl, bg, D2D1::ColorF(1, 1, 1, 1), 4.0f);
				slotR = slotL;
			};
			nextBtn(L"X", D2D1::ColorF(0.84f, 0.22f, 0.22f, 0.85f));
			nextBtn(L"\u2013", D2D1::ColorF(1, 1, 1, 0.14f));
			nextBtn(L"\u21b3", D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.82f)); // Stamp
			nextBtn(L"C", D2D1::ColorF(1, 1, 1, 0.14f));
			nextBtn(L"+", D2D1::ColorF(0.18f, 0.63f, 0.36f, 0.80f));
			nextBtn(L">", D2D1::ColorF(1, 1, 1, 0.14f));
			nextBtn(L"<", D2D1::ColorF(1, 1, 1, 0.14f));

			if (!mb.minimized)
			{
				const D2D1_RECT_F cr = ToD2DRect(mb.CanvasRect(titleH));
				br->SetColor(ToD2D(mb.bgColor));
				rt->FillRectangle(cr, br.Get());

				if (mb.pattern != WbExtendedPattern::Blank)
				{
					WbPatternRenderParams pp;
					pp.viewRect = cr;
					pp.zoom = 0.8f;
					pp.dpiScale = s;
					pp.bgColor = mb.bgColor;
					pp.pattern = mb.pattern;
					DrawBackgroundPattern(rt, dwriteFactory_.Get(), pp);
				}

				rt->PushAxisAlignedClip(cr, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
				D2D1_MATRIX_3X2_F oldXf{};
				rt->GetTransform(&oldXf);
				rt->SetTransform(D2D1::Matrix3x2F::Translation(cr.left, cr.top) * oldXf);
				for (const auto& st : mb.CurrentPage().strokes)
				{
					DrawStroke(rt, st, 1.0f);
				}
				rt->SetTransform(oldXf);
				rt->PopAxisAlignedClip();

				// SE resize corner grip.
				br->SetColor(D2D1::ColorF(1, 1, 1, 0.45f));
				rt->DrawLine(D2D1::Point2F(full.right - 12.0f * s, full.bottom - 4.0f * s),
					D2D1::Point2F(full.right - 4.0f * s, full.bottom - 12.0f * s), br.Get(), 1.6f * s);
			}

			br->SetColor(manager.ActiveBoardId() == mb.id
				? D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f)
				: D2D1::ColorF(1, 1, 1, 0.22f));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(full, 10.0f * s, 10.0f * s), br.Get(), 1.5f * s);
		}
	}

	void WbRenderer::DrawTimerHud(
		ID2D1RenderTarget* rt, float dpiScale, const WbClassroomTimer& timer, WbVec2 pos)
	{
		if (!rt) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeTimerHudRect(pos, s);
		DrawShadowRoundRect(rt, r, 12.0f * s, s, 0.28f);

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(
			timer.IsAlarmTriggered()
				? D2D1::ColorF(0.42f, 0.08f, 0.08f, 0.95f)
				: D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.94f),
			&br)) || !br) return;

		rt->FillRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get());
		br->SetColor(timer.IsAlarmTriggered()
			? D2D1::ColorF(0.98f, 0.32f, 0.32f, 0.95f)
			: D2D1::ColorF(1, 1, 1, 0.18f));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get(), 1.4f * s);

		ComPtr<IDWriteTextFormat> hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		ComPtr<IDWriteTextFormat> numFmt = CreateUiFormat(42.0f * s, true, DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, L"Consolas");
		ComPtr<IDWriteTextFormat> btnFmt = CreateUiFormat(11.5f * s, true);

		const wchar_t* title = timer.Mode() == WbTimerMode::Countdown
			? L"\u5012\u8ba1\u65f6" : L"\u6b63\u8ba1\u65f6";
		if (hdrFmt)
		{
			br->SetColor(D2D1::ColorF(0.75f, 0.84f, 0.96f, 1.0f));
			rt->DrawText(title, static_cast<UINT32>(std::wcslen(title)), hdrFmt.Get(),
				D2D1::RectF(r.left + 12.0f * s, r.top + 6.0f * s, r.right - 36.0f * s, r.top + 28.0f * s), br.Get());
		}
		DrawMiniButton(rt, br.Get(), btnFmt.Get(),
			D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 26.0f * s),
			L"X", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 5.0f * s);

		if (numFmt)
		{
			const std::wstring wtime = Utf8ToWide(timer.Formatted());
			br->SetColor(timer.IsAlarmTriggered()
				? D2D1::ColorF(1.0f, 0.72f, 0.72f, 1.0f)
				: D2D1::ColorF(0.96f, 0.98f, 1.0f, 1.0f));
			rt->DrawText(wtime.c_str(), static_cast<UINT32>(wtime.size()), numFmt.Get(),
				D2D1::RectF(r.left + 8.0f * s, r.top + 32.0f * s, r.right - 8.0f * s, r.bottom - 44.0f * s), br.Get());
		}

		const float bw = (r.right - r.left - 32.0f * s) / 4.0f;
		const float by = r.bottom - 38.0f * s;
		const float bh = 28.0f * s;
		float bx = r.left + 10.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			timer.IsRunning() ? L"\u6682\u505c" : L"\u5f00\u59cb",
			timer.IsRunning() ? D2D1::ColorF(0.92f, 0.56f, 0.12f, 0.92f) : D2D1::ColorF(0.18f, 0.63f, 0.36f, 0.92f),
			D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u91cd\u7f6e", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"+1m", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u6a21\u5f0f", D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.72f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
	}

	void WbRenderer::DrawRollCallHud(
		ID2D1RenderTarget* rt, float dpiScale, const WbRandomRollCall& rollCall, WbVec2 pos)
	{
		if (!rt) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeRollCallHudRect(pos, s);
		DrawShadowRoundRect(rt, r, 12.0f * s, s, 0.28f);

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.94f), &br)) || !br) return;
		rt->FillRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get());
		br->SetColor(D2D1::ColorF(1, 1, 1, 0.18f));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get(), 1.4f * s);

		ComPtr<IDWriteTextFormat> hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		ComPtr<IDWriteTextFormat> bigFmt = CreateUiFormat(30.0f * s, true);
		ComPtr<IDWriteTextFormat> subFmt = CreateUiFormat(11.0f * s, false);
		ComPtr<IDWriteTextFormat> btnFmt = CreateUiFormat(11.5f * s, true);

		wchar_t hdr[64]{};
		std::swprintf(hdr, 64, L"\u968f\u673a\u70b9\u540d  (%zu/%zu)", rollCall.RemainingCount(), rollCall.Roster().size());
		if (hdrFmt)
		{
			br->SetColor(D2D1::ColorF(0.75f, 0.84f, 0.96f, 1.0f));
			rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(),
				D2D1::RectF(r.left + 12.0f * s, r.top + 6.0f * s, r.right - 36.0f * s, r.top + 28.0f * s), br.Get());
		}
		DrawMiniButton(rt, br.Get(), btnFmt.Get(),
			D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 26.0f * s),
			L"X", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 5.0f * s);

		std::wstring current = L"\u70b9\u51fb\u62bd\u53d6"; // 点击抽取
		if (!rollCall.RecentHistory().empty())
		{
			current = Utf8ToWide(rollCall.RecentHistory().back());
		}
		if (bigFmt)
		{
			br->SetColor(D2D1::ColorF(0.99f, 0.84f, 0.36f, 1.0f));
			rt->DrawText(current.c_str(), static_cast<UINT32>(current.size()), bigFmt.Get(),
				D2D1::RectF(r.left + 12.0f * s, r.top + 42.0f * s, r.right - 12.0f * s, r.top + 108.0f * s), br.Get(),
				D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}
		if (subFmt && rollCall.RecentHistory().size() > 1)
		{
			std::wstring recent = L"\u6700\u8fd1: ";
			const std::size_t n = rollCall.RecentHistory().size();
			const std::size_t start = n > 4 ? n - 4 : 0;
			for (std::size_t i = start; i + 1 < n; ++i)
			{
				if (i > start) recent += L" / ";
				recent += Utf8ToWide(rollCall.RecentHistory()[i]);
			}
			br->SetColor(D2D1::ColorF(0.75f, 0.80f, 0.88f, 0.90f));
			rt->DrawText(recent.c_str(), static_cast<UINT32>(recent.size()), subFmt.Get(),
				D2D1::RectF(r.left + 10.0f * s, r.top + 112.0f * s, r.right - 10.0f * s, r.top + 140.0f * s), br.Get(),
				D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}

		const float bw = (r.right - r.left - 28.0f * s) / 3.0f;
		const float by = r.bottom - 38.0f * s;
		const float bh = 28.0f * s;
		float bx = r.left + 10.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u62bd 1 \u4eba", D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.92f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u62bd 3 \u4eba", D2D1::ColorF(0.49f, 0.23f, 0.93f, 0.85f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u91cd\u7f6e", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
	}

	void WbRenderer::DrawDiceHud(
		ID2D1RenderTarget* rt, float dpiScale, const WbDiceRoller* dice, const WbLotDraw* lot, WbVec2 pos)
	{
		if (!rt || !dice) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F r = ComputeDiceHudRect(pos, s);
		DrawShadowRoundRect(rt, r, 12.0f * s, s, 0.28f);

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.10f, 0.14f, 0.20f, 0.94f), &br)) || !br) return;
		rt->FillRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get());
		br->SetColor(D2D1::ColorF(1, 1, 1, 0.18f));
		rt->DrawRoundedRectangle(D2D1::RoundedRect(r, 12.0f * s, 12.0f * s), br.Get(), 1.4f * s);

		ComPtr<IDWriteTextFormat> hdrFmt = CreateUiFormat(12.0f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		ComPtr<IDWriteTextFormat> subFmt = CreateUiFormat(13.0f * s, true);
		ComPtr<IDWriteTextFormat> btnFmt = CreateUiFormat(11.5f * s, true);

		wchar_t hdr[64]{};
		std::swprintf(hdr, 64, L"\u9ab0\u5b50/\u62bd\u7b7e  (\u603b\u70b9\u6570: %d)", dice->LastSum());
		if (hdrFmt)
		{
			br->SetColor(D2D1::ColorF(0.75f, 0.84f, 0.96f, 1.0f));
			rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(),
				D2D1::RectF(r.left + 12.0f * s, r.top + 6.0f * s, r.right - 36.0f * s, r.top + 28.0f * s), br.Get());
		}
		DrawMiniButton(rt, br.Get(), btnFmt.Get(),
			D2D1::RectF(r.right - 28.0f * s, r.top + 6.0f * s, r.right - 6.0f * s, r.top + 26.0f * s),
			L"X", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 5.0f * s);

		// Vector dice faces with pips.
		const auto& vals = dice->LastValues();
		const std::size_t count = (std::min)(vals.size(), static_cast<std::size_t>(6));
		const float dieSz = (count <= 3 ? 44.0f : 34.0f) * s;
		const float gap = 8.0f * s;
		const float totalW = static_cast<float>(count) * dieSz + static_cast<float>(count > 0 ? count - 1 : 0) * gap;
		float dx = (r.left + r.right) * 0.5f - totalW * 0.5f;
		const float dy = r.top + 48.0f * s;
		for (std::size_t i = 0; i < count; ++i)
		{
			const D2D1_RECT_F dr{ dx, dy, dx + dieSz, dy + dieSz };
			br->SetColor(D2D1::ColorF(0.98f, 0.98f, 0.96f, 1.0f));
			rt->FillRoundedRectangle(D2D1::RoundedRect(dr, 7.0f * s, 7.0f * s), br.Get());
			br->SetColor(D2D1::ColorF(0.75f, 0.78f, 0.82f, 1.0f));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(dr, 7.0f * s, 7.0f * s), br.Get(), 1.2f * s);

			const int v = vals[i];
			const float cx = (dr.left + dr.right) * 0.5f;
			const float cy = (dr.top + dr.bottom) * 0.5f;
			const float o = dieSz * 0.25f;
			const float pr = dieSz * 0.095f;
			br->SetColor(v == 1 ? D2D1::ColorF(0.86f, 0.20f, 0.20f, 1.0f) : D2D1::ColorF(0.12f, 0.16f, 0.22f, 1.0f));
			auto pip = [&](float px, float py) {
				rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(px, py), pr, pr), br.Get());
			};
			if (v == 1 || v == 3 || v == 5) pip(cx, cy);
			if (v >= 2) { pip(cx - o, cy - o); pip(cx + o, cy + o); }
			if (v >= 4) { pip(cx + o, cy - o); pip(cx - o, cy + o); }
			if (v == 6) { pip(cx - o, cy); pip(cx + o, cy); }
			dx += dieSz + gap;
		}

		if (lot && !lot->LastResult().empty() && subFmt)
		{
			std::wstring lw = L"\u62bd\u7b7e: " + Utf8ToWide(lot->LastResult());
			br->SetColor(D2D1::ColorF(0.56f, 0.92f, 0.72f, 1.0f));
			rt->DrawText(lw.c_str(), static_cast<UINT32>(lw.size()), subFmt.Get(),
				D2D1::RectF(r.left + 12.0f * s, r.top + 106.0f * s, r.right - 12.0f * s, r.top + 140.0f * s), br.Get(),
				D2D1_DRAW_TEXT_OPTIONS_CLIP);
		}

		const float bw = (r.right - r.left - 32.0f * s) / 4.0f;
		const float by = r.bottom - 38.0f * s;
		const float bh = 28.0f * s;
		float bx = r.left + 10.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u6295\u63b7", D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.92f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"-", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"+", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
		bx += bw + 4.0f * s;
		DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh),
			L"\u62bd\u7b7e", D2D1::ColorF(0.18f, 0.63f, 0.36f, 0.88f), D2D1::ColorF(1, 1, 1, 1), 6.0f * s);
	}

	void WbRenderer::DrawPageDrawer(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const WbOverlayState& state)
	{
		if (!rt || !state.store) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const D2D1_RECT_F dr = ComputeDrawerRect(canvasRect, state.pageDrawerOnLeft, state.pageDrawerOpen, s);

		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.11f, 0.14f, 0.19f, 0.92f), &br)) || !br) return;
		ComPtr<IDWriteTextFormat> hdrFmt = CreateUiFormat(12.5f * s, true, DWRITE_TEXT_ALIGNMENT_LEADING);
		ComPtr<IDWriteTextFormat> btnFmt = CreateUiFormat(11.0f * s, true);

		if (!state.pageDrawerOpen)
		{
			rt->FillRectangle(dr, br.Get());
			br->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
			rt->DrawRectangle(dr, br.Get(), 1.0f);
			if (btnFmt)
			{
				br->SetColor(D2D1::ColorF(0.92f, 0.95f, 0.99f, 0.92f));
				const wchar_t* tab = state.pageDrawerOnLeft ? L"\u25b6\n\u9875" : L"\u25c0\n\u9875";
				rt->DrawText(tab, static_cast<UINT32>(std::wcslen(tab)), btnFmt.Get(), dr, br.Get());
			}
			return;
		}

		DrawShadowRoundRect(rt, dr, 0.0f, s, 0.25f);
		rt->FillRectangle(dr, br.Get());
		br->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
		rt->DrawRectangle(dr, br.Get(), 1.0f);

		// Header.
		wchar_t hdr[48]{};
		std::swprintf(hdr, 48, L"\u9875\u9762 (%zu)", state.store->PageCount());
		if (hdrFmt)
		{
			br->SetColor(D2D1::ColorF(0.94f, 0.96f, 0.99f, 1.0f));
			rt->DrawText(hdr, static_cast<UINT32>(std::wcslen(hdr)), hdrFmt.Get(),
				D2D1::RectF(dr.left + 12.0f * s, dr.top + 8.0f * s, dr.right - 36.0f * s, dr.top + 32.0f * s), br.Get());
		}
		DrawMiniButton(rt, br.Get(), btnFmt.Get(),
			D2D1::RectF(dr.right - 30.0f * s, dr.top + 8.0f * s, dr.right - 8.0f * s, dr.top + 30.0f * s),
			L"X", D2D1::ColorF(1, 1, 1, 0.14f), D2D1::ColorF(1, 1, 1, 1), 5.0f * s);

		// Scrollable thumbnail list.
		const float listTop = dr.top + 40.0f * s;
		const float footH = 42.0f * s;
		const float listBot = dr.bottom - footH;
		const D2D1_RECT_F listRect{ dr.left + 6.0f * s, listTop, dr.right - 6.0f * s, listBot };
		rt->PushAxisAlignedClip(listRect, D2D1_ANTIALIAS_MODE_ALIASED);

		const float cardH = 92.0f * s;
		const float gap = 10.0f * s;
		const WbDocument& doc = state.store->Document();
		const std::size_t activeIdx = state.store->ActivePageIndex();

		for (std::size_t i = 0; i < doc.pages.size(); ++i)
		{
			const float y = listTop + static_cast<float>(i) * (cardH + gap) - state.pageDrawerScrollY;
			if (y + cardH < listTop - 10.0f || y > listBot + 10.0f) continue;

			const D2D1_RECT_F card{ dr.left + 12.0f * s, y, dr.right - 12.0f * s, y + cardH };
			const auto& pg = doc.pages[i];
			DrawPatternPreviewSwatch(rt, card, pg.bgColor, pg.pattern, s * 0.7f);

			// Mini object preview inside thumbnail card.
			const float cardW = card.right - card.left;
			const float scaleX = cardW / 1280.0f;
			const float scaleY = cardH / 720.0f;
			const float thumbScale = (std::min)(scaleX, scaleY);
			WbViewport tvp;
			tvp.zoom = thumbScale;
			tvp.panX = card.left + cardW * 0.5 - 640.0 * thumbScale;
			tvp.panY = card.top + cardH * 0.5 - 360.0 * thumbScale;
			RenderPageContent(rt, doc, i, card, tvp, s * 0.5f, false, false);

			const bool isActive = (i == activeIdx);
			br->SetColor(isActive ? D2D1::ColorF(0.18f, 0.50f, 0.93f, 1.0f) : D2D1::ColorF(1, 1, 1, 0.25f));
			rt->DrawRoundedRectangle(D2D1::RoundedRect(card, 5.0f * s, 5.0f * s), br.Get(), (isActive ? 2.6f : 1.0f) * s);

			wchar_t num[16]{};
			std::swprintf(num, 16, L"%zu", i + 1);
			DrawMiniButton(rt, br.Get(), btnFmt.Get(),
				D2D1::RectF(card.left + 4.0f * s, card.bottom - 20.0f * s, card.left + 26.0f * s, card.bottom - 4.0f * s),
				num, isActive ? D2D1::ColorF(0.18f, 0.50f, 0.93f, 0.95f) : D2D1::ColorF(0, 0, 0, 0.62f),
				D2D1::ColorF(1, 1, 1, 1), 4.0f * s);
		}
		rt->PopAxisAlignedClip();

		// Bottom toolbar: +, Dup, Up, Dn, Del.
		const float bw = (dr.right - dr.left - 16.0f * s) / 5.0f - 2.0f * s;
		const float by = listBot + 7.0f * s;
		const float bh = 28.0f * s;
		const std::array<const wchar_t*, 5> labels{ L"+", L"\u590d", L"\u2191", L"\u2193", L"\u5220" };
		float bx = dr.left + 8.0f * s;
		for (std::size_t i = 0; i < 5; ++i)
		{
			const D2D1_COLOR_F bg = (i == 0)
				? D2D1::ColorF(0.18f, 0.63f, 0.36f, 0.88f)
				: (i == 4 ? D2D1::ColorF(0.84f, 0.22f, 0.22f, 0.65f) : D2D1::ColorF(1, 1, 1, 0.14f));
			DrawMiniButton(rt, br.Get(), btnFmt.Get(), D2D1::RectF(bx, by, bx + bw, by + bh), labels[i], bg, D2D1::ColorF(1, 1, 1, 1), 5.0f * s);
			bx += bw + 2.5f * s;
		}
	}

	void WbRenderer::DrawToast(
		ID2D1RenderTarget* rt, D2D1_RECT_F canvasRect, float dpiScale, const std::string& text, float alpha)
	{
		if (!rt || text.empty() || alpha <= 0.02f) return;
		const float s = (std::max)(dpiScale, 0.75f);
		const std::wstring wt = Utf8ToWide(text);
		const float tw = std::clamp(static_cast<float>(wt.size()) * 13.0f * s + 36.0f * s, 140.0f * s, 460.0f * s);
		const float cx = (canvasRect.left + canvasRect.right) * 0.5f;
		const D2D1_RECT_F tr{ cx - tw * 0.5f, canvasRect.bottom - 56.0f * s, cx + tw * 0.5f, canvasRect.bottom - 22.0f * s };
		ComPtr<ID2D1SolidColorBrush> br;
		if (FAILED(rt->CreateSolidColorBrush(D2D1::ColorF(0.08f, 0.11f, 0.16f, 0.90f * alpha), &br)) || !br) return;
		rt->FillRoundedRectangle(D2D1::RoundedRect(tr, 17.0f * s, 17.0f * s), br.Get());
		ComPtr<IDWriteTextFormat> fmt = CreateUiFormat(12.5f * s, false);
		if (fmt)
		{
			br->SetColor(D2D1::ColorF(1, 1, 1, alpha));
			rt->DrawText(wt.c_str(), static_cast<UINT32>(wt.size()), fmt.Get(), tr, br.Get());
		}
	}

	void WbRenderer::RenderFrame(
		ID2D1RenderTarget* rt,
		D2D1_RECT_F viewRect,
		D2D1_RECT_F canvasRect,
		float dpiScale,
		const WbOverlayState& state)
	{
		if (!rt || !state.store || !state.interaction) return;
		(void)viewRect;

		RenderPageContent(
			rt,
			state.store->Document(),
			state.store->ActivePageIndex(),
			canvasRect,
			state.interaction->Viewport(),
			dpiScale,
			true,
			true,
			state.inlineEditObjectId,
			state.inlineEditMindMapNodeId);

		rt->PushAxisAlignedClip(canvasRect, D2D1_ANTIALIAS_MODE_ALIASED);
		DrawSelectionAndOverlays(rt, canvasRect, dpiScale, state);
		DrawSubjectTools(rt, state.interaction->Viewport(), dpiScale, state);
		if (state.curtain && state.curtain->active) DrawCurtainOverlay(rt, canvasRect, dpiScale, *state.curtain);
		if (state.spotlight && state.spotlight->active) DrawSpotlightOverlay(rt, canvasRect, dpiScale, *state.spotlight);
		if (state.magnifier && state.magnifier->active) DrawMagnifierOverlay(rt, canvasRect, dpiScale, state);
		if (state.miniBoards) DrawMiniBoards(rt, dpiScale, *state.miniBoards);
		if (state.timerHudOpen && state.timer) DrawTimerHud(rt, dpiScale, *state.timer, state.timerHudPos);
		if (state.rollCallHudOpen && state.rollCall) DrawRollCallHud(rt, dpiScale, *state.rollCall, state.rollCallHudPos);
		if (state.diceHudOpen && state.dice) DrawDiceHud(rt, dpiScale, state.dice, state.lotDraw, state.diceHudPos);
		DrawPageDrawer(rt, canvasRect, dpiScale, state);
		if (state.toastAlpha > 0.02f) DrawToast(rt, canvasRect, dpiScale, state.toastText, state.toastAlpha);
		rt->PopAxisAlignedClip();
	}
}

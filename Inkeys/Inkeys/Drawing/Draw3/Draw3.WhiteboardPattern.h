#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include "Draw3.WhiteboardModel.h"

namespace Inkeys::Drawing::Draw3
{
	// 白板点阵/网格的纯 CPU 几何，不依赖 D3D：与原 Freeze 的 DrawThemePattern 同一规则
	// （24 DIP 间距、1 DIP 点半径/线宽、18% 黑/白、以屏幕中心为相位），再加上画布视口位移。
	inline constexpr double kWhiteboardPatternStepDip = 24.0;
	inline constexpr float kWhiteboardPatternAlpha = 0.18F;
	inline constexpr float kWhiteboardPatternDotRadiusDip = 1.0F;
	inline constexpr float kWhiteboardPatternLineWidthDip = 1.0F;
	// 超出该范围的缩放视为无效，纹理不绘制（避免过密图元）。
	inline constexpr float kWhiteboardPatternMinimumDpiScale = 0.5F;
	inline constexpr float kWhiteboardPatternMaximumDpiScale = 8.0F;

	// 单帧参数：由控制器按当前页主题、视口和 DPI 生成，渲染器只消费这份值。
	struct WhiteboardPatternParams
	{
		WhiteboardPattern kind = WhiteboardPattern::Blank;
		float shade = 0.0F; // 0 = 黑（浅色背景），1 = 白（深色背景）。
		double stepPx = 0.0;
		double phaseX = 0.0; // 屏幕像素坐标下首条线/点相对 0 的偏移，范围 [0, stepPx)。
		double phaseY = 0.0;
		double viewportX = 0.0; // 完整 double 视口位移，供多倍周期模板（田字格/拼音格/坐标系等）计算相位。
		double viewportY = 0.0;
		float dotRadiusPx = 0.0F;
		float lineHalfWidthPx = 0.0F;
		// 网格线按整幅画布长度发出，与 dirty 矩形无关：分块/局部重合成时同一序号的线逐顶点相同，
		// 光栅插值与整帧一致，scissor 只负责裁剪像素。
		int canvasWidth = 0;
		int canvasHeight = 0;

		[[nodiscard]] bool Enabled() const noexcept
		{
			return kind != WhiteboardPattern::Blank && stepPx > 0.0;
		}
	};

	// 与旧 Freeze 相同的亮度判据：浅色背景用黑纹理，其余用白纹理。
	[[nodiscard]] inline float WhiteboardPatternShade(std::uint32_t backgroundRgb) noexcept
	{
		return IsLightWhiteboardBackground(backgroundRgb) ? 0.0F : 1.0F;
	}

	// phase = (halfExtent - viewport) mod step；用 double，因为视口范围 ±1048576 px 超出 float 精度。
	[[nodiscard]] inline double WhiteboardPatternPhase(
		double halfExtentPx, double viewportPx, double stepPx) noexcept
	{
		if (!(stepPx > 0.0) || !std::isfinite(halfExtentPx) || !std::isfinite(viewportPx)) return 0.0;
		double phase = std::fmod(halfExtentPx - viewportPx, stepPx);
		if (phase < 0.0) phase += stepPx;
		if (!(phase >= 0.0) || phase >= stepPx) phase = 0.0; // 吸收 -ε + step 舍入到 step 的情形。
		return phase;
	}

	// Blank、非法主题、非法 DPI 或画布尺寸都返回 Enabled()==false。
	[[nodiscard]] inline WhiteboardPatternParams MakeWhiteboardPatternParams(
		const WhiteboardTheme& theme, double viewportX, double viewportY,
		int canvasWidth, int canvasHeight, float dpiScale) noexcept
	{
		WhiteboardPatternParams params;
		if (!ValidWhiteboardTheme(theme) || theme.pattern == WhiteboardPattern::Blank ||
			canvasWidth <= 0 || canvasHeight <= 0 || !std::isfinite(dpiScale) ||
			dpiScale < kWhiteboardPatternMinimumDpiScale || dpiScale > kWhiteboardPatternMaximumDpiScale)
			return params;
		params.kind = theme.pattern;
		params.shade = WhiteboardPatternShade(theme.backgroundRgb);
		params.stepPx = kWhiteboardPatternStepDip * static_cast<double>(dpiScale);
		params.phaseX = WhiteboardPatternPhase(canvasWidth * 0.5, viewportX, params.stepPx);
		params.phaseY = WhiteboardPatternPhase(canvasHeight * 0.5, viewportY, params.stepPx);
		params.viewportX = std::isfinite(viewportX) ? viewportX : 0.0;
		params.viewportY = std::isfinite(viewportY) ? viewportY : 0.0;
		params.canvasWidth = canvasWidth;
		params.canvasHeight = canvasHeight;
		params.dotRadiusPx = kWhiteboardPatternDotRadiusDip * dpiScale;
		params.lineHalfWidthPx = kWhiteboardPatternLineWidthDip * dpiScale * 0.5F;
		return params;
	}

	// 帧入口门控：只有白板工作区且主题非 Blank 才产生纹理；桌面/PPT 恒为未启用，
	// 保持画布空时真透明（SelectionUlw 零 alpha 校验依赖于此）。
	[[nodiscard]] inline WhiteboardPatternParams ResolveWhiteboardPatternForFrame(
		bool whiteboardWorkspace, const WhiteboardTheme& theme, double viewportX, double viewportY,
		int canvasWidth, int canvasHeight, float dpiScale) noexcept
	{
		if (!whiteboardWorkspace) return {};
		return MakeWhiteboardPatternParams(theme, viewportX, viewportY, canvasWidth, canvasHeight, dpiScale);
	}

	// 与相位无关的外观键：任何一项变化都需要整屏重新合成；视口平移已经自带整屏合成。
	struct WhiteboardPatternKey
	{
		WhiteboardPattern kind = WhiteboardPattern::Blank;
		float shade = 0.0F;
		double stepPx = 0.0;
		friend bool operator==(const WhiteboardPatternKey&, const WhiteboardPatternKey&) = default;
	};

	[[nodiscard]] inline WhiteboardPatternKey MakeWhiteboardPatternKey(
		const WhiteboardPatternParams& params) noexcept
	{
		if (!params.Enabled()) return {};
		return { params.kind, params.shade, params.stepPx };
	}

	// 枚举与矩形 [left,right)x[top,bottom) 相交（含 AA 边距）的全部图元。
	// 保持 Dots/Grid 与既有 GPU 基准逐位一致。
	template <class Emit>
	inline std::size_t EnumerateWhiteboardPatternPrimitives(
		const WhiteboardPatternParams& params, int left, int top, int right, int bottom, Emit&& emit)
	{
		if (!params.Enabled() || left >= right || top >= bottom) return 0;
		const bool grid = params.kind == WhiteboardPattern::Grid;
		const double halfWidth = grid ? params.lineHalfWidthPx : params.dotRadiusPx;
		// VS 外延 halfWidth+2，再留 1 px 余量，保证 scissor 边缘外的图元不会漏掉。
		const double margin = halfWidth + 3.0;
		const double step = params.stepPx;
		const auto firstIndex = [&](double low, double phase) {
			return static_cast<long long>(std::ceil((low - margin - phase) / step));
		};
		const auto lastIndex = [&](double high, double phase) {
			return static_cast<long long>(std::floor((high + margin - phase) / step));
		};
		const long long xFirst = firstIndex(left, params.phaseX), xLast = lastIndex(right, params.phaseX);
		const long long yFirst = firstIndex(top, params.phaseY), yLast = lastIndex(bottom, params.phaseY);
		std::size_t count = 0;
		const float half = static_cast<float>(halfWidth);
		if (params.kind == WhiteboardPattern::Dots)
		{
			for (long long ix = xFirst; ix <= xLast; ++ix)
			{
				const double x = params.phaseX + static_cast<double>(ix) * step;
				for (long long iy = yFirst; iy <= yLast; ++iy)
				{
					const double y = params.phaseY + static_cast<double>(iy) * step;
					emit(x, y, x, y, half);
					++count;
				}
			}
			return count;
		}
		if (params.kind == WhiteboardPattern::RuledLines)
		{
			const float lineStartX = static_cast<float>(-halfWidth - 4.0);
			const float lineEndX = static_cast<float>(static_cast<double>(params.canvasWidth) + halfWidth + 4.0);
			for (long long iy = yFirst; iy <= yLast; ++iy)
			{
				const double y = params.phaseY + static_cast<double>(iy) * step;
				emit(lineStartX, y, lineEndX, y, params.lineHalfWidthPx);
				++count;
			}
			return count;
		}
		if (params.kind == WhiteboardPattern::IsometricDots)
		{
			const double dy = step * 0.8660254037844386;
			const double originY = static_cast<double>(params.canvasHeight) * 0.5 - params.viewportY;
			const double originX = static_cast<double>(params.canvasWidth) * 0.5 - params.viewportX;
			const long long rowFirst = static_cast<long long>(std::ceil((top - margin - originY) / dy));
			const long long rowLast = static_cast<long long>(std::floor((bottom + margin - originY) / dy));
			const float r = params.dotRadiusPx;
			for (long long row = rowFirst; row <= rowLast; ++row)
			{
				const double y = originY + static_cast<double>(row) * dy;
				const double oddOffset = (row & 1LL) != 0 ? (step * 0.5) : 0.0;
				const double rowPhaseX = WhiteboardPatternPhase(originX + oddOffset, 0.0, step);
				const long long ix0 = firstIndex(left, rowPhaseX);
				const long long ix1 = lastIndex(right, rowPhaseX);
				for (long long ix = ix0; ix <= ix1; ++ix)
				{
					const double x = rowPhaseX + static_cast<double>(ix) * step;
					emit(x, y, x, y, r);
					++count;
				}
			}
			return count;
		}
		if (!grid)
		{
			return 0;
		}
		// 外延 halfWidth+4：圆头与 AA 都落在画布之外。
		const float lineStartY = static_cast<float>(-halfWidth - 4.0);
		const float lineEndY = static_cast<float>(static_cast<double>(params.canvasHeight) + halfWidth + 4.0);
		const float lineStartX = static_cast<float>(-halfWidth - 4.0);
		const float lineEndX = static_cast<float>(static_cast<double>(params.canvasWidth) + halfWidth + 4.0);
		for (long long ix = xFirst; ix <= xLast; ++ix)
		{
			const double x = params.phaseX + static_cast<double>(ix) * step;
			emit(x, lineStartY, x, lineEndY, half);
			++count;
		}
		for (long long iy = yFirst; iy <= yLast; ++iy)
		{
			const double y = params.phaseY + static_cast<double>(iy) * step;
			emit(lineStartX, y, lineEndX, y, half);
			++count;
		}
		return count;
	}

	// 扩展模板（3..10）通用几何枚举：emitFast 发出轴对齐实线或圆点（pass=2），
	// emitStyled 发出斜线、虚线或缩放透明度线段（pass=0，kind=0）。
	// 所有图元坐标仅依赖绝对世界序号与视口，保证分块/局部重合成逐字节一致。
	template <class EmitFast, class EmitStyled>
	inline std::size_t EnumerateWhiteboardPatternExtended(
		const WhiteboardPatternParams& params, int left, int top, int right, int bottom,
		EmitFast&& emitFast, EmitStyled&& emitStyled)
	{
		if (!params.Enabled() || left >= right || top >= bottom) return 0;
		if (params.kind == WhiteboardPattern::Dots ||
			params.kind == WhiteboardPattern::Grid ||
			params.kind == WhiteboardPattern::RuledLines ||
			params.kind == WhiteboardPattern::IsometricDots)
		{
			return EnumerateWhiteboardPatternPrimitives(params, left, top, right, bottom, emitFast);
		}

		const double step = params.stepPx;
		const double scale = step / kWhiteboardPatternStepDip;
		const float half = params.lineHalfWidthPx;
		const double margin = static_cast<double>(half) * 2.0 + 4.0;
		const double lineStartX = -margin;
		const double lineEndX = static_cast<double>(params.canvasWidth) + margin;
		const double lineStartY = -margin;
		const double lineEndY = static_cast<double>(params.canvasHeight) + margin;
		const double originX = static_cast<double>(params.canvasWidth) * 0.5 - params.viewportX;
		const double originY = static_cast<double>(params.canvasHeight) * 0.5 - params.viewportY;
		std::size_t count = 0;

		switch (params.kind)
		{
		case WhiteboardPattern::TianZiGe:
		case WhiteboardPattern::MiZiGe:
		{
			const double cell = step * 3.0;
			const double px = WhiteboardPatternPhase(static_cast<double>(params.canvasWidth) * 0.5, params.viewportX, cell);
			const double py = WhiteboardPatternPhase(static_cast<double>(params.canvasHeight) * 0.5, params.viewportY, cell);
			const long long ix0 = static_cast<long long>(std::floor((left - margin - px) / cell));
			const long long ix1 = static_cast<long long>(std::ceil((right + margin - px) / cell));
			const long long iy0 = static_cast<long long>(std::floor((top - margin - py) / cell));
			const long long iy1 = static_cast<long long>(std::ceil((bottom + margin - py) / cell));
			for (long long ix = ix0; ix <= ix1; ++ix)
			{
				const double x = px + static_cast<double>(ix) * cell;
				if (x >= left - margin && x <= right + margin)
				{
					emitFast(x, lineStartY, x, lineEndY, half);
					++count;
				}
			}
			for (long long iy = iy0; iy <= iy1; ++iy)
			{
				const double y = py + static_cast<double>(iy) * cell;
				if (y >= top - margin && y <= bottom + margin)
				{
					emitFast(lineStartX, y, lineEndX, y, half);
					++count;
				}
			}
			const float innerHalf = (std::max)(0.4F, half * 0.72F);
			const bool diagonals = params.kind == WhiteboardPattern::MiZiGe;
			for (long long ix = ix0; ix < ix1; ++ix)
			{
				const double x0 = px + static_cast<double>(ix) * cell;
				const double x1 = x0 + cell;
				const double cx = x0 + cell * 0.5;
				if (x1 < left - margin || x0 > right + margin) continue;
				for (long long iy = iy0; iy < iy1; ++iy)
				{
					const double y0 = py + static_cast<double>(iy) * cell;
					const double y1 = y0 + cell;
					const double cy = y0 + cell * 0.5;
					if (y1 < top - margin || y0 > bottom + margin) continue;
					emitStyled(cx, y0, cx, y1, innerHalf, true, 0.72F);
					emitStyled(x0, cy, x1, cy, innerHalf, true, 0.72F);
					count += 2;
					if (diagonals)
					{
						emitStyled(x0, y0, x1, y1, innerHalf * 0.9F, true, 0.65F);
						emitStyled(x1, y0, x0, y1, innerHalf * 0.9F, true, 0.65F);
						count += 2;
					}
				}
			}
			return count;
		}
		case WhiteboardPattern::PinyinGrid:
		{
			const double band = step * 0.5;
			const double period = step * 2.5;
			const double py = WhiteboardPatternPhase(static_cast<double>(params.canvasHeight) * 0.5, params.viewportY, period);
			const long long r0 = static_cast<long long>(std::floor((top - margin - py) / period)) - 1;
			const long long r1 = static_cast<long long>(std::ceil((bottom + margin - py) / period));
			const float innerHalf = (std::max)(0.4F, half * 0.72F);
			const double dashPeriod = static_cast<double>(innerHalf * 2.0F) * 6.0;
			const double dashStart = WhiteboardPatternPhase(originX, 0.0, dashPeriod);
			const long long dx0 = static_cast<long long>(std::floor((left - margin - dashStart) / dashPeriod));
			const double segStartX = dashStart + static_cast<double>(dx0) * dashPeriod;
			for (long long r = r0; r <= r1; ++r)
			{
				const double baseY = py + static_cast<double>(r) * period;
				for (int i = 0; i < 4; ++i)
				{
					const double y = baseY + static_cast<double>(i) * band;
					if (y < top - margin || y > bottom + margin) continue;
					if (i == 0 || i == 3)
					{
						emitFast(lineStartX, y, lineEndX, y, half);
					}
					else
					{
						emitStyled(segStartX, y, lineEndX, y, innerHalf, true, 0.72F);
					}
					++count;
				}
			}
			return count;
		}
		case WhiteboardPattern::EnglishFourLine:
		{
			const double band = step * 0.45;
			const double period = step * 2.25;
			const double py = WhiteboardPatternPhase(static_cast<double>(params.canvasHeight) * 0.5, params.viewportY, period);
			const long long r0 = static_cast<long long>(std::floor((top - margin - py) / period)) - 1;
			const long long r1 = static_cast<long long>(std::ceil((bottom + margin - py) / period));
			const float thinHalf = (std::max)(0.35F, half * 0.75F);
			const float baseHalf = half * 1.4F;
			for (long long r = r0; r <= r1; ++r)
			{
				const double baseY = py + static_cast<double>(r) * period;
				for (int i = 0; i < 4; ++i)
				{
					const double y = baseY + static_cast<double>(i) * band;
					if (y < top - margin || y > bottom + margin) continue;
					emitFast(lineStartX, y, lineEndX, y, i == 2 ? baseHalf : thinHalf);
					++count;
				}
			}
			return count;
		}
		case WhiteboardPattern::MusicStaff:
		{
			const double gap = step * 0.4;
			const double period = step * 3.5;
			const double py = WhiteboardPatternPhase(static_cast<double>(params.canvasHeight) * 0.5, params.viewportY, period);
			const long long r0 = static_cast<long long>(std::floor((top - margin - py) / period)) - 1;
			const long long r1 = static_cast<long long>(std::ceil((bottom + margin - py) / period));
			const float staffHalf = (std::max)(0.4F, half * 0.9F);
			for (long long r = r0; r <= r1; ++r)
			{
				const double baseY = py + static_cast<double>(r) * period;
				for (int i = 0; i < 5; ++i)
				{
					const double y = baseY + static_cast<double>(i) * gap;
					if (y < top - margin || y > bottom + margin) continue;
					emitFast(lineStartX, y, lineEndX, y, staffHalf);
					++count;
				}
			}
			return count;
		}
		case WhiteboardPattern::CoordinateAxes:
		{
			// Subtle background unit grid.
			const float gridHalf = (std::max)(0.35F, half * 0.55F);
			const long long gx0 = static_cast<long long>(std::ceil((left - margin - params.phaseX) / step));
			const long long gx1 = static_cast<long long>(std::floor((right + margin - params.phaseX) / step));
			const long long gy0 = static_cast<long long>(std::ceil((top - margin - params.phaseY) / step));
			const long long gy1 = static_cast<long long>(std::floor((bottom + margin - params.phaseY) / step));
			for (long long ix = gx0; ix <= gx1; ++ix)
			{
				const double x = params.phaseX + static_cast<double>(ix) * step;
				emitStyled(x, lineStartY, x, lineEndY, gridHalf, false, 0.5F);
				++count;
			}
			for (long long iy = gy0; iy <= gy1; ++iy)
			{
				const double y = params.phaseY + static_cast<double>(iy) * step;
				emitStyled(lineStartX, y, lineEndX, y, gridHalf, false, 0.5F);
				++count;
			}

			// Bold principal X and Y axes with ticks and arrowheads.
			const float axisHalf = half * 1.55F;
			const float tickHalf = half * 1.1F;
			const double arrowLen = 10.0 * scale;
			const double arrowWing = 5.5 * scale;
			if (originY >= top - margin - arrowLen && originY <= bottom + margin + arrowLen)
			{
				emitFast(lineStartX, originY, lineEndX, originY, axisHalf);
				++count;
				const long long tx0 = static_cast<long long>(std::ceil((left - margin - originX) / step));
				const long long tx1 = static_cast<long long>(std::floor((right + margin - originX) / step));
				for (long long ix = tx0; ix <= tx1; ++ix)
				{
					if (ix == 0) continue;
					const double x = originX + static_cast<double>(ix) * step;
					const double tickLen = (ix % 5LL == 0) ? (5.5 * scale) : (3.5 * scale);
					emitFast(x, originY - tickLen, x, originY + tickLen, tickHalf);
					++count;
				}
				const double xTip = static_cast<double>(params.canvasWidth) - 8.0 * scale;
				if (xTip >= left - arrowLen - margin && xTip - arrowLen <= right + margin)
				{
					emitStyled(xTip - arrowLen, originY - arrowWing, xTip, originY, axisHalf, false, 1.0F);
					emitStyled(xTip - arrowLen, originY + arrowWing, xTip, originY, axisHalf, false, 1.0F);
					count += 2;
				}
			}
			if (originX >= left - margin - arrowLen && originX <= right + margin + arrowLen)
			{
				emitFast(originX, lineStartY, originX, lineEndY, axisHalf);
				++count;
				const long long ty0 = static_cast<long long>(std::ceil((top - margin - originY) / step));
				const long long ty1 = static_cast<long long>(std::floor((bottom + margin - originY) / step));
				for (long long iy = ty0; iy <= ty1; ++iy)
				{
					if (iy == 0) continue;
					const double y = originY + static_cast<double>(iy) * step;
					const double tickLen = (iy % 5LL == 0) ? (5.5 * scale) : (3.5 * scale);
					emitFast(originX - tickLen, y, originX + tickLen, y, tickHalf);
					++count;
				}
				const double yTip = 8.0 * scale;
				if (yTip + arrowLen >= top - margin && yTip <= bottom + arrowLen + margin)
				{
					emitStyled(originX - arrowWing, yTip + arrowLen, originX, yTip, axisHalf, false, 1.0F);
					emitStyled(originX + arrowWing, yTip + arrowLen, originX, yTip, axisHalf, false, 1.0F);
					count += 2;
				}
			}
			return count;
		}
		default:
			return 0;
		}
	}
}

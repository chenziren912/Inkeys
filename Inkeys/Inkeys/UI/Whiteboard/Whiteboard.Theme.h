#pragma once

#include <d2d1_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace Inkeys::UI::WhiteboardVisual
{
	// 显示和点击使用同一顺序，避免颜色重排后请求到旧色值。
	inline constexpr std::array<std::uint32_t,6> ThemeColors{
		0x123B32,0x172A46,0x000000,0xFFFFFF,0xE5E7EB,0xF5F1E6};

	// 主栏主题预览绘制纹理（预览的底色、圆角和边框由标准 UI3 Shape 绘制），同时是画布背景纹理的几何基准：
	// 24 DIP 间距、1 DIP 点半径/线宽、18% 黑/白、以 bounds 中心为相位。
	inline void DrawThemePattern(ID2D1DeviceContext* context,D2D1_RECT_F bounds,
		std::uint32_t rgb,int pattern,float scale=1,ID2D1SolidColorBrush* sharedBrush=nullptr)
	{
		if(!context || pattern<=0 || pattern>10 || bounds.right<=bounds.left || bounds.bottom<=bounds.top)return;
		Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> local;
		const unsigned luminance=((rgb>>16)&255)*299+((rgb>>8)&255)*587+(rgb&255)*114;
		const auto color=D2D1::ColorF(luminance>128000?0x000000:0xffffff,0.18F);
		const auto subtleColor=D2D1::ColorF(luminance>128000?0x000000:0xffffff,0.12F);
		if(!sharedBrush){if(FAILED(context->CreateSolidColorBrush(color,&local)))return;sharedBrush=local.Get();}
		const auto previous=sharedBrush->GetColor();sharedBrush->SetColor(color);
		context->PushAxisAlignedClip(bounds,D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

		const float w=bounds.right-bounds.left,h=bounds.bottom-bounds.top;
		const float centerX=(bounds.left+bounds.right)*0.5F,centerY=(bounds.top+bounds.bottom)*0.5F;

		// Dots (1) and Grid (2) remain bit-identical to the legacy GPU validation baseline.
		if(pattern==1 || pattern==2){
			const float step=24*scale;
			const float startX=centerX-std::floor((centerX-bounds.left)/step)*step;
			const float startY=centerY-std::floor((centerY-bounds.top)/step)*step;
			for(float x=startX;x<bounds.right;x+=step){
				if(pattern==2)context->DrawLine({x,bounds.top},{x,bounds.bottom},sharedBrush,scale);
				else for(float y=startY;y<bounds.bottom;y+=step)
					context->FillEllipse(D2D1::Ellipse({x,y},scale,scale),sharedBrush);
			}
			if(pattern==2)for(float y=startY;y<bounds.bottom;y+=step)
				context->DrawLine({bounds.left,y},{bounds.right,y},sharedBrush,scale);
		}
		else{
			Microsoft::WRL::ComPtr<ID2D1Factory> factory;
			context->GetFactory(&factory);
			Microsoft::WRL::ComPtr<ID2D1StrokeStyle> dashStyle;
			if(factory){
				const float dashes[]={2.5F,2.5F};
				D2D1_STROKE_STYLE_PROPERTIES props=D2D1::StrokeStyleProperties();
				props.dashStyle=D2D1_DASH_STYLE_CUSTOM;
				factory->CreateStrokeStyle(props,dashes,2,&dashStyle);
			}
			const float lw=(std::max)(0.75F,scale);
			const float thinLw=(std::max)(0.6F,scale*0.75F);

			switch(pattern){
			case 3: // RuledLines
			{
				const float step=(std::max)(8.0F,11.0F*scale);
				const float startY=centerY-std::floor((centerY-bounds.top)/step)*step;
				for(float y=startY;y<bounds.bottom;y+=step)
					context->DrawLine({bounds.left,y},{bounds.right,y},sharedBrush,lw);
				break;
			}
			case 4: // TianZiGe
			case 5: // MiZiGe
			{
				const float cell=(std::max)(16.0F,(std::min)(w,h)*0.76F);
				const float half=cell*0.5F;
				const float x0=centerX-half,y0=centerY-half,x1=centerX+half,y1=centerY+half;
				context->DrawRectangle(D2D1::RectF(x0,y0,x1,y1),sharedBrush,lw);
				sharedBrush->SetColor(subtleColor);
				context->DrawLine({centerX,y0},{centerX,y1},sharedBrush,thinLw,dashStyle.Get());
				context->DrawLine({x0,centerY},{x1,centerY},sharedBrush,thinLw,dashStyle.Get());
				if(pattern==5){
					context->DrawLine({x0,y0},{x1,y1},sharedBrush,thinLw,dashStyle.Get());
					context->DrawLine({x1,y0},{x0,y1},sharedBrush,thinLw,dashStyle.Get());
				}
				break;
			}
			case 6: // PinyinGrid (4 lines, 3 bands, inner 2 dashed)
			case 7: // EnglishFourLine (4 lines, 3 bands, baseline thicker)
			{
				const float band=(std::max)(4.0F,(std::min)(9.0F*scale,h*0.22F));
				const float top=centerY-band*1.5F;
				for(int i=0;i<4;++i){
					const float y=top+band*static_cast<float>(i);
					if(pattern==6){
						const bool outer=(i==0 || i==3);
						sharedBrush->SetColor(outer?color:subtleColor);
						context->DrawLine({bounds.left,y},{bounds.right,y},sharedBrush,
							outer?lw:thinLw,outer?nullptr:dashStyle.Get());
					}else{
						const bool base=(i==2);
						sharedBrush->SetColor(base?color:subtleColor);
						context->DrawLine({bounds.left,y},{bounds.right,y},sharedBrush,
							base?(lw*1.35F):thinLw);
					}
				}
				break;
			}
			case 8: // MusicStaff (5 horizontal lines)
			{
				const float gap=(std::max)(3.0F,(std::min)(6.0F*scale,h*0.16F));
				const float top=centerY-gap*2.0F;
				for(int i=0;i<5;++i){
					const float y=top+gap*static_cast<float>(i);
					context->DrawLine({bounds.left,y},{bounds.right,y},sharedBrush,thinLw);
				}
				break;
			}
			case 9: // CoordinateAxes (subtle grid + X/Y axes + ticks + arrowheads)
			{
				const float step=(std::max)(8.0F,12.0F*scale);
				sharedBrush->SetColor(D2D1::ColorF(luminance>128000?0x000000:0xffffff,0.09F));
				for(float dx=step;centerX+dx<bounds.right;dx+=step){
					context->DrawLine({centerX+dx,bounds.top},{centerX+dx,bounds.bottom},sharedBrush,thinLw);
					context->DrawLine({centerX-dx,bounds.top},{centerX-dx,bounds.bottom},sharedBrush,thinLw);
				}
				for(float dy=step;centerY+dy<bounds.bottom;dy+=step){
					context->DrawLine({bounds.left,centerY+dy},{bounds.right,centerY+dy},sharedBrush,thinLw);
					context->DrawLine({bounds.left,centerY-dy},{bounds.right,centerY-dy},sharedBrush,thinLw);
				}
				sharedBrush->SetColor(color);
				const float pad=4.0F*scale;
				const float xEnd=bounds.right-pad,yTop=bounds.top+pad;
				const float arrow=4.0F*scale;
				context->DrawLine({bounds.left+pad,centerY},{xEnd,centerY},sharedBrush,lw*1.15F);
				context->DrawLine({centerX,bounds.bottom-pad},{centerX,yTop},sharedBrush,lw*1.15F);
				context->DrawLine({xEnd-arrow,centerY-arrow*0.65F},{xEnd,centerY},sharedBrush,lw);
				context->DrawLine({xEnd-arrow,centerY+arrow*0.65F},{xEnd,centerY},sharedBrush,lw);
				context->DrawLine({centerX-arrow*0.65F,yTop+arrow},{centerX,yTop},sharedBrush,lw);
				context->DrawLine({centerX+arrow*0.65F,yTop+arrow},{centerX,yTop},sharedBrush,lw);
				break;
			}
			case 10: // IsometricDots
			{
				const float dx=(std::max)(8.0F,14.0F*scale);
				const float dy=dx*0.8660254F;
				const int rowStart=static_cast<int>(std::floor((bounds.top-centerY)/dy));
				const int rowEnd=static_cast<int>(std::ceil((bounds.bottom-centerY)/dy));
				const float r=(std::max)(0.9F,scale*1.05F);
				for(int row=rowStart;row<=rowEnd;++row){
					const float y=centerY+static_cast<float>(row)*dy;
					const float oddOffset=(row&1)?(dx*0.5F):0.0F;
					const float startX=centerX+oddOffset-std::floor((centerX+oddOffset-bounds.left)/dx)*dx;
					for(float x=startX;x<bounds.right;x+=dx)
						context->FillEllipse(D2D1::Ellipse({x,y},r,r),sharedBrush);
				}
				break;
			}
			default:
				break;
			}
		}

		context->PopAxisAlignedClip();sharedBrush->SetColor(previous);
	}
}

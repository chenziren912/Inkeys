#pragma once

#include <cstdint>

namespace Inkeys
{
	// Canonical action IDs shared by PageControl, Bar.Scene, WhiteboardControlsHost, and NativeSurface.
	enum class WbNativeAction : std::uint32_t
	{
		// Tools
		Select = 100,
		Lasso = 101,
		InsertImage = 102,
		InsertText = 103,
		InsertSticky = 104,
		InsertMindMap = 105,
		FunctionPlot = 106,
		Solid3D = 107,
		Ruler = 108,
		SetSquare = 109,
		Protractor = 110,
		Compass = 111,
		SmartPenToggle = 112,
		ShapePicker = 113,

		// Classroom
		Curtain = 200,
		Spotlight = 201,
		Magnifier = 202,
		ScratchMask = 203,
		MiniBoard = 204,
		Timer = 205,
		RollCall = 206,
		Dice = 207,
		LotDraw = 208,

		// Pages
		TogglePageDrawer = 300,

		// Export / File
		ExportPdf = 400,
		ExportPng = 401,
		ExportJpg = 402,
		ExportBmp = 403,
		SaveProject = 404,
		OpenProject = 405,

		// Background
		PickBgImage = 500,
		ClearBgImage = 501
	};

	[[nodiscard]] constexpr bool IsValidWbNativeAction(std::uint32_t action) noexcept
	{
		return (action >= 100u && action <= 113u) ||
			(action >= 200u && action <= 208u) ||
			action == 300u ||
			(action >= 400u && action <= 405u) ||
			action == 500u || action == 501u;
	}
}

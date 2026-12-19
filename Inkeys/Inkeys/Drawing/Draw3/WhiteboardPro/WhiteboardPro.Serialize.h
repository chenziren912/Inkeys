#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "WhiteboardPro.Types.h"

namespace Inkeys::WhiteboardPro
{
	struct WbSerializeResult
	{
		bool ok = false;
		std::string error;

		[[nodiscard]] explicit operator bool() const noexcept { return ok; }
	};

	// RFC-4648 Base64 codec (used for embedded assets and WbMaskData alpha buffers).
	[[nodiscard]] std::string Base64Encode(const std::uint8_t* data, std::size_t size);
	[[nodiscard]] std::string Base64Encode(const std::vector<std::uint8_t>& bytes);
	bool Base64Decode(
		std::string_view encoded,
		std::vector<std::uint8_t>& outBytes,
		std::string* outError = nullptr);

	// Self-contained RFC-8259 UTF-8 JSON serializer/parser for `.inkb` native format.
	// Safe against malformed/truncated/wrong-schema inputs (never throws).
	WbSerializeResult SaveToJsonString(
		const WbDocument& doc,
		std::string& outJson,
		bool pretty = false);
	WbSerializeResult LoadFromJsonString(
		std::string_view json,
		WbDocument& outDoc);

	WbSerializeResult SaveToFile(
		const WbDocument& doc,
		const std::filesystem::path& path,
		bool pretty = false);
	WbSerializeResult LoadFromFile(
		const std::filesystem::path& path,
		WbDocument& outDoc);

	WbSerializeResult SaveToFileUtf8(
		const WbDocument& doc,
		std::string_view utf8Path,
		bool pretty = false);
	WbSerializeResult LoadFromFileUtf8(
		std::string_view utf8Path,
		WbDocument& outDoc);
}

#pragma once

#include "WhiteboardPro.Types.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Inkeys::WhiteboardPro {

enum class WbExportFormat : std::uint8_t {
    Png = 0,
    Jpg,
    Bmp,
    Pdf,
    Inkb
};

struct WbExportOptions {
    int scale = 1;                    // 1, 2, or 3 (clamped to 1..4)
    int baseWidth = 1280;             // Logical page width in px at scale=1
    int baseHeight = 720;             // Logical page height in px at scale=1
    bool includeBackground = true;
    bool includePattern = true;
    int jpegQuality = 90;             // 1..100
    std::vector<std::size_t> pageIndices; // Empty = export all pages
    int marginPx = 0;                 // Margin in logical px (scaled by `scale`)
    WbExportFormat exportFormat = WbExportFormat::Png;
    WbRect sourceWorldBounds{};       // Optional world rect override; empty = page viewport
    std::string pdfTitle;
    std::string pdfAuthor;
    std::string pdfSubject;
};

// Pure-CPU RGBA8 software surface (row-major, top-to-bottom).
struct WbPixelBuffer {
    int width = 0;
    int height = 0;
    bool premultiplied = false;
    std::vector<std::uint8_t> pixels; // width * height * 4

    [[nodiscard]] bool IsValid() const noexcept;
    [[nodiscard]] std::size_t ByteCount() const noexcept;

    void Resize(int w, int h, WbColor fill = WbColor::Transparent(), bool isPremultiplied = false);
    void Clear(WbColor fill);

    void SetPixel(int x, int y, WbColor color);
    [[nodiscard]] WbColor GetPixel(int x, int y) const noexcept;
    // Alpha-blends a straight RGBA8 source color over (x, y).
    void BlendPixel(int x, int y, WbColor src, float coverage = 1.0f);

    // Converts pixels to straight RGBA8 or premultiplied RGBA8 copy.
    [[nodiscard]] WbPixelBuffer ToStraight() const;
    [[nodiscard]] WbPixelBuffer ToPremultiplied() const;

    // Converts pixels to row-major RGB24 (top-to-bottom), compositing over bgColor.
    [[nodiscard]] std::vector<std::uint8_t> ToRgbBytes(WbColor bgColor = WbColor::White()) const;
    // Converts pixels to row-major BGRA8 (top-to-bottom) for Direct2D/GDI interop.
    [[nodiscard]] std::vector<std::uint8_t> ToBgraBytes() const;
    [[nodiscard]] static WbPixelBuffer FromBgraBytes(
        int w, int h, const std::vector<std::uint8_t>& bgra, bool isPremultiplied = false);
};

// Software anti-aliased rasterizer primitives (straight RGBA8 target).
namespace Raster {
    void FillRect(WbPixelBuffer& dst, float x, float y, float w, float h, WbColor color);
    void StrokeRect(WbPixelBuffer& dst, float x, float y, float w, float h, float strokeWidth, WbColor color, bool dashed = false);
    void FillRoundRect(WbPixelBuffer& dst, float x, float y, float w, float h, float radius, WbColor color);
    void StrokeRoundRect(WbPixelBuffer& dst, float x, float y, float w, float h, float radius, float strokeWidth, WbColor color, bool dashed = false);
    void FillCircle(WbPixelBuffer& dst, float cx, float cy, float radius, WbColor color);
    void StrokeCircle(WbPixelBuffer& dst, float cx, float cy, float radius, float strokeWidth, WbColor color, bool dashed = false);
    void FillEllipse(WbPixelBuffer& dst, float cx, float cy, float rx, float ry, WbColor color);
    void StrokeEllipse(WbPixelBuffer& dst, float cx, float cy, float rx, float ry, float strokeWidth, WbColor color, bool dashed = false);
    void DrawLine(WbPixelBuffer& dst, WbVec2 a, WbVec2 b, float width, WbColor color, bool dashed = false, float dashLen = 10.0f, float gapLen = 6.0f);
    void DrawArrow(WbPixelBuffer& dst, WbVec2 a, WbVec2 b, float width, WbColor color, bool doubleEnded = false);
    void FillPolygon(WbPixelBuffer& dst, const std::vector<WbVec2>& pts, WbColor color);
    void StrokePolygon(WbPixelBuffer& dst, const std::vector<WbVec2>& pts, float width, WbColor color, bool closed = true, bool dashed = false);
    void DrawQuadraticBezier(WbPixelBuffer& dst, WbVec2 p0, WbVec2 p1, WbVec2 p2, float width, WbColor color, int segments = 24);
    void DrawCubicBezier(WbPixelBuffer& dst, WbVec2 p0, WbVec2 p1, WbVec2 p2, WbVec2 p3, float width, WbColor color, int segments = 32);
    void DrawBitmapText(WbPixelBuffer& dst, const std::string& utf8, float x, float y, float maxWidth, float fontSize, WbColor color, WbTextAlign align = WbTextAlign::Left, bool wordWrap = true, bool bold = false, bool underline = false);
    void DrawPattern(WbPixelBuffer& dst, WbExtendedPattern pattern, WbColor bgColor, WbColor patternColor, float panX, float panY, float zoom);
    void BlitImage(WbPixelBuffer& dst, const WbPixelBuffer& src, const WbRect& cropNorm, const WbRect& localBounds, const WbTransform& xform, float opacity, bool flipX, bool flipY);
} // namespace Raster

struct WbDecodedImage {
    WbPixelBuffer buffer;
    std::vector<std::uint8_t> pngBytes; // Normalized PNG bytes suitable for embedding into .inkb
    int originalWidth = 0;
    int originalHeight = 0;
    std::string mimeType;
};

struct WbExportFileOutput {
    std::string suggestedFilename;
    std::vector<std::uint8_t> bytes;
};

// Optional hook allowing Direct2D/DirectWrite renderer to supply ultra-crisp page pixels.
// Return an invalid WbPixelBuffer to fall back automatically to RenderPageSoftware.
using WbRenderPageCallback = std::function<WbPixelBuffer(
    const WbDocument& doc, std::size_t pageIndex, const WbExportOptions& options)>;

// Optional custom asset image decoder (defaults to WIC on Windows + built-in BMP decoder).
using WbImageDecodeCallback = std::function<bool(
    const WbAsset& asset, WbPixelBuffer& outBuffer)>;

// Pure-CPU full page renderer (supports all 11 patterns, strokes, 24 shapes incl. functions
// and 3D solids, images via BMP/WIC, text/sticky notes, mind maps, and scratch masks).
[[nodiscard]] WbPixelBuffer RenderPageSoftware(
    const WbDocument& doc,
    std::size_t pageIndex,
    const WbExportOptions& options,
    WbImageDecodeCallback imageDecoder = {});

// Pure-C++ 24-bit bottom-up BMP encoder (works on all platforms without WIC).
[[nodiscard]] std::vector<std::uint8_t> EncodeBmpBytes(
    const WbPixelBuffer& buf, WbColor bgColor = WbColor::White());
bool SaveBmpFile(
    const WbPixelBuffer& buf, const std::filesystem::path& path, WbColor bgColor = WbColor::White());

// Pure-C++ uncompressed 24/32-bit BMP decoder (useful for headless tests & fallback).
bool DecodeBmpBytes(const std::vector<std::uint8_t>& bytes, WbPixelBuffer& outBuffer);

// Resolves options.pageIndices against doc.pages.size() (empty = all pages).
[[nodiscard]] std::vector<std::size_t> ResolveExportPageIndices(
    const WbDocument& doc, const WbExportOptions& options);

// Multi-page PDF export. Uses renderPage callback if supplied, else RenderPageSoftware.
// On Windows uses WIC JPEG (/DCTDecode) for compact PDFs; falls back to raw RGB24 otherwise.
[[nodiscard]] std::vector<std::uint8_t> ExportPagesToPdf(
    const WbDocument& doc,
    const WbExportOptions& options,
    WbRenderPageCallback renderPage = {});

// High-level export to in-memory named files.
// - PNG/JPG/BMP: emits page_01.<ext>, page_02.<ext>, ...
// - PDF: emits a single merged document.pdf
[[nodiscard]] std::vector<WbExportFileOutput> ExportDocumentToBytes(
    const WbDocument& doc,
    const WbExportOptions& options,
    WbRenderPageCallback renderPage = {});

// High-level export writing directly to disk.
// - For PDF (or single-page image with matching file extension), writes to `targetPath`.
// - Otherwise treats `targetPath` as an output directory and writes page_01.<ext>, ...
bool ExportDocumentToFiles(
    const WbDocument& doc,
    const std::filesystem::path& targetPath,
    const WbExportOptions& options,
    WbRenderPageCallback renderPage = {},
    std::vector<std::filesystem::path>* outWrittenPaths = nullptr);

#ifdef _WIN32
// Windows WIC image codecs (safe CoInitializeEx / RPC_E_CHANGED_MODE handling).
bool EncodePngWic(const WbPixelBuffer& buf, std::vector<std::uint8_t>& outBytes);
bool EncodePngWicToFile(const WbPixelBuffer& buf, const std::filesystem::path& path);

bool EncodeJpegWic(const WbPixelBuffer& buf, int quality, std::vector<std::uint8_t>& outBytes,
                   WbColor bgColor = WbColor::White());
bool EncodeJpegWicToFile(const WbPixelBuffer& buf, int quality, const std::filesystem::path& path,
                         WbColor bgColor = WbColor::White());

bool EncodeBmpWic(const WbPixelBuffer& buf, std::vector<std::uint8_t>& outBytes,
                  WbColor bgColor = WbColor::White());
bool EncodeBmpWicToFile(const WbPixelBuffer& buf, const std::filesystem::path& path,
                        WbColor bgColor = WbColor::White());

// Decodes PNG/JPG/BMP/GIF/TIFF/WebP from memory or file -> straight RGBA8 + normalized PNG bytes.
bool DecodeImageWic(const std::vector<std::uint8_t>& bytes, WbDecodedImage& outImage);
bool DecodeImageWicFromFile(const std::filesystem::path& path, WbDecodedImage& outImage);

// Copies PNG + CF_DIBV5 + CF_DIB to clipboard for broad compatibility (WeChat/QQ/Word/PPT).
bool CopyImageToClipboard(HWND hwnd, const WbPixelBuffer& buf, WbColor bgColor = WbColor::White());

// Loads image from clipboard (priority: registered "PNG" -> CF_DIBV5 -> CF_DIB -> CF_BITMAP).
bool LoadImageFromClipboard(HWND hwnd, WbDecodedImage& outImage);
#endif

} // namespace Inkeys::WhiteboardPro

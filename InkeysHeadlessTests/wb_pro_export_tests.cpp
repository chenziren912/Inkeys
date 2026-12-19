#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.Export.h"
#include "../Inkeys/Inkeys/Drawing/Draw3/WhiteboardPro/WhiteboardPro.PdfWriter.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace Inkeys::WhiteboardPro;

int g_failures = 0;

void Check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::cerr << "[FAIL] wb_pro_export_tests.cpp:" << line << ": " << expr << '\n';
        ++g_failures;
    }
}

#define WB_CHECK(expr) Check((expr), #expr, __LINE__)

std::string BytesToString(const std::vector<std::uint8_t>& b) {
    return std::string(reinterpret_cast<const char*>(b.data()), b.size());
}

std::uint16_t ReadLe16(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint16_t>(b[off]) | (static_cast<std::uint16_t>(b[off + 1u]) << 8);
}

std::uint32_t ReadLe32(const std::vector<std::uint8_t>& b, std::size_t off) {
    return static_cast<std::uint32_t>(b[off]) |
           (static_cast<std::uint32_t>(b[off + 1u]) << 8) |
           (static_cast<std::uint32_t>(b[off + 2u]) << 16) |
           (static_cast<std::uint32_t>(b[off + 3u]) << 24);
}

int CountDiffPixels(const WbPixelBuffer& buf, WbColor ref, int tol = 4) {
    int count = 0;
    for (int y = 0; y < buf.height; ++y) {
        for (int x = 0; x < buf.width; ++x) {
            const WbColor p = buf.GetPixel(x, y);
            if (std::abs(static_cast<int>(p.r) - static_cast<int>(ref.r)) > tol ||
                std::abs(static_cast<int>(p.g) - static_cast<int>(ref.g)) > tol ||
                std::abs(static_cast<int>(p.b) - static_cast<int>(ref.b)) > tol) {
                ++count;
            }
        }
    }
    return count;
}

bool ValidatePdfStructure(const std::vector<std::uint8_t>& pdf, int expectedPages,
                          bool expectDctDecode, bool expectRawRgbCheck) {
    if (pdf.size() < 64u) return false;
    const std::string s = BytesToString(pdf);
    if (s.rfind("%PDF-1.4\n", 0) != 0) return false;
    if (s.find("/Type /Catalog") == std::string::npos) return false;
    if (s.find("/Type /Pages") == std::string::npos) return false;
    if (s.find("/Count " + std::to_string(expectedPages)) == std::string::npos) return false;
    if (expectDctDecode && s.find("/Filter /DCTDecode") == std::string::npos) return false;
    if (expectRawRgbCheck && s.find("/ColorSpace /DeviceRGB") == std::string::npos) return false;

    const std::size_t eofPos = s.rfind("%%EOF");
    if (eofPos == std::string::npos) return false;

    const std::size_t startXrefPos = s.rfind("startxref\n", eofPos);
    if (startXrefPos == std::string::npos) return false;
    const std::size_t numStart = startXrefPos + 10u;
    const std::size_t numEnd = s.find('\n', numStart);
    if (numEnd == std::string::npos) return false;

    const std::size_t xrefOffset = static_cast<std::size_t>(std::stoull(s.substr(numStart, numEnd - numStart)));
    if (xrefOffset >= s.size() || s.compare(xrefOffset, 5u, "xref\n") != 0) return false;

    const std::size_t rangeStart = xrefOffset + 5u;
    const std::size_t rangeEnd = s.find('\n', rangeStart);
    if (rangeEnd == std::string::npos) return false;
    const std::string rangeLine = s.substr(rangeStart, rangeEnd - rangeStart);
    const std::size_t spacePos = rangeLine.find(' ');
    if (spacePos == std::string::npos) return false;
    const std::size_t firstObj = static_cast<std::size_t>(std::stoull(rangeLine.substr(0, spacePos)));
    const std::size_t count = static_cast<std::size_t>(std::stoull(rangeLine.substr(spacePos + 1u)));
    const std::size_t expectedCount = 4u + static_cast<std::size_t>(expectedPages) * 3u;
    if (firstObj != 0u || count != expectedCount) return false;

    // Verify every xref entry is exactly 20 bytes and points to `<id> 0 obj\n`.
    std::size_t entryPos = rangeEnd + 1u;
    for (std::size_t i = 0; i < count; ++i) {
        if (entryPos + 20u > s.size()) return false;
        const std::string entry = s.substr(entryPos, 20u);
        if (entry[10] != ' ' || entry[16] != ' ' || entry[18] != ' ' || entry[19] != '\n') return false;
        const std::size_t objOffset = static_cast<std::size_t>(std::stoull(entry.substr(0, 10u)));
        if (i == 0u) {
            if (entry[17] != 'f') return false;
        } else {
            if (entry[17] != 'n') return false;
            const std::string expectedHdr = std::to_string(i) + " 0 obj\n";
            if (objOffset + expectedHdr.size() > s.size()) return false;
            if (s.compare(objOffset, expectedHdr.size(), expectedHdr) != 0) return false;
        }
        entryPos += 20u;
    }
    return true;
}

std::vector<std::uint8_t> ReadFileBytes(const std::filesystem::path& p) {
    std::ifstream ifs(p, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return {};
    const std::streamoff sz = ifs.tellg();
    if (sz <= 0) return {};
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(sz));
    ifs.read(reinterpret_cast<char*>(out.data()), sz);
    return out;
}

void TestPdfWriter() {
    // Empty PDF validity
    {
        WbPdfWriter pdf;
        const auto bytes = pdf.BuildPdfBytes();
        WB_CHECK(ValidatePdfStructure(bytes, 0, false, false));
    }

    // Invalid inputs rejected cleanly
    {
        WbPdfWriter pdf;
        WB_CHECK(!pdf.AddRgbPage(0, 10, { 0, 0, 0 }, 100.0, 100.0));
        WB_CHECK(!pdf.AddRgbPage(2, 2, { 1, 2, 3 }, 100.0, 100.0));
        WB_CHECK(!pdf.AddRgbPage(1, 1, { 1, 2, 3 }, -10.0, 100.0));
        WB_CHECK(!pdf.AddJpegPage(1, 1, { 0x00, 0x01, 0x02, 0x03 }, 100.0, 100.0));
        WB_CHECK(pdf.PageCount() == 0u);
    }

    // Multi-page raw RGB + fake minimal DCT stream + Unicode metadata + SavePdfFile
    {
        WbPdfWriter pdf;
        pdf.SetTitle("Math \xE8\xAF\xBE\xE4\xBB\xB6 (v1)");
        pdf.SetAuthor("Teacher");
        pdf.SetCreator("Inkeys WhiteboardPro");

        std::vector<std::uint8_t> rgb(2u * 2u * 3u, 0u);
        rgb[0] = 255; rgb[1] = 0; rgb[2] = 0;
        rgb[3] = 0;   rgb[4] = 255; rgb[5] = 0;
        rgb[6] = 0;   rgb[7] = 0; rgb[8] = 255;
        rgb[9] = 255; rgb[10] = 255; rgb[11] = 0;
        WB_CHECK(pdf.AddRgbPage(2, 2, rgb, 144.0, 144.0));

        // Minimal synthetic JPEG header with SOF0 (3 components) + EOI for structural test
        const std::vector<std::uint8_t> fakeJpeg = {
            0xFF, 0xD8, 0xFF, 0xC0, 0x00, 0x11, 0x08, 0x00, 0x02, 0x00, 0x02,
            0x03, 0x01, 0x11, 0x00, 0x02, 0x11, 0x00, 0x03, 0x11, 0x00, 0xFF, 0xD9
        };
        WB_CHECK(pdf.AddJpegPage(2, 2, fakeJpeg, 200.0, 100.0));

        // RGBA convenience compositing
        std::vector<std::uint8_t> rgba = { 255, 0, 0, 128 };
        WB_CHECK(pdf.AddRgbaPage(1, 1, rgba, 72.0, 72.0, 255, 255, 255));
        WB_CHECK(pdf.PageCount() == 3u);

        const auto bytes = pdf.BuildPdfBytes();
        WB_CHECK(ValidatePdfStructure(bytes, 3, true, true));
        const std::string s = BytesToString(bytes);
        WB_CHECK(s.find("/Title <FEFF") != std::string::npos); // UTF-16BE metadata
        WB_CHECK(s.find("/Author (Teacher)") != std::string::npos);
        WB_CHECK(s.find("/Creator (Inkeys WhiteboardPro)") != std::string::npos);

        const std::filesystem::path tmpPdf =
            std::filesystem::temp_directory_path() / "wb_pro_export_test_dir" / "sample.pdf";
        WB_CHECK(pdf.SavePdfFile(tmpPdf));
        const auto diskBytes = ReadFileBytes(tmpPdf);
        WB_CHECK(diskBytes == bytes);
        std::error_code ec;
        std::filesystem::remove_all(tmpPdf.parent_path(), ec);
    }
}

void TestBmpAndPixelBuffer() {
    // Odd width (5x3) exercises 4-byte BMP row stride padding!
    WbPixelBuffer buf;
    buf.Resize(5, 3, WbColor::White(), false);
    buf.SetPixel(0, 0, WbColor::FromRgba(255, 0, 0, 255));
    buf.SetPixel(4, 0, WbColor::FromRgba(0, 255, 0, 255));
    buf.SetPixel(2, 1, WbColor::FromRgba(0, 0, 255, 255));
    buf.SetPixel(4, 2, WbColor::FromRgba(12, 34, 56, 255));

    const auto bmp = EncodeBmpBytes(buf);
    // Stride = ((5*3)+3)&~3 = 16 bytes; 3 rows = 48; total = 54 + 48 = 102 bytes.
    WB_CHECK(bmp.size() == 102u);
    WB_CHECK(bmp[0] == 'B' && bmp[1] == 'M');
    WB_CHECK(ReadLe32(bmp, 2u) == 102u);
    WB_CHECK(ReadLe32(bmp, 10u) == 54u);
    WB_CHECK(ReadLe32(bmp, 14u) == 40u);
    WB_CHECK(ReadLe32(bmp, 18u) == 5u);
    WB_CHECK(ReadLe32(bmp, 22u) == 3u);
    WB_CHECK(ReadLe16(bmp, 28u) == 24u);

    WbPixelBuffer decoded;
    WB_CHECK(DecodeBmpBytes(bmp, decoded));
    WB_CHECK(decoded.width == 5 && decoded.height == 3);
    WB_CHECK(decoded.GetPixel(0, 0) == WbColor::FromRgba(255, 0, 0, 255));
    WB_CHECK(decoded.GetPixel(4, 0) == WbColor::FromRgba(0, 255, 0, 255));
    WB_CHECK(decoded.GetPixel(2, 1) == WbColor::FromRgba(0, 0, 255, 255));
    WB_CHECK(decoded.GetPixel(4, 2) == WbColor::FromRgba(12, 34, 56, 255));

    // Straight <-> premultiplied & BGRA interop
    WbPixelBuffer alphaBuf;
    alphaBuf.Resize(2, 1, WbColor::Transparent(), false);
    alphaBuf.SetPixel(0, 0, WbColor::FromRgba(200, 100, 50, 128));
    const WbPixelBuffer premul = alphaBuf.ToPremultiplied();
    WB_CHECK(premul.premultiplied);
    WB_CHECK(std::abs(static_cast<int>(premul.GetPixel(0, 0).r) - 100) <= 1);
    const WbPixelBuffer back = premul.ToStraight();
    WB_CHECK(!back.premultiplied);
    WB_CHECK(std::abs(static_cast<int>(back.GetPixel(0, 0).r) - 200) <= 2);

    const auto bgra = alphaBuf.ToBgraBytes();
    const WbPixelBuffer fromBgra = WbPixelBuffer::FromBgraBytes(2, 1, bgra, false);
    WB_CHECK(fromBgra.GetPixel(0, 0) == alphaBuf.GetPixel(0, 0));
}

void TestRasterizerPatternsAndObjects() {
    // All 11 patterns
    const WbExtendedPattern patterns[] = {
        WbExtendedPattern::Blank, WbExtendedPattern::Dots, WbExtendedPattern::Grid,
        WbExtendedPattern::RuledLines, WbExtendedPattern::TianZiGe, WbExtendedPattern::MiZiGe,
        WbExtendedPattern::PinyinGrid, WbExtendedPattern::EnglishFourLine,
        WbExtendedPattern::MusicStaff, WbExtendedPattern::CoordinateAxes,
        WbExtendedPattern::IsometricDots
    };
    for (WbExtendedPattern pat : patterns) {
        WbPixelBuffer light;
        light.Resize(240, 160, WbColor::White(), false);
        Raster::DrawPattern(light, pat, WbColor::White(), WbColor::Transparent(), 0.0f, 0.0f, 1.0f);
        if (pat == WbExtendedPattern::Blank) {
            WB_CHECK(CountDiffPixels(light, WbColor::White()) == 0);
        } else {
            WB_CHECK(CountDiffPixels(light, WbColor::White()) > 10);
        }
    }

    // Scene with strokes, shapes, function plot, 3D solid, text, sticky note, mind map, image, mask
    WbDocument doc;
    doc.title = "Export Scene";
    WbPage p1;
    p1.id = 1;
    p1.name = "Page 1";
    p1.bgColor = WbColor::White();
    p1.pattern = WbExtendedPattern::Grid;

    // 1. Stroke
    WbObject stObj;
    stObj.id = 10;
    stObj.kind = WbObjectKind::StrokeGroup;
    stObj.zOrder = 1;
    WbStrokeData st;
    st.style = WbPenStyle::Ballpoint;
    st.color = WbColor::Red();
    st.baseWidth = 6.0f;
    st.points = { {20, 20, 1.0f, 0.0f}, {120, 60, 1.2f, 0.1f}, {180, 30, 0.8f, 0.2f} };
    stObj.strokes.push_back(st);
    p1.objects.push_back(stObj);

    // 2. Filled rect shape
    WbObject rectObj;
    rectObj.id = 11;
    rectObj.kind = WbObjectKind::Shape;
    rectObj.zOrder = 2;
    rectObj.localBounds = { 200, 20, 100, 80 };
    rectObj.shape.kind = WbShapeKind::Rect;
    rectObj.shape.fillColor = WbColor::Blue();
    rectObj.shape.strokeColor = WbColor::Black();
    rectObj.shape.strokeWidth = 2.0f;
    p1.objects.push_back(rectObj);

    // 3. Function plot (Tangent with asymptotes)
    WbObject fnObj;
    fnObj.id = 12;
    fnObj.kind = WbObjectKind::Shape;
    fnObj.zOrder = 3;
    fnObj.localBounds = { 20, 100, 160, 120 };
    fnObj.shape.kind = WbShapeKind::FunctionPlot;
    fnObj.shape.functionKind = WbFunctionKind::Tangent;
    fnObj.shape.strokeColor = WbColor::Purple();
    p1.objects.push_back(fnObj);

    // 4. 3D Solid Cube
    WbObject cubeObj;
    cubeObj.id = 13;
    cubeObj.kind = WbObjectKind::Shape;
    cubeObj.zOrder = 4;
    cubeObj.localBounds = { 200, 120, 100, 100 };
    cubeObj.shape.kind = WbShapeKind::SolidCube;
    cubeObj.shape.strokeColor = WbColor::Green();
    p1.objects.push_back(cubeObj);

    // 5. Sticky note with text
    WbObject noteObj;
    noteObj.id = 14;
    noteObj.kind = WbObjectKind::StickyNote;
    noteObj.zOrder = 5;
    noteObj.localBounds = { 320, 20, 140, 80 };
    noteObj.text.text = "Hello\nWorld!";
    noteObj.text.style.fontSize = 16.0f;
    p1.objects.push_back(noteObj);

    // 6. Mind map
    WbObject mmObj;
    mmObj.id = 15;
    mmObj.kind = WbObjectKind::MindMap;
    mmObj.zOrder = 6;
    mmObj.mindMap.layout = WbMindMapLayout::TreeRight;
    mmObj.mindMap.rootId = 1;
    mmObj.mindMap.nodes = {
        { 1, 0, "Root", WbColor::Blue(), WbColor::White(), false, { 320, 140, 70, 34 } },
        { 2, 1, "Child", WbColor::Orange(), WbColor::White(), false, { 420, 140, 60, 34 } }
    };
    p1.objects.push_back(mmObj);

    // 7. Embedded BMP asset image
    WbPixelBuffer assetImg;
    assetImg.Resize(8, 8, WbColor::Cyan(), false);
    WbAsset bmpAsset;
    bmpAsset.id = 99;
    bmpAsset.mimeType = "image/bmp";
    bmpAsset.bytes = EncodeBmpBytes(assetImg);
    doc.assets.push_back(bmpAsset);

    WbObject imgObj;
    imgObj.id = 16;
    imgObj.kind = WbObjectKind::Image;
    imgObj.zOrder = 7;
    imgObj.localBounds = { 20, 240, 60, 60 };
    imgObj.image.assetId = 99;
    p1.objects.push_back(imgObj);

    // 8. Scratch mask partially covering a solid red shape beneath it
    WbObject underObj;
    underObj.id = 17;
    underObj.kind = WbObjectKind::Shape;
    underObj.zOrder = 8;
    underObj.localBounds = { 120, 240, 100, 60 };
    underObj.shape.kind = WbShapeKind::Rect;
    underObj.shape.fillColor = WbColor::FromRgba(255, 0, 0, 255);
    underObj.shape.strokeColor = WbColor::Transparent();
    p1.objects.push_back(underObj);

    WbObject maskObj;
    maskObj.id = 18;
    maskObj.kind = WbObjectKind::Mask;
    maskObj.zOrder = 9;
    maskObj.mask.bounds = { 120, 240, 100, 60 };
    maskObj.mask.gridW = 2;
    maskObj.mask.gridH = 1;
    maskObj.mask.alpha = { 255u, 0u }; // left half covered, right half revealed
    maskObj.mask.color = WbColor::FromRgba(10, 20, 30, 255);
    p1.objects.push_back(maskObj);

    doc.pages.push_back(p1);

    // Page 2 for multi-page export tests
    WbPage p2;
    p2.id = 2;
    p2.name = "Page 2";
    p2.bgColor = WbColor::DarkBoard();
    p2.pattern = WbExtendedPattern::TianZiGe;
    doc.pages.push_back(p2);

    WbExportOptions opts;
    opts.baseWidth = 512;
    opts.baseHeight = 320;
    opts.scale = 1;
    opts.includeBackground = true;
    opts.includePattern = true;

    const WbPixelBuffer rendered = RenderPageSoftware(doc, 0, opts);
    WB_CHECK(rendered.IsValid());
    WB_CHECK(rendered.width == 512 && rendered.height == 320);

    // Verify blue filled rect center
    const WbColor blueCenter = rendered.GetPixel(250, 60);
    WB_CHECK(blueCenter.b > 200 && blueCenter.r < 80);

    // Verify cyan BMP asset blit
    const WbColor cyanPx = rendered.GetPixel(50, 270);
    WB_CHECK(cyanPx.g > 150 && cyanPx.b > 180 && cyanPx.r < 40);

    // Verify mask: left half covered by (10,20,30), right half reveals red (255,0,0)
    const WbColor covered = rendered.GetPixel(140, 270);
    WB_CHECK(covered.r < 30 && covered.g < 40 && covered.b < 50);
    const WbColor revealed = rendered.GetPixel(200, 270);
    WB_CHECK(revealed.r > 220 && revealed.g < 30 && revealed.b < 30);

    // Verify sticky note yellow pixel
    const WbColor stickyPx = rendered.GetPixel(330, 90);
    WB_CHECK(stickyPx.r > 220 && stickyPx.g > 210 && stickyPx.b > 120);

    // Verify scale=2 doubles buffer size
    opts.scale = 2;
    const WbPixelBuffer rendered2x = RenderPageSoftware(doc, 0, opts);
    WB_CHECK(rendered2x.width == 1024 && rendered2x.height == 640);

    // Verify multi-page BMP ExportDocumentToFiles
    opts.scale = 1;
    opts.exportFormat = WbExportFormat::Bmp;
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "wb_pro_export_files_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::vector<std::filesystem::path> written;
    WB_CHECK(ExportDocumentToFiles(doc, tmpDir, opts, {}, &written));
    WB_CHECK(written.size() == 2u);
    WB_CHECK(written[0].filename().string() == "page_01.bmp");
    WB_CHECK(written[1].filename().string() == "page_02.bmp");
    WbPixelBuffer page2Decoded;
    WB_CHECK(DecodeBmpBytes(ReadFileBytes(written[1]), page2Decoded));
    WB_CHECK(page2Decoded.width == 512 && page2Decoded.height == 320);

    // Verify PDF export with custom render callback & subset pageIndices
    opts.exportFormat = WbExportFormat::Pdf;
    opts.pageIndices = { 1u };
    int callbackCount = 0;
    const std::filesystem::path pdfPath = tmpDir / "selected.pdf";
    auto cb = [&](const WbDocument&, std::size_t idx, const WbExportOptions&) {
        ++callbackCount;
        WB_CHECK(idx == 1u);
        WbPixelBuffer custom;
        custom.Resize(16, 12, WbColor::Green(), false);
        return custom;
    };
    WB_CHECK(ExportDocumentToFiles(doc, pdfPath, opts, cb, &written));
    WB_CHECK(callbackCount == 1);
    WB_CHECK(written.size() == 1u && written[0] == pdfPath);
    const auto pdfDisk = ReadFileBytes(pdfPath);
#ifdef _WIN32
    WB_CHECK(ValidatePdfStructure(pdfDisk, 1, true, false));
#else
    WB_CHECK(ValidatePdfStructure(pdfDisk, 1, false, true));
#endif

    std::filesystem::remove_all(tmpDir, ec);
}

#ifdef _WIN32
void TestWicCodecs() {
    WbPixelBuffer src;
    src.Resize(32, 24, WbColor::Transparent(), false);
    Raster::FillRect(src, 0, 0, 16, 24, WbColor::FromRgba(230, 50, 40, 255));
    Raster::FillRect(src, 16, 0, 16, 24, WbColor::FromRgba(40, 120, 240, 128));

    // PNG round-trip (lossless with alpha)
    std::vector<std::uint8_t> png;
    WB_CHECK(EncodePngWic(src, png));
    WB_CHECK(png.size() > 8u && png[0] == 0x89u && png[1] == 'P' && png[2] == 'N' && png[3] == 'G');

    WbDecodedImage decPng;
    WB_CHECK(DecodeImageWic(png, decPng));
    WB_CHECK(decPng.mimeType == "image/png");
    WB_CHECK(decPng.originalWidth == 32 && decPng.originalHeight == 24);
    WB_CHECK(decPng.buffer.GetPixel(4, 4) == WbColor::FromRgba(230, 50, 40, 255));
    WB_CHECK(decPng.buffer.GetPixel(24, 12) == WbColor::FromRgba(40, 120, 240, 128));
    WB_CHECK(!decPng.pngBytes.empty());

    // JPEG round-trip
    std::vector<std::uint8_t> jpg;
    WB_CHECK(EncodeJpegWic(src, 92, jpg, WbColor::White()));
    WB_CHECK(jpg.size() > 4u && jpg[0] == 0xFFu && jpg[1] == 0xD8u);
    WbDecodedImage decJpg;
    WB_CHECK(DecodeImageWic(jpg, decJpg));
    WB_CHECK(decJpg.mimeType == "image/jpeg");
    WB_CHECK(decJpg.buffer.width == 32 && decJpg.buffer.height == 24);
    const WbColor jpgRed = decJpg.buffer.GetPixel(6, 12);
    WB_CHECK(jpgRed.r > 190 && jpgRed.g < 90 && jpgRed.b < 90);
    WB_CHECK(!decJpg.pngBytes.empty());

    // BMP round-trip via WIC
    std::vector<std::uint8_t> bmp;
    WB_CHECK(EncodeBmpWic(src, bmp, WbColor::White()));
    WB_CHECK(bmp.size() > 54u && bmp[0] == 'B' && bmp[1] == 'M');
    WbDecodedImage decBmp;
    WB_CHECK(DecodeImageWic(bmp, decBmp));
    WB_CHECK(decBmp.mimeType == "image/bmp");
    WB_CHECK(decBmp.buffer.width == 32 && decBmp.buffer.height == 24);
}
#endif

} // namespace

int RunWbProExportTests() {
    g_failures = 0;
    TestPdfWriter();
    TestBmpAndPixelBuffer();
    TestRasterizerPatternsAndObjects();
#ifdef _WIN32
    TestWicCodecs();
#endif
    if (g_failures == 0) {
        std::cout << "[PASS] RunWbProExportTests passed.\n";
    } else {
        std::cerr << "[FAIL] RunWbProExportTests failed with " << g_failures << " failure(s).\n";
    }
    return g_failures;
}

#ifdef WB_PRO_STANDALONE_TEST
int main() {
    return RunWbProExportTests() == 0 ? 0 : 1;
}
#endif

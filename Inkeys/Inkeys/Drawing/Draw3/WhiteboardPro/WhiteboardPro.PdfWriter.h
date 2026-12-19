#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace Inkeys::WhiteboardPro {

struct WbPdfMetadata {
    std::string title;
    std::string author;
    std::string subject;
    std::string creator = "Inkeys WhiteboardPro";
    std::string producer = "Inkeys WhiteboardPro PDF 1.4 Writer";
};

// Pure C++20 zero-dependency multi-page PDF 1.4 writer (ISO 32000-1).
// Supports uncompressed DeviceRGB image pages and JPEG (/DCTDecode) pages.
class WbPdfWriter {
public:
    WbPdfWriter() = default;

    void SetMetadata(const WbPdfMetadata& metadata);
    void SetTitle(std::string title);
    void SetAuthor(std::string author);
    void SetSubject(std::string subject);
    void SetCreator(std::string creator);
    void SetProducer(std::string producer);
    const WbPdfMetadata& Metadata() const noexcept { return m_metadata; }

    // Adds a page containing an uncompressed RGB24 image (row-major, top-to-bottom).
    // Returns false if dimensions/byte count/page size are invalid.
    bool AddRgbPage(int imgW, int imgH, const std::vector<uint8_t>& rgbBytes,
                    double pageWpt, double pageHpt);

    // Adds a page containing an encoded JPEG stream embedded with /Filter /DCTDecode.
    // Detects DeviceGray / DeviceRGB / DeviceCMYK from the JPEG SOF marker when present.
    // Returns false if dimensions, page size, or JPEG header are invalid.
    bool AddJpegPage(int imgW, int imgH, const std::vector<uint8_t>& jpegBytes,
                     double pageWpt, double pageHpt);

    // Convenience overload converting straight RGBA8 pixels into RGB24 composited over bg.
    bool AddRgbaPage(int imgW, int imgH, const std::vector<uint8_t>& rgbaBytes,
                     double pageWpt, double pageHpt,
                     uint8_t bgR = 255, uint8_t bgG = 255, uint8_t bgB = 255);

    void Clear();
    std::size_t PageCount() const noexcept { return m_pages.size(); }

    // Serializes the complete PDF 1.4 document with exact xref byte offsets.
    std::vector<uint8_t> BuildPdfBytes() const;

    // Writes BuildPdfBytes() to disk in binary mode. Creates missing parent directories.
    bool SavePdfFile(const std::filesystem::path& path) const;

private:
    enum class ImageEncoding : uint8_t {
        RawRgb24,
        JpegDct
    };

    struct PdfPage {
        int imgW = 0;
        int imgH = 0;
        double pageWpt = 0.0;
        double pageHpt = 0.0;
        ImageEncoding encoding = ImageEncoding::RawRgb24;
        int jpegComponents = 3;
        std::vector<uint8_t> streamData;
    };

    WbPdfMetadata m_metadata;
    std::vector<PdfPage> m_pages;
};

} // namespace Inkeys::WhiteboardPro

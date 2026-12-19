#include "WhiteboardPro.PdfWriter.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <string_view>

namespace Inkeys::WhiteboardPro {
namespace {

bool IsValidPositiveFinite(double value) noexcept {
    return std::isfinite(value) && value > 0.0;
}

bool ValidateImageDimensions(int imgW, int imgH, std::size_t& outPixelCount) noexcept {
    if (imgW <= 0 || imgH <= 0) {
        return false;
    }
    constexpr std::size_t kMaxDimension = 65536;
    const std::size_t w = static_cast<std::size_t>(imgW);
    const std::size_t h = static_cast<std::size_t>(imgH);
    if (w > kMaxDimension || h > kMaxDimension) {
        return false;
    }
    if (w > (static_cast<std::size_t>(-1) / 4u) / h) {
        return false;
    }
    outPixelCount = w * h;
    return true;
}

void AppendAscii(std::vector<uint8_t>& out, std::string_view text) {
    out.insert(out.end(), text.begin(), text.end());
}

void AppendBytes(std::vector<uint8_t>& out, const std::vector<uint8_t>& data) {
    out.insert(out.end(), data.begin(), data.end());
}

// Formats a floating-point number for PDF without scientific notation and
// independent of the process C/C++ locale.
std::string FormatPdfNumber(double value) {
    if (!std::isfinite(value)) {
        return "0";
    }
    std::ostringstream oss;
    oss.imbue(std::locale::classic());
    oss << std::fixed << std::setprecision(4) << value;
    std::string s = oss.str();
    const auto dotPos = s.find('.');
    if (dotPos != std::string::npos) {
        while (!s.empty() && s.back() == '0') {
            s.pop_back();
        }
        if (!s.empty() && s.back() == '.') {
            s.pop_back();
        }
    }
    if (s == "-0" || s.empty()) {
        return "0";
    }
    return s;
}

bool IsPurePrintableAscii(std::string_view utf8) noexcept {
    for (unsigned char c : utf8) {
        if (c > 0x7Fu) {
            return false;
        }
    }
    return true;
}

std::string EscapePdfAsciiLiteral(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 2);
    out.push_back('(');
    for (unsigned char c : text) {
        switch (c) {
        case '\\': out += "\\\\"; break;
        case '(':  out += "\\(";  break;
        case ')':  out += "\\)";  break;
        case '\r': out += "\\r";  break;
        case '\n': out += "\\n";  break;
        case '\t': out += "\\t";  break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        default:
            if (c < 0x20u || c == 0x7Fu) {
                constexpr char kOct[] = "01234567";
                out.push_back('\\');
                out.push_back(kOct[(c >> 6) & 0x07u]);
                out.push_back(kOct[(c >> 3) & 0x07u]);
                out.push_back(kOct[c & 0x07u]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back(')');
    return out;
}

void AppendUtf16BeHex(std::string& hex, uint16_t unit) {
    constexpr char kHex[] = "0123456789ABCDEF";
    hex.push_back(kHex[(unit >> 12) & 0x0Fu]);
    hex.push_back(kHex[(unit >> 8) & 0x0Fu]);
    hex.push_back(kHex[(unit >> 4) & 0x0Fu]);
    hex.push_back(kHex[unit & 0x0Fu]);
}

uint32_t DecodeNextUtf8(std::string_view s, std::size_t& pos) noexcept {
    const auto b0 = static_cast<unsigned char>(s[pos++]);
    if (b0 < 0x80u) {
        return b0;
    }
    if ((b0 & 0xE0u) == 0xC0u && pos < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        if ((b1 & 0xC0u) == 0x80u) {
            ++pos;
            return ((static_cast<uint32_t>(b0 & 0x1Fu) << 6) | static_cast<uint32_t>(b1 & 0x3Fu));
        }
    } else if ((b0 & 0xF0u) == 0xE0u && pos + 1 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        const auto b2 = static_cast<unsigned char>(s[pos + 1]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            pos += 2;
            return ((static_cast<uint32_t>(b0 & 0x0Fu) << 12) |
                    (static_cast<uint32_t>(b1 & 0x3Fu) << 6) |
                    static_cast<uint32_t>(b2 & 0x3Fu));
        }
    } else if ((b0 & 0xF8u) == 0xF0u && pos + 2 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        const auto b2 = static_cast<unsigned char>(s[pos + 1]);
        const auto b3 = static_cast<unsigned char>(s[pos + 2]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
            pos += 3;
            return ((static_cast<uint32_t>(b0 & 0x07u) << 18) |
                    (static_cast<uint32_t>(b1 & 0x3Fu) << 12) |
                    (static_cast<uint32_t>(b2 & 0x3Fu) << 6) |
                    static_cast<uint32_t>(b3 & 0x3Fu));
        }
    }
    return 0xFFFDu;
}

// Encodes UTF-8 text as either a PDF literal string (pure ASCII) or a UTF-16BE
// hex string with BOM (<FEFF...>) for full Unicode metadata support.
std::string FormatPdfTextString(std::string_view utf8) {
    if (IsPurePrintableAscii(utf8)) {
        return EscapePdfAsciiLiteral(utf8);
    }
    std::string out;
    out.reserve(utf8.size() * 4 + 6);
    out.push_back('<');
    AppendUtf16BeHex(out, 0xFEFFu);
    std::size_t pos = 0;
    while (pos < utf8.size()) {
        const uint32_t cp = DecodeNextUtf8(utf8, pos);
        if (cp <= 0xFFFFu) {
            AppendUtf16BeHex(out, static_cast<uint16_t>(cp));
        } else if (cp <= 0x10FFFFu) {
            const uint32_t u = cp - 0x10000u;
            AppendUtf16BeHex(out, static_cast<uint16_t>(0xD800u + ((u >> 10) & 0x3FFu)));
            AppendUtf16BeHex(out, static_cast<uint16_t>(0xDC00u + (u & 0x3FFu)));
        } else {
            AppendUtf16BeHex(out, 0xFFFDu);
        }
    }
    out.push_back('>');
    return out;
}

// Scans JPEG markers to determine the component count (1=Gray, 3=RGB, 4=CMYK).
// Falls back to 3 if no SOF marker is found.
int DetectJpegComponents(const std::vector<uint8_t>& jpegBytes) noexcept {
    if (jpegBytes.size() < 4 || jpegBytes[0] != 0xFFu || jpegBytes[1] != 0xD8u) {
        return 3;
    }
    std::size_t i = 2;
    while (i + 1 < jpegBytes.size()) {
        if (jpegBytes[i] != 0xFFu) {
            ++i;
            continue;
        }
        while (i < jpegBytes.size() && jpegBytes[i] == 0xFFu) {
            ++i;
        }
        if (i >= jpegBytes.size()) {
            break;
        }
        const uint8_t marker = jpegBytes[i++];
        if (marker == 0xD9u || marker == 0xDAu) { // EOI or SOS
            break;
        }
        if (marker == 0x00u || marker == 0x01u || (marker >= 0xD0u && marker <= 0xD7u)) {
            continue;
        }
        if (i + 1 >= jpegBytes.size()) {
            break;
        }
        const std::size_t segLen =
            (static_cast<std::size_t>(jpegBytes[i]) << 8) | static_cast<std::size_t>(jpegBytes[i + 1]);
        if (segLen < 2 || i + segLen > jpegBytes.size()) {
            break;
        }
        const bool isSof = (marker >= 0xC0u && marker <= 0xCFu) &&
                           marker != 0xC4u && marker != 0xC8u && marker != 0xCCu;
        if (isSof && segLen >= 8) {
            const int comps = static_cast<int>(jpegBytes[i + 7]);
            if (comps == 1 || comps == 3 || comps == 4) {
                return comps;
            }
        }
        i += segLen;
    }
    return 3;
}

std::string FormatZeroPadded(std::size_t value, std::size_t width) {
    std::string s = std::to_string(value);
    if (s.size() < width) {
        s.insert(0, width - s.size(), '0');
    }
    return s;
}

std::string FormatXrefEntry(std::size_t offset, uint32_t generation, char flag) {
    std::string entry;
    entry.reserve(20);
    entry += FormatZeroPadded(offset, 10u);
    entry.push_back(' ');
    entry += FormatZeroPadded(static_cast<std::size_t>(generation), 5u);
    entry.push_back(' ');
    entry.push_back(flag);
    entry.push_back(' ');
    entry.push_back('\n');
    return entry;
}

} // namespace

void WbPdfWriter::SetMetadata(const WbPdfMetadata& metadata) {
    m_metadata = metadata;
}

void WbPdfWriter::SetTitle(std::string title) {
    m_metadata.title = std::move(title);
}

void WbPdfWriter::SetAuthor(std::string author) {
    m_metadata.author = std::move(author);
}

void WbPdfWriter::SetSubject(std::string subject) {
    m_metadata.subject = std::move(subject);
}

void WbPdfWriter::SetCreator(std::string creator) {
    m_metadata.creator = std::move(creator);
}

void WbPdfWriter::SetProducer(std::string producer) {
    m_metadata.producer = std::move(producer);
}

bool WbPdfWriter::AddRgbPage(int imgW, int imgH, const std::vector<uint8_t>& rgbBytes,
                             double pageWpt, double pageHpt) {
    std::size_t pixelCount = 0;
    if (!ValidateImageDimensions(imgW, imgH, pixelCount)) {
        return false;
    }
    if (!IsValidPositiveFinite(pageWpt) || !IsValidPositiveFinite(pageHpt)) {
        return false;
    }
    const std::size_t expectedBytes = pixelCount * 3u;
    if (rgbBytes.size() < expectedBytes) {
        return false;
    }

    PdfPage page;
    page.imgW = imgW;
    page.imgH = imgH;
    page.pageWpt = pageWpt;
    page.pageHpt = pageHpt;
    page.encoding = ImageEncoding::RawRgb24;
    page.jpegComponents = 3;
    page.streamData.assign(rgbBytes.begin(),
                           rgbBytes.begin() + static_cast<std::ptrdiff_t>(expectedBytes));
    m_pages.push_back(std::move(page));
    return true;
}

bool WbPdfWriter::AddJpegPage(int imgW, int imgH, const std::vector<uint8_t>& jpegBytes,
                              double pageWpt, double pageHpt) {
    std::size_t pixelCount = 0;
    if (!ValidateImageDimensions(imgW, imgH, pixelCount)) {
        return false;
    }
    if (!IsValidPositiveFinite(pageWpt) || !IsValidPositiveFinite(pageHpt)) {
        return false;
    }
    if (jpegBytes.size() < 4 || jpegBytes[0] != 0xFFu || jpegBytes[1] != 0xD8u) {
        return false;
    }

    PdfPage page;
    page.imgW = imgW;
    page.imgH = imgH;
    page.pageWpt = pageWpt;
    page.pageHpt = pageHpt;
    page.encoding = ImageEncoding::JpegDct;
    page.jpegComponents = DetectJpegComponents(jpegBytes);
    page.streamData = jpegBytes;
    m_pages.push_back(std::move(page));
    return true;
}

bool WbPdfWriter::AddRgbaPage(int imgW, int imgH, const std::vector<uint8_t>& rgbaBytes,
                              double pageWpt, double pageHpt,
                              uint8_t bgR, uint8_t bgG, uint8_t bgB) {
    std::size_t pixelCount = 0;
    if (!ValidateImageDimensions(imgW, imgH, pixelCount)) {
        return false;
    }
    if (rgbaBytes.size() < pixelCount * 4u) {
        return false;
    }
    std::vector<uint8_t> rgb(pixelCount * 3u);
    for (std::size_t i = 0; i < pixelCount; ++i) {
        const uint32_t r = rgbaBytes[i * 4u + 0u];
        const uint32_t g = rgbaBytes[i * 4u + 1u];
        const uint32_t b = rgbaBytes[i * 4u + 2u];
        const uint32_t a = rgbaBytes[i * 4u + 3u];
        const uint32_t invA = 255u - a;
        rgb[i * 3u + 0u] = static_cast<uint8_t>((r * a + static_cast<uint32_t>(bgR) * invA + 127u) / 255u);
        rgb[i * 3u + 1u] = static_cast<uint8_t>((g * a + static_cast<uint32_t>(bgG) * invA + 127u) / 255u);
        rgb[i * 3u + 2u] = static_cast<uint8_t>((b * a + static_cast<uint32_t>(bgB) * invA + 127u) / 255u);
    }
    return AddRgbPage(imgW, imgH, rgb, pageWpt, pageHpt);
}

void WbPdfWriter::Clear() {
    m_pages.clear();
}

std::vector<uint8_t> WbPdfWriter::BuildPdfBytes() const {
    std::vector<uint8_t> out;

    // Reserve roughly stream sizes + PDF overhead.
    std::size_t approxBytes = 1024;
    for (const auto& p : m_pages) {
        approxBytes += p.streamData.size() + 512;
    }
    out.reserve(approxBytes);

    // Object numbering:
    //   1 = Catalog
    //   2 = Pages
    //   3 = Info
    //   For page i (0-based):
    //     4 + 3*i     = Image XObject
    //     4 + 3*i + 1 = Content stream
    //     4 + 3*i + 2 = Page dictionary
    const std::size_t totalObjects = 3u + m_pages.size() * 3u;
    std::vector<std::size_t> offsets(totalObjects + 1u, 0u);

    auto beginObj = [&](std::size_t id) {
        offsets[id] = out.size();
        AppendAscii(out, std::to_string(id) + " 0 obj\n");
    };
    auto endObj = [&]() {
        AppendAscii(out, "endobj\n");
    };

    // PDF 1.4 header + 4-byte binary marker comment.
    AppendAscii(out, "%PDF-1.4\n%");
    out.push_back(0xE2u);
    out.push_back(0xE3u);
    out.push_back(0xCFu);
    out.push_back(0xD3u);
    out.push_back('\n');

    // 1: Catalog
    beginObj(1);
    AppendAscii(out, "<< /Type /Catalog /Pages 2 0 R >>\n");
    endObj();

    // 2: Pages
    beginObj(2);
    {
        std::string dict = "<< /Type /Pages /Count " + std::to_string(m_pages.size()) + " /Kids [";
        for (std::size_t i = 0; i < m_pages.size(); ++i) {
            if (i > 0) {
                dict.push_back(' ');
            }
            const std::size_t pageObjId = 4u + i * 3u + 2u;
            dict += std::to_string(pageObjId) + " 0 R";
        }
        dict += "] >>\n";
        AppendAscii(out, dict);
    }
    endObj();

    // 3: Info metadata
    beginObj(3);
    {
        std::string dict = "<<";
        if (!m_metadata.title.empty()) {
            dict += " /Title " + FormatPdfTextString(m_metadata.title);
        }
        if (!m_metadata.author.empty()) {
            dict += " /Author " + FormatPdfTextString(m_metadata.author);
        }
        if (!m_metadata.subject.empty()) {
            dict += " /Subject " + FormatPdfTextString(m_metadata.subject);
        }
        if (!m_metadata.creator.empty()) {
            dict += " /Creator " + FormatPdfTextString(m_metadata.creator);
        }
        if (!m_metadata.producer.empty()) {
            dict += " /Producer " + FormatPdfTextString(m_metadata.producer);
        }
        dict += " >>\n";
        AppendAscii(out, dict);
    }
    endObj();

    // Pages + Image XObjects + Content streams
    for (std::size_t i = 0; i < m_pages.size(); ++i) {
        const PdfPage& page = m_pages[i];
        const std::size_t imgObjId = 4u + i * 3u;
        const std::size_t cntObjId = imgObjId + 1u;
        const std::size_t pageObjId = imgObjId + 2u;

        // Image XObject
        beginObj(imgObjId);
        {
            std::string colorSpace = "/DeviceRGB";
            std::string extra;
            if (page.encoding == ImageEncoding::JpegDct) {
                if (page.jpegComponents == 1) {
                    colorSpace = "/DeviceGray";
                } else if (page.jpegComponents == 4) {
                    colorSpace = "/DeviceCMYK";
                    extra = " /Decode [1 0 1 0 1 0 1 0]";
                }
            }
            std::string dict = "<< /Type /XObject /Subtype /Image";
            dict += " /Width " + std::to_string(page.imgW);
            dict += " /Height " + std::to_string(page.imgH);
            dict += " /ColorSpace " + colorSpace;
            dict += extra;
            dict += " /BitsPerComponent 8";
            if (page.encoding == ImageEncoding::JpegDct) {
                dict += " /Filter /DCTDecode";
            }
            dict += " /Length " + std::to_string(page.streamData.size());
            dict += " >>\nstream\n";
            AppendAscii(out, dict);
            AppendBytes(out, page.streamData);
            AppendAscii(out, "\nendstream\n");
        }
        endObj();

        // Content stream drawing the image filling the page MediaBox.
        beginObj(cntObjId);
        {
            const std::string wStr = FormatPdfNumber(page.pageWpt);
            const std::string hStr = FormatPdfNumber(page.pageHpt);
            const std::string content =
                "q\n" + wStr + " 0 0 " + hStr + " 0 0 cm\n/Im0 Do\nQ\n";
            const std::string dict =
                "<< /Length " + std::to_string(content.size()) + " >>\nstream\n";
            AppendAscii(out, dict);
            AppendAscii(out, content);
            AppendAscii(out, "endstream\n");
        }
        endObj();

        // Page dictionary
        beginObj(pageObjId);
        {
            const std::string wStr = FormatPdfNumber(page.pageWpt);
            const std::string hStr = FormatPdfNumber(page.pageHpt);
            std::string dict = "<< /Type /Page /Parent 2 0 R";
            dict += " /MediaBox [0 0 " + wStr + " " + hStr + "]";
            dict += " /Resources << /XObject << /Im0 " + std::to_string(imgObjId) + " 0 R >> >>";
            dict += " /Contents " + std::to_string(cntObjId) + " 0 R";
            dict += " >>\n";
            AppendAscii(out, dict);
        }
        endObj();
    }

    // Cross-reference table
    const std::size_t xrefOffset = out.size();
    AppendAscii(out, "xref\n0 " + std::to_string(totalObjects + 1u) + "\n");
    AppendAscii(out, FormatXrefEntry(0u, 65535u, 'f'));
    for (std::size_t id = 1; id <= totalObjects; ++id) {
        AppendAscii(out, FormatXrefEntry(offsets[id], 0u, 'n'));
    }

    // Trailer
    std::string trailer = "trailer\n<< /Size " + std::to_string(totalObjects + 1u) +
                          " /Root 1 0 R /Info 3 0 R >>\n" +
                          "startxref\n" + std::to_string(xrefOffset) + "\n%%EOF\n";
    AppendAscii(out, trailer);

    return out;
}

bool WbPdfWriter::SavePdfFile(const std::filesystem::path& path) const {
    if (path.empty()) {
        return false;
    }
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return false;
        }
    }
    const std::vector<uint8_t> bytes = BuildPdfBytes();
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) {
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
    ofs.flush();
    return ofs.good();
}

} // namespace Inkeys::WhiteboardPro

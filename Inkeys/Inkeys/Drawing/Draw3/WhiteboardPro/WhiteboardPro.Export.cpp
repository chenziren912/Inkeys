#include "WhiteboardPro.Export.h"
#include "WhiteboardPro.PdfWriter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <objbase.h>
#include <ole2.h>
#include <shellapi.h>
#include <wincodec.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace Inkeys::WhiteboardPro {
namespace {

constexpr int kMaxExportDim = 16384;
constexpr float kEps = 1e-5f;

// ---------------------------------------------------------------------------
// Color / pixel math helpers
// ---------------------------------------------------------------------------

uint8_t ClampByte(float v) noexcept {
    if (v <= 0.0f) return 0u;
    if (v >= 255.0f) return 255u;
    return static_cast<uint8_t>(v + 0.5f);
}

WbColor ApplyOpacity(WbColor c, float opacity) noexcept {
    return c.WithOpacity(std::clamp(opacity, 0.0f, 1.0f));
}

bool HasFlag(std::uint32_t mask, WbShapeAuxiliaryFlag flag) noexcept {
    return (mask & static_cast<std::uint32_t>(flag)) != 0u;
}

float SmoothStep01(float edge0, float edge1, float x) noexcept {
    if (std::fabs(edge1 - edge0) < 1e-6f) {
        return x < edge0 ? 0.0f : 1.0f;
    }
    const float t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float DistancePointToSegment(WbVec2 p, WbVec2 a, WbVec2 b, float* outT = nullptr) noexcept {
    const WbVec2 ab = b - a;
    const float lenSq = ab.LengthSq();
    float t = 0.0f;
    if (lenSq > 1e-8f) {
        t = std::clamp(WbVec2::Dot(p - a, ab) / lenSq, 0.0f, 1.0f);
    }
    if (outT) {
        *outT = t;
    }
    const WbVec2 proj = a + ab * t;
    return WbVec2::Distance(p, proj);
}

// ---------------------------------------------------------------------------
// Compact 5x7 ASCII bitmap font (0x20..0x7E, 5 column bytes per glyph, bit 0 = top row)
// ---------------------------------------------------------------------------

constexpr std::uint8_t kFont5x7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, // ' '
    {0x00, 0x00, 0x5F, 0x00, 0x00}, // '!'
    {0x00, 0x07, 0x00, 0x07, 0x00}, // '"'
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, // '#'
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, // '$'
    {0x23, 0x13, 0x08, 0x64, 0x62}, // '%'
    {0x36, 0x49, 0x55, 0x22, 0x50}, // '&'
    {0x00, 0x05, 0x03, 0x00, 0x00}, // '\''
    {0x00, 0x1C, 0x22, 0x41, 0x00}, // '('
    {0x00, 0x41, 0x22, 0x1C, 0x00}, // ')'
    {0x14, 0x08, 0x3E, 0x08, 0x14}, // '*'
    {0x08, 0x08, 0x3E, 0x08, 0x08}, // '+'
    {0x00, 0x50, 0x30, 0x00, 0x00}, // ','
    {0x08, 0x08, 0x08, 0x08, 0x08}, // '-'
    {0x00, 0x60, 0x60, 0x00, 0x00}, // '.'
    {0x20, 0x10, 0x08, 0x04, 0x02}, // '/'
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, // '0'
    {0x00, 0x42, 0x7F, 0x40, 0x00}, // '1'
    {0x42, 0x61, 0x51, 0x49, 0x46}, // '2'
    {0x21, 0x41, 0x45, 0x4B, 0x31}, // '3'
    {0x18, 0x14, 0x12, 0x7F, 0x10}, // '4'
    {0x27, 0x45, 0x45, 0x45, 0x39}, // '5'
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, // '6'
    {0x01, 0x71, 0x09, 0x05, 0x03}, // '7'
    {0x36, 0x49, 0x49, 0x49, 0x36}, // '8'
    {0x06, 0x49, 0x49, 0x29, 0x1E}, // '9'
    {0x00, 0x36, 0x36, 0x00, 0x00}, // ':'
    {0x00, 0x56, 0x36, 0x00, 0x00}, // ';'
    {0x08, 0x14, 0x22, 0x41, 0x00}, // '<'
    {0x14, 0x14, 0x14, 0x14, 0x14}, // '='
    {0x00, 0x41, 0x22, 0x14, 0x08}, // '>'
    {0x02, 0x01, 0x51, 0x09, 0x06}, // '?'
    {0x32, 0x49, 0x79, 0x41, 0x3E}, // '@'
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, // 'A'
    {0x7F, 0x49, 0x49, 0x49, 0x36}, // 'B'
    {0x3E, 0x41, 0x41, 0x41, 0x22}, // 'C'
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, // 'D'
    {0x7F, 0x49, 0x49, 0x49, 0x41}, // 'E'
    {0x7F, 0x09, 0x09, 0x09, 0x01}, // 'F'
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, // 'G'
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, // 'H'
    {0x00, 0x41, 0x7F, 0x41, 0x00}, // 'I'
    {0x20, 0x40, 0x41, 0x3F, 0x01}, // 'J'
    {0x7F, 0x08, 0x14, 0x22, 0x41}, // 'K'
    {0x7F, 0x40, 0x40, 0x40, 0x40}, // 'L'
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, // 'M'
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, // 'N'
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, // 'O'
    {0x7F, 0x09, 0x09, 0x09, 0x06}, // 'P'
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, // 'Q'
    {0x7F, 0x09, 0x19, 0x29, 0x46}, // 'R'
    {0x46, 0x49, 0x49, 0x49, 0x31}, // 'S'
    {0x01, 0x01, 0x7F, 0x01, 0x01}, // 'T'
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, // 'U'
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, // 'V'
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, // 'W'
    {0x63, 0x14, 0x08, 0x14, 0x63}, // 'X'
    {0x07, 0x08, 0x70, 0x08, 0x07}, // 'Y'
    {0x61, 0x51, 0x49, 0x45, 0x43}, // 'Z'
    {0x00, 0x7F, 0x41, 0x41, 0x00}, // '['
    {0x02, 0x04, 0x08, 0x10, 0x20}, // '\\'
    {0x00, 0x41, 0x41, 0x7F, 0x00}, // ']'
    {0x04, 0x02, 0x01, 0x02, 0x04}, // '^'
    {0x40, 0x40, 0x40, 0x40, 0x40}, // '_'
    {0x00, 0x01, 0x02, 0x04, 0x00}, // '`'
    {0x20, 0x54, 0x54, 0x54, 0x78}, // 'a'
    {0x7F, 0x48, 0x44, 0x44, 0x38}, // 'b'
    {0x38, 0x44, 0x44, 0x44, 0x20}, // 'c'
    {0x38, 0x44, 0x44, 0x48, 0x7F}, // 'd'
    {0x38, 0x54, 0x54, 0x54, 0x18}, // 'e'
    {0x08, 0x7E, 0x09, 0x01, 0x02}, // 'f'
    {0x0C, 0x52, 0x52, 0x52, 0x3E}, // 'g'
    {0x7F, 0x08, 0x04, 0x04, 0x78}, // 'h'
    {0x00, 0x44, 0x7D, 0x40, 0x00}, // 'i'
    {0x20, 0x40, 0x44, 0x3D, 0x00}, // 'j'
    {0x7F, 0x10, 0x28, 0x44, 0x00}, // 'k'
    {0x00, 0x41, 0x7F, 0x40, 0x00}, // 'l'
    {0x7C, 0x04, 0x18, 0x04, 0x78}, // 'm'
    {0x7C, 0x08, 0x04, 0x04, 0x78}, // 'n'
    {0x38, 0x44, 0x44, 0x44, 0x38}, // 'o'
    {0x7C, 0x14, 0x14, 0x14, 0x08}, // 'p'
    {0x08, 0x14, 0x14, 0x18, 0x7C}, // 'q'
    {0x7C, 0x08, 0x04, 0x04, 0x08}, // 'r'
    {0x48, 0x54, 0x54, 0x54, 0x20}, // 's'
    {0x04, 0x3F, 0x44, 0x40, 0x20}, // 't'
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, // 'u'
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, // 'v'
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, // 'w'
    {0x44, 0x28, 0x10, 0x28, 0x44}, // 'x'
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, // 'y'
    {0x44, 0x64, 0x54, 0x4C, 0x44}, // 'z'
    {0x00, 0x08, 0x36, 0x41, 0x00}, // '{'
    {0x00, 0x00, 0x7F, 0x00, 0x00}, // '|'
    {0x00, 0x41, 0x36, 0x08, 0x00}, // '}'
    {0x10, 0x08, 0x08, 0x10, 0x08}, // '~'
};

std::uint32_t DecodeUtf8Codepoint(std::string_view s, std::size_t& pos) noexcept {
    const auto b0 = static_cast<unsigned char>(s[pos++]);
    if (b0 < 0x80u) return b0;
    if ((b0 & 0xE0u) == 0xC0u && pos < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        if ((b1 & 0xC0u) == 0x80u) {
            ++pos;
            return ((static_cast<std::uint32_t>(b0 & 0x1Fu) << 6) | static_cast<std::uint32_t>(b1 & 0x3Fu));
        }
    } else if ((b0 & 0xF0u) == 0xE0u && pos + 1 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        const auto b2 = static_cast<unsigned char>(s[pos + 1]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            pos += 2;
            return ((static_cast<std::uint32_t>(b0 & 0x0Fu) << 12) |
                    (static_cast<std::uint32_t>(b1 & 0x3Fu) << 6) |
                    static_cast<std::uint32_t>(b2 & 0x3Fu));
        }
    } else if ((b0 & 0xF8u) == 0xF0u && pos + 2 < s.size()) {
        const auto b1 = static_cast<unsigned char>(s[pos]);
        const auto b2 = static_cast<unsigned char>(s[pos + 1]);
        const auto b3 = static_cast<unsigned char>(s[pos + 2]);
        if ((b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u && (b3 & 0xC0u) == 0x80u) {
            pos += 3;
            return ((static_cast<std::uint32_t>(b0 & 0x07u) << 18) |
                    (static_cast<std::uint32_t>(b1 & 0x3Fu) << 12) |
                    (static_cast<std::uint32_t>(b2 & 0x3Fu) << 6) |
                    static_cast<std::uint32_t>(b3 & 0x3Fu));
        }
    }
    return 0xFFFDu;
}

std::vector<std::uint32_t> DecodeUtf8All(std::string_view utf8) {
    std::vector<std::uint32_t> cps;
    cps.reserve(utf8.size());
    std::size_t pos = 0;
    while (pos < utf8.size()) {
        cps.push_back(DecodeUtf8Codepoint(utf8, pos));
    }
    return cps;
}

// ---------------------------------------------------------------------------
// Math & 3D helpers for software shape rendering
// ---------------------------------------------------------------------------

struct Vec3f {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

Vec3f RotateYPR(Vec3f v, float yaw, float pitch, float roll) noexcept {
    // Roll (Z), Pitch (X), Yaw (Y)
    const float cz = std::cos(roll), sz = std::sin(roll);
    Vec3f r1{ v.x * cz - v.y * sz, v.x * sz + v.y * cz, v.z };
    const float cx = std::cos(pitch), sx = std::sin(pitch);
    Vec3f r2{ r1.x, r1.y * cx - r1.z * sx, r1.y * sx + r1.z * cx };
    const float cy = std::cos(yaw), sy = std::sin(yaw);
    return { r2.x * cy + r2.z * sy, r2.y, -r2.x * sy + r2.z * cy };
}

double EvalFunction(WbFunctionKind kind, double x, double a, double b, double c) noexcept {
    switch (kind) {
    case WbFunctionKind::Linear:      return a * x + b;
    case WbFunctionKind::Quadratic:   return a * x * x + b * x + c;
    case WbFunctionKind::Cubic:       return a * x * x * x + b * x * x + c * x;
    case WbFunctionKind::Sine:        return a * std::sin(b * x + c);
    case WbFunctionKind::Cosine:      return a * std::cos(b * x + c);
    case WbFunctionKind::Tangent:     return a * std::tan(b * x + c);
    case WbFunctionKind::Reciprocal:
        if (std::fabs(x) < 1e-6) return std::numeric_limits<double>::quiet_NaN();
        return a / x + b;
    case WbFunctionKind::Exponential: return a * std::exp(std::clamp(b * x + c, -30.0, 30.0));
    case WbFunctionKind::Logarithm: {
        const double arg = b * x + c;
        if (arg <= 1e-6) return std::numeric_limits<double>::quiet_NaN();
        return a * std::log(arg);
    }
    }
    return 0.0;
}

// ---------------------------------------------------------------------------
// Pure-C++ binary readers/writers for BMP
// ---------------------------------------------------------------------------

void WriteLe16(std::vector<std::uint8_t>& out, std::uint16_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
}

void WriteLe32(std::vector<std::uint8_t>& out, std::uint32_t v) {
    out.push_back(static_cast<std::uint8_t>(v & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFu));
    out.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFu));
}

std::uint16_t ReadLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8);
}

std::uint32_t ReadLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

std::int32_t ReadLeI32(const std::uint8_t* p) noexcept {
    return static_cast<std::int32_t>(ReadLe32(p));
}

bool WriteBinaryFile(const std::filesystem::path& path, const std::vector<std::uint8_t>& data) {
    if (path.empty()) return false;
    const std::filesystem::path parent = path.parent_path();
    if (!parent.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(parent, ec);
        if (ec) return false;
    }
    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    if (!data.empty()) {
        ofs.write(reinterpret_cast<const char*>(data.data()),
                  static_cast<std::streamsize>(data.size()));
    }
    ofs.flush();
    return ofs.good();
}

bool ReadBinaryFile(const std::filesystem::path& path, std::vector<std::uint8_t>& out) {
    out.clear();
    if (path.empty()) return false;
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs.is_open()) return false;
    const std::streamoff size = ifs.tellg();
    if (size <= 0) return false;
    ifs.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    ifs.read(reinterpret_cast<char*>(out.data()), size);
    return ifs.good() || static_cast<std::size_t>(ifs.gcount()) == out.size();
}

std::string FormatPageFilename(std::size_t oneBasedIndex, std::string_view ext) {
    std::string num = std::to_string(oneBasedIndex);
    if (num.size() < 2u) {
        num.insert(0, 2u - num.size(), '0');
    }
    return "page_" + num + std::string(ext);
}

std::string LowerExt(const std::filesystem::path& path) {
    std::string ext = path.extension().string();
    for (char& c : ext) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return ext;
}

// ---------------------------------------------------------------------------
// Object rendering helpers (Software Rasterizer)
// ---------------------------------------------------------------------------

struct CanvasMapper {
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    float offsetX = 0.0f;
    float offsetY = 0.0f;

    WbVec2 WorldToPixel(WbVec2 w) const noexcept {
        return { w.x * scaleX + offsetX, w.y * scaleY + offsetY };
    }

    float ScaleLength(float len) const noexcept {
        return len * 0.5f * (std::fabs(scaleX) + std::fabs(scaleY));
    }
};

WbVec2 ObjToPixel(const WbObject& obj, const CanvasMapper& map, WbVec2 local) noexcept {
    return map.WorldToPixel(obj.transform.TransformPoint(local));
}

void DrawObjectStroke(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map) {
    for (const WbStrokeData& st : obj.strokes) {
        if (st.points.empty()) continue;
        float alphaMul = std::clamp(st.opacity * obj.opacity, 0.0f, 1.0f);
        float widthMul = 1.0f;
        if (st.style == WbPenStyle::Highlighter) {
            alphaMul *= 0.42f;
            widthMul = 2.4f;
        }
        const WbColor color = ApplyOpacity(st.color, alphaMul);
        if (color.a == 0) continue;

        const float baseW = (std::max)(0.8f, map.ScaleLength(st.baseWidth * widthMul));
        if (st.points.size() == 1u) {
            const WbVec2 p = ObjToPixel(obj, map, { st.points[0].x, st.points[0].y });
            const float pr = std::clamp(st.points[0].pressure, 0.25f, 2.0f);
            Raster::FillCircle(dst, p.x, p.y, baseW * pr * 0.5f, color);
            continue;
        }

        const bool dashed = (st.style == WbPenStyle::Dashed);
        const std::size_t count = st.points.size();
        for (std::size_t i = 0; i + 1 < count; ++i) {
            const WbStrokePoint& p0 = st.points[i];
            const WbStrokePoint& p1 = st.points[i + 1];
            const WbVec2 a = ObjToPixel(obj, map, { p0.x, p0.y });
            const WbVec2 b = ObjToPixel(obj, map, { p1.x, p1.y });
            float pr = 0.5f * (std::clamp(p0.pressure, 0.2f, 2.0f) + std::clamp(p1.pressure, 0.2f, 2.0f));
            if (st.style == WbPenStyle::Brush && count >= 4u) {
                const float u = static_cast<float>(i) / static_cast<float>(count - 1u);
                const float taper = std::sin(std::clamp(u, 0.0f, 1.0f) * static_cast<float>(kWbPi));
                pr *= 0.35f + 0.85f * std::sqrt((std::max)(0.0f, taper));
            }
            const float w = (std::max)(0.6f, baseW * pr);
            Raster::DrawLine(dst, a, b, w, color, dashed, w * 3.0f, w * 2.0f);
        }
    }
}

void Draw3DSolid(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map,
                 WbColor strokeCol, float strokeW) {
    const WbRect r = obj.localBounds.Normalized();
    const WbShapeData& sh = obj.shape;
    const bool showHidden = HasFlag(sh.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowHiddenEdges);
    const bool perspective = HasFlag(sh.auxiliaryFlags, WbShapeAuxiliaryFlag::Perspective3D);

    std::vector<Vec3f> verts;
    std::vector<std::pair<std::size_t, std::size_t>> edges;

    auto addBox = [&](float hx, float hy, float hz) {
        verts = {
            {-hx,-hy,-hz}, { hx,-hy,-hz}, { hx, hy,-hz}, {-hx, hy,-hz},
            {-hx,-hy, hz}, { hx,-hy, hz}, { hx, hy, hz}, {-hx, hy, hz}
        };
        edges = {
            {0,1},{1,2},{2,3},{3,0},
            {4,5},{5,6},{6,7},{7,4},
            {0,4},{1,5},{2,6},{3,7}
        };
    };

    switch (sh.kind) {
    case WbShapeKind::SolidCube:
        addBox(0.5f, 0.5f, 0.5f);
        break;
    case WbShapeKind::SolidCuboid:
        addBox(0.62f, 0.42f, 0.40f);
        break;
    case WbShapeKind::SolidPyramid: {
        verts = {{-0.55f, 0.45f,-0.55f}, { 0.55f, 0.45f,-0.55f},
                 { 0.55f, 0.45f, 0.55f}, {-0.55f, 0.45f, 0.55f},
                 { 0.0f,-0.55f, 0.0f}};
        edges = {{0,1},{1,2},{2,3},{3,0},{0,4},{1,4},{2,4},{3,4}};
        break;
    }
    case WbShapeKind::SolidPrism: {
        constexpr int kN = 3;
        for (int i = 0; i < kN; ++i) {
            const float ang = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kN) - static_cast<float>(kWbPi) * 0.5f;
            verts.push_back({ 0.52f * std::cos(ang), -0.45f, 0.52f * std::sin(ang) });
        }
        for (int i = 0; i < kN; ++i) {
            const float ang = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kN) - static_cast<float>(kWbPi) * 0.5f;
            verts.push_back({ 0.52f * std::cos(ang),  0.45f, 0.52f * std::sin(ang) });
        }
        edges = {{0,1},{1,2},{2,0},{3,4},{4,5},{5,3},{0,3},{1,4},{2,5}};
        break;
    }
    case WbShapeKind::SolidCylinder: {
        constexpr int kSeg = 24;
        for (int i = 0; i < kSeg; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
            verts.push_back({ 0.5f * std::cos(a), -0.48f, 0.5f * std::sin(a) });
        }
        for (int i = 0; i < kSeg; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
            verts.push_back({ 0.5f * std::cos(a),  0.48f, 0.5f * std::sin(a) });
        }
        for (int i = 0; i < kSeg; ++i) {
            const std::size_t ni = static_cast<std::size_t>((i + 1) % kSeg);
            edges.push_back({ static_cast<std::size_t>(i), ni });
            edges.push_back({ static_cast<std::size_t>(i + kSeg), ni + kSeg });
        }
        edges.push_back({ 0u, static_cast<std::size_t>(kSeg) });
        edges.push_back({ static_cast<std::size_t>(kSeg / 2), static_cast<std::size_t>(kSeg + kSeg / 2) });
        break;
    }
    case WbShapeKind::SolidCone: {
        constexpr int kSeg = 24;
        for (int i = 0; i < kSeg; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
            verts.push_back({ 0.52f * std::cos(a), 0.45f, 0.52f * std::sin(a) });
        }
        const std::size_t apex = verts.size();
        verts.push_back({ 0.0f, -0.52f, 0.0f });
        for (int i = 0; i < kSeg; ++i) {
            edges.push_back({ static_cast<std::size_t>(i), static_cast<std::size_t>((i + 1) % kSeg) });
        }
        edges.push_back({ 0u, apex });
        edges.push_back({ static_cast<std::size_t>(kSeg / 2), apex });
        break;
    }
    case WbShapeKind::SolidSphere: {
        constexpr int kSeg = 24;
        const float rings[] = { -0.55f, 0.0f, 0.55f };
        for (float lat : rings) {
            const std::size_t base = verts.size();
            const float rad = 0.55f * std::cos(lat);
            const float yy = 0.55f * std::sin(lat);
            for (int i = 0; i < kSeg; ++i) {
                const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
                verts.push_back({ rad * std::cos(a), yy, rad * std::sin(a) });
                edges.push_back({ base + static_cast<std::size_t>(i), base + static_cast<std::size_t>((i + 1) % kSeg) });
            }
        }
        for (int m = 0; m < 2; ++m) {
            const float phi = static_cast<float>(m) * static_cast<float>(kWbPi) * 0.5f;
            const std::size_t base = verts.size();
            for (int i = 0; i < kSeg; ++i) {
                const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
                const float cr = 0.55f * std::cos(a);
                verts.push_back({ cr * std::cos(phi), 0.55f * std::sin(a), cr * std::sin(phi) });
                edges.push_back({ base + static_cast<std::size_t>(i), base + static_cast<std::size_t>((i + 1) % kSeg) });
            }
        }
        break;
    }
    default:
        return;
    }

    const float scale = (std::min)(r.width, r.height) * 0.72f;
    const WbVec2 center = r.Center();
    std::vector<Vec3f> rot(verts.size());
    std::vector<WbVec2> proj(verts.size());
    for (std::size_t i = 0; i < verts.size(); ++i) {
        rot[i] = RotateYPR(verts[i], sh.yaw, sh.pitch, sh.roll);
        const float pf = perspective ? (2.6f / (2.6f - rot[i].z)) : 1.0f;
        const WbVec2 local{ center.x + rot[i].x * scale * pf, center.y + rot[i].y * scale * pf };
        proj[i] = ObjToPixel(obj, map, local);
    }

    float zMid = 0.0f;
    for (const auto& v : rot) zMid += v.z;
    if (!rot.empty()) zMid /= static_cast<float>(rot.size());

    for (const auto& e : edges) {
        const bool isBack = (rot[e.first].z + rot[e.second].z) * 0.5f < zMid - 0.05f;
        if (isBack && !showHidden) continue;
        Raster::DrawLine(dst, proj[e.first], proj[e.second],
                         isBack ? (std::max)(0.8f, strokeW * 0.8f) : strokeW,
                         isBack ? strokeCol.WithOpacity(0.55f) : strokeCol,
                         isBack || sh.dashed, 7.0f, 5.0f);
    }
}

void DrawFunctionPlot(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map,
                      WbColor strokeCol, float strokeW) {
    const WbRect r = obj.localBounds.Normalized();
    const WbShapeData& sh = obj.shape;
    const double dMin = static_cast<double>((std::min)(sh.domainMin, sh.domainMax));
    const double dMax = static_cast<double>((std::max)(sh.domainMin, sh.domainMax));
    const double xSpan = (dMax - dMin > 1e-4) ? (dMax - dMin) : 10.0;
    const double yMin = -xSpan * 0.5 * (static_cast<double>(r.height) / (std::max)(1.0, static_cast<double>(r.width)));
    const double yMax = -yMin;

    auto mapMath = [&](double mx, double my) -> WbVec2 {
        const float u = static_cast<float>((mx - dMin) / xSpan);
        const float v = static_cast<float>(1.0 - (my - yMin) / (std::max)(1e-6, yMax - yMin));
        return ObjToPixel(obj, map, { r.x + u * r.width, r.y + v * r.height });
    };

    if (HasFlag(sh.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowGrid)) {
        const WbColor gridCol = strokeCol.WithOpacity(0.18f);
        for (int gx = static_cast<int>(std::ceil(dMin)); gx <= static_cast<int>(std::floor(dMax)); ++gx) {
            Raster::DrawLine(dst, mapMath(gx, yMin), mapMath(gx, yMax), 1.0f, gridCol, false);
        }
        for (int gy = static_cast<int>(std::ceil(yMin)); gy <= static_cast<int>(std::floor(yMax)); ++gy) {
            Raster::DrawLine(dst, mapMath(dMin, gy), mapMath(dMax, gy), 1.0f, gridCol, false);
        }
    }
    if (HasFlag(sh.auxiliaryFlags, WbShapeAuxiliaryFlag::ShowAxes)) {
        const WbColor axisCol = strokeCol.WithOpacity(0.7f);
        if (yMin <= 0.0 && yMax >= 0.0) {
            Raster::DrawArrow(dst, mapMath(dMin, 0.0), mapMath(dMax, 0.0), 1.5f, axisCol, false);
        }
        if (dMin <= 0.0 && dMax >= 0.0) {
            Raster::DrawArrow(dst, mapMath(0.0, yMin), mapMath(0.0, yMax), 1.5f, axisCol, false);
        }
    }

    constexpr int kSamples = 240;
    const double yJumpLimit = (yMax - yMin) * 0.85;
    bool havePrev = false;
    double prevY = 0.0;
    WbVec2 prevPx{};
    for (int i = 0; i <= kSamples; ++i) {
        const double u = static_cast<double>(i) / static_cast<double>(kSamples);
        const double mx = dMin + u * xSpan;
        const double my = EvalFunction(sh.functionKind, mx, sh.fnA, sh.fnB, sh.fnC);
        if (!std::isfinite(my) || std::fabs(my) > (yMax - yMin) * 4.0) {
            havePrev = false;
            continue;
        }
        const WbVec2 px = mapMath(mx, my);
        if (havePrev && std::fabs(my - prevY) <= yJumpLimit) {
            Raster::DrawLine(dst, prevPx, px, strokeW, strokeCol, sh.dashed);
        }
        prevY = my;
        prevPx = px;
        havePrev = true;
    }
}

void DrawObjectShape(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map) {
    const WbRect r = obj.localBounds.Normalized();
    if (r.width <= 0.0f && r.height <= 0.0f) return;

    const WbShapeData& sh = obj.shape;
    const WbColor fillCol = ApplyOpacity(sh.fillColor, obj.opacity);
    const WbColor strokeCol = ApplyOpacity(sh.strokeColor, obj.opacity);
    const float strokeW = (std::max)(1.0f, map.ScaleLength(sh.strokeWidth));

    auto xf = [&](float lx, float ly) -> WbVec2 { return ObjToPixel(obj, map, { lx, ly }); };
    auto drawPoly = [&](const std::vector<WbVec2>& localPts, bool closed = true) {
        std::vector<WbVec2> pts;
        pts.reserve(localPts.size());
        for (const auto& p : localPts) pts.push_back(ObjToPixel(obj, map, p));
        if (closed && fillCol.a > 0) {
            Raster::FillPolygon(dst, pts, fillCol);
        }
        if (strokeCol.a > 0) {
            Raster::StrokePolygon(dst, pts, strokeW, strokeCol, closed, sh.dashed);
        }
    };

    switch (sh.kind) {
    case WbShapeKind::Line:
        Raster::DrawLine(dst, xf(r.Left(), r.Top()), xf(r.Right(), r.Bottom()), strokeW, strokeCol, sh.dashed);
        break;
    case WbShapeKind::DashedLine:
        Raster::DrawLine(dst, xf(r.Left(), r.Top()), xf(r.Right(), r.Bottom()), strokeW, strokeCol, true);
        break;
    case WbShapeKind::Arrow:
        Raster::DrawArrow(dst, xf(r.Left(), r.Top()), xf(r.Right(), r.Bottom()), strokeW, strokeCol, false);
        break;
    case WbShapeKind::DoubleArrow:
        Raster::DrawArrow(dst, xf(r.Left(), r.Top()), xf(r.Right(), r.Bottom()), strokeW, strokeCol, true);
        break;
    case WbShapeKind::Rect:
        drawPoly({ {r.Left(), r.Top()}, {r.Right(), r.Top()}, {r.Right(), r.Bottom()}, {r.Left(), r.Bottom()} });
        break;
    case WbShapeKind::RoundRect: {
        const float rad = std::clamp(sh.cornerRadius, 0.0f, (std::min)(r.width, r.height) * 0.5f);
        if (std::fabs(obj.transform.rotationRad) < 1e-4f) {
            const WbVec2 p0 = xf(r.Left(), r.Top());
            const WbVec2 p1 = xf(r.Right(), r.Bottom());
            const float rx = (std::min)(p0.x, p1.x);
            const float ry = (std::min)(p0.y, p1.y);
            const float rw = std::fabs(p1.x - p0.x);
            const float rh = std::fabs(p1.y - p0.y);
            const float rr = map.ScaleLength(rad * 0.5f * (std::fabs(obj.transform.scaleX) + std::fabs(obj.transform.scaleY)));
            if (fillCol.a > 0) Raster::FillRoundRect(dst, rx, ry, rw, rh, rr, fillCol);
            if (strokeCol.a > 0) Raster::StrokeRoundRect(dst, rx, ry, rw, rh, rr, strokeW, strokeCol, sh.dashed);
        } else {
            // Rotated rounded rectangle approximated with corner arcs.
            std::vector<WbVec2> pts;
            const std::array<WbVec2, 4> centers = {
                WbVec2{r.Right() - rad, r.Top() + rad},
                WbVec2{r.Right() - rad, r.Bottom() - rad},
                WbVec2{r.Left() + rad, r.Bottom() - rad},
                WbVec2{r.Left() + rad, r.Top() + rad}
            };
            const float startAngles[4] = { -static_cast<float>(kWbPi) * 0.5f, 0.0f, static_cast<float>(kWbPi) * 0.5f, static_cast<float>(kWbPi) };
            for (int c = 0; c < 4; ++c) {
                for (int s = 0; s <= 6; ++s) {
                    const float a = startAngles[c] + static_cast<float>(s) * (static_cast<float>(kWbPi) * 0.5f / 6.0f);
                    pts.push_back({ centers[c].x + rad * std::cos(a), centers[c].y + rad * std::sin(a) });
                }
            }
            drawPoly(pts);
        }
        break;
    }
    case WbShapeKind::Circle:
    case WbShapeKind::Ellipse: {
        const float cx = r.CenterX();
        const float cy = r.CenterY();
        const float rx = (sh.kind == WbShapeKind::Circle) ? (std::min)(r.width, r.height) * 0.5f : r.width * 0.5f;
        const float ry = (sh.kind == WbShapeKind::Circle) ? rx : r.height * 0.5f;
        constexpr int kSeg = 48;
        std::vector<WbVec2> pts;
        pts.reserve(kSeg);
        for (int i = 0; i < kSeg; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
            pts.push_back({ cx + rx * std::cos(a), cy + ry * std::sin(a) });
        }
        drawPoly(pts);
        break;
    }
    case WbShapeKind::Triangle:
    case WbShapeKind::IsoscelesTriangle:
        drawPoly({ {r.CenterX(), r.Top()}, {r.Right(), r.Bottom()}, {r.Left(), r.Bottom()} });
        break;
    case WbShapeKind::RightTriangle:
        drawPoly({ {r.Left(), r.Top()}, {r.Right(), r.Bottom()}, {r.Left(), r.Bottom()} });
        break;
    case WbShapeKind::Diamond:
        drawPoly({ {r.CenterX(), r.Top()}, {r.Right(), r.CenterY()}, {r.CenterX(), r.Bottom()}, {r.Left(), r.CenterY()} });
        break;
    case WbShapeKind::Parallelogram: {
        const float sk = r.width * std::clamp(sh.skewRatio, -0.45f, 0.45f);
        drawPoly({ {r.Left() + sk, r.Top()}, {r.Right(), r.Top()}, {r.Right() - sk, r.Bottom()}, {r.Left(), r.Bottom()} });
        break;
    }
    case WbShapeKind::Trapezoid: {
        const float topW = r.width * std::clamp(sh.trapezoidTopRatio, 0.1f, 0.95f);
        const float inset = (r.width - topW) * 0.5f;
        drawPoly({ {r.Left() + inset, r.Top()}, {r.Right() - inset, r.Top()}, {r.Right(), r.Bottom()}, {r.Left(), r.Bottom()} });
        break;
    }
    case WbShapeKind::RegularPolygon: {
        const int n = std::clamp(sh.sides, 3, 24);
        const float cx = r.CenterX();
        const float cy = r.CenterY();
        const float rx = r.width * 0.5f;
        const float ry = r.height * 0.5f;
        std::vector<WbVec2> pts;
        pts.reserve(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(n) - static_cast<float>(kWbPi) * 0.5f;
            pts.push_back({ cx + rx * std::cos(a), cy + ry * std::sin(a) });
        }
        drawPoly(pts);
        break;
    }
    case WbShapeKind::Star5: {
        const float cx = r.CenterX();
        const float cy = r.CenterY();
        const float rx = r.width * 0.5f;
        const float ry = r.height * 0.5f;
        std::vector<WbVec2> pts;
        pts.reserve(10);
        for (int i = 0; i < 10; ++i) {
            const float k = (i % 2 == 0) ? 1.0f : 0.42f;
            const float a = static_cast<float>(i) * static_cast<float>(kWbPi) / 5.0f - static_cast<float>(kWbPi) * 0.5f;
            pts.push_back({ cx + rx * k * std::cos(a), cy + ry * k * std::sin(a) });
        }
        drawPoly(pts);
        break;
    }
    case WbShapeKind::FunctionPlot:
        DrawFunctionPlot(dst, obj, map, strokeCol, strokeW);
        break;
    case WbShapeKind::SolidCube:
    case WbShapeKind::SolidCuboid:
    case WbShapeKind::SolidCylinder:
    case WbShapeKind::SolidCone:
    case WbShapeKind::SolidPyramid:
    case WbShapeKind::SolidPrism:
    case WbShapeKind::SolidSphere:
        Draw3DSolid(dst, obj, map, strokeCol, strokeW);
        break;
    }
}

void DrawObjectTextOrSticky(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map) {
    const WbRect r = obj.localBounds.Normalized();
    if (r.Empty()) return;

    const WbTextStyle& st = obj.text.style;
    WbColor bg = st.bgColor;
    WbColor border = st.borderColor;
    float borderW = st.borderWidth;
    if (obj.kind == WbObjectKind::StickyNote) {
        if (bg.a == 0) bg = WbColor::StickyYellow();
        if (border.a == 0) border = WbColor::FromRgbHex(0xE0C55B);
        if (borderW <= 0.0f) borderW = 1.5f;
    }

    const WbVec2 p0 = ObjToPixel(obj, map, { r.Left(), r.Top() });
    const WbVec2 p1 = ObjToPixel(obj, map, { r.Right(), r.Bottom() });
    const float x = (std::min)(p0.x, p1.x);
    const float y = (std::min)(p0.y, p1.y);
    const float w = std::fabs(p1.x - p0.x);
    const float h = std::fabs(p1.y - p0.y);

    if (bg.a > 0) {
        if (obj.kind == WbObjectKind::StickyNote) {
            Raster::FillRoundRect(dst, x, y, w, h, map.ScaleLength(8.0f), ApplyOpacity(bg, obj.opacity));
        } else {
            Raster::FillRect(dst, x, y, w, h, ApplyOpacity(bg, obj.opacity));
        }
    }
    if (border.a > 0 && borderW > 0.0f) {
        const float bw = map.ScaleLength(borderW);
        if (obj.kind == WbObjectKind::StickyNote) {
            Raster::StrokeRoundRect(dst, x, y, w, h, map.ScaleLength(8.0f), bw, ApplyOpacity(border, obj.opacity), false);
        } else {
            Raster::StrokeRect(dst, x, y, w, h, bw, ApplyOpacity(border, obj.opacity), false);
        }
    }

    const float pad = map.ScaleLength(st.padding);
    const float fontSize = (std::max)(7.0f, map.ScaleLength(st.fontSize));
    Raster::DrawBitmapText(
        dst, obj.text.text, x + pad, y + pad, (std::max)(1.0f, w - pad * 2.0f), fontSize,
        ApplyOpacity(st.textColor, obj.opacity), st.align, st.wordWrap, st.bold, st.underline);
}

void DrawObjectMindMap(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map) {
    const WbMindMapData& mm = obj.mindMap;
    if (mm.nodes.empty()) return;

    std::unordered_map<WbId, const WbMindMapNode*> byId;
    byId.reserve(mm.nodes.size());
    for (const auto& n : mm.nodes) {
        byId[n.id] = &n;
    }

    auto isHiddenByCollapse = [&](const WbMindMapNode* node) -> bool {
        WbId pid = node->parentId;
        int guard = 0;
        while (pid != kWbInvalidId && guard++ < 512) {
            auto it = byId.find(pid);
            if (it == byId.end()) break;
            if (it->second->collapsed) return true;
            pid = it->second->parentId;
        }
        return false;
    };

    // Draw edges first.
    for (const auto& n : mm.nodes) {
        if (n.parentId == kWbInvalidId || isHiddenByCollapse(&n)) continue;
        auto pit = byId.find(n.parentId);
        if (pit == byId.end()) continue;
        const WbRect pr = pit->second->rect.Normalized();
        const WbRect cr = n.rect.Normalized();
        if (pr.Empty() || cr.Empty()) continue;

        WbVec2 a{}, b{}, c1{}, c2{};
        if (mm.layout == WbMindMapLayout::OrgChartDown) {
            a = ObjToPixel(obj, map, { pr.CenterX(), pr.Bottom() });
            b = ObjToPixel(obj, map, { cr.CenterX(), cr.Top() });
            const float midY = (a.y + b.y) * 0.5f;
            c1 = { a.x, midY };
            c2 = { b.x, midY };
        } else {
            const bool childRight = cr.CenterX() >= pr.CenterX();
            a = ObjToPixel(obj, map, { childRight ? pr.Right() : pr.Left(), pr.CenterY() });
            b = ObjToPixel(obj, map, { childRight ? cr.Left() : cr.Right(), cr.CenterY() });
            const float midX = (a.x + b.x) * 0.5f;
            c1 = { midX, a.y };
            c2 = { midX, b.y };
        }
        Raster::DrawCubicBezier(dst, a, c1, c2, b, (std::max)(1.5f, map.ScaleLength(2.2f)),
                                ApplyOpacity(n.color, obj.opacity * 0.9f), 28);
    }

    // Draw nodes on top.
    for (const auto& n : mm.nodes) {
        if (isHiddenByCollapse(&n)) continue;
        const WbRect nr = n.rect.Normalized();
        if (nr.Empty()) continue;
        const WbVec2 p0 = ObjToPixel(obj, map, { nr.Left(), nr.Top() });
        const WbVec2 p1 = ObjToPixel(obj, map, { nr.Right(), nr.Bottom() });
        const float x = (std::min)(p0.x, p1.x);
        const float y = (std::min)(p0.y, p1.y);
        const float w = std::fabs(p1.x - p0.x);
        const float h = std::fabs(p1.y - p0.y);
        const float rad = (std::min)(map.ScaleLength(8.0f), (std::min)(w, h) * 0.35f);
        Raster::FillRoundRect(dst, x, y, w, h, rad, ApplyOpacity(n.color, obj.opacity));
        const float fontSize = (std::max)(8.0f, map.ScaleLength(14.0f));
        Raster::DrawBitmapText(dst, n.text, x + 6.0f, y + (h - fontSize) * 0.5f,
                               (std::max)(4.0f, w - 12.0f), fontSize,
                               ApplyOpacity(n.textColor, obj.opacity), WbTextAlign::Center, false, false, false);
        if (n.collapsed) {
            const float br = (std::max)(5.0f, map.ScaleLength(7.0f));
            Raster::FillCircle(dst, x + w, y + h * 0.5f, br, WbColor::White());
            Raster::StrokeCircle(dst, x + w, y + h * 0.5f, br, 1.5f, n.color);
        }
    }
}

void DrawObjectMask(WbPixelBuffer& dst, const WbObject& obj, const CanvasMapper& map) {
    const WbMaskData& m = obj.mask;
    const WbRect r = m.bounds.Normalized();
    if (r.Empty()) return;

    const WbVec2 p0 = ObjToPixel(obj, map, { r.Left(), r.Top() });
    const WbVec2 pTopR = ObjToPixel(obj, map, { r.Right(), r.Top() });
    const WbVec2 p2 = ObjToPixel(obj, map, { r.Right(), r.Bottom() });
    const WbVec2 p3 = ObjToPixel(obj, map, { r.Left(), r.Bottom() });
    const float minX = (std::min)({ p0.x, pTopR.x, p2.x, p3.x });
    const float maxX = (std::max)({ p0.x, pTopR.x, p2.x, p3.x });
    const float minY = (std::min)({ p0.y, pTopR.y, p2.y, p3.y });
    const float maxY = (std::max)({ p0.y, pTopR.y, p2.y, p3.y });

    const int x0 = (std::max)(0, static_cast<int>(std::floor(minX)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(maxX)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(minY)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(maxY)));

    const bool hasGrid = (m.gridW > 0 && m.gridH > 0 &&
                          m.alpha.size() >= static_cast<std::size_t>(m.gridW) * static_cast<std::size_t>(m.gridH));
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            const float wx = (static_cast<float>(px) + 0.5f - map.offsetX) / map.scaleX;
            const float wy = (static_cast<float>(py) + 0.5f - map.offsetY) / map.scaleY;
            const WbVec2 local = obj.transform.InverseTransformPoint({ wx, wy });
            if (local.x < r.Left() || local.x > r.Right() || local.y < r.Top() || local.y > r.Bottom()) {
                continue;
            }
            float maskCov = 1.0f;
            if (hasGrid) {
                const float u = std::clamp((local.x - r.Left()) / r.width, 0.0f, 0.9999f);
                const float v = std::clamp((local.y - r.Top()) / r.height, 0.0f, 0.9999f);
                const int gx = static_cast<int>(u * static_cast<float>(m.gridW));
                const int gy = static_cast<int>(v * static_cast<float>(m.gridH));
                maskCov = static_cast<float>(m.alpha[static_cast<std::size_t>(gy) * static_cast<std::size_t>(m.gridW) + static_cast<std::size_t>(gx)]) / 255.0f;
            }
            if (maskCov > 0.0f) {
                dst.BlendPixel(px, py, m.color, maskCov * obj.opacity);
            }
        }
    }
}

const WbAsset* FindAsset(const WbDocument& doc, WbId assetId) noexcept {
    if (assetId == kWbInvalidId) return nullptr;
    for (const auto& a : doc.assets) {
        if (a.id == assetId) return &a;
    }
    return nullptr;
}

bool TryDecodeAssetDefault(const WbAsset& asset, const WbImageDecodeCallback& customDecoder,
                           WbPixelBuffer& outBuf) {
    if (customDecoder && customDecoder(asset, outBuf) && outBuf.IsValid()) {
        return true;
    }
    if (DecodeBmpBytes(asset.bytes, outBuf)) {
        return true;
    }
#ifdef _WIN32
    WbDecodedImage decoded;
    if (DecodeImageWic(asset.bytes, decoded) && decoded.buffer.IsValid()) {
        outBuf = std::move(decoded.buffer);
        return true;
    }
#endif
    return false;
}

#ifdef _WIN32
// ---------------------------------------------------------------------------
// Minimal RAII COM helpers (zero ATL/WRL dependency, MSVC & MinGW clean)
// ---------------------------------------------------------------------------

template <typename T>
class ScopedCom {
public:
    ScopedCom() noexcept = default;
    ~ScopedCom() noexcept { Reset(); }
    ScopedCom(const ScopedCom&) = delete;
    ScopedCom& operator=(const ScopedCom&) = delete;

    T* Get() const noexcept { return m_ptr; }
    T** Put() noexcept { Reset(); return &m_ptr; }
    T* operator->() const noexcept { return m_ptr; }
    explicit operator bool() const noexcept { return m_ptr != nullptr; }

    void Reset() noexcept {
        if (m_ptr) {
            m_ptr->Release();
            m_ptr = nullptr;
        }
    }

private:
    T* m_ptr = nullptr;
};

class ComScope {
public:
    ComScope() noexcept {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        if (hr == S_OK || hr == S_FALSE) {
            m_shouldUninit = true;
            m_ok = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            m_shouldUninit = false;
            m_ok = true;
        }
    }
    ~ComScope() noexcept {
        if (m_shouldUninit) {
            CoUninitialize();
        }
    }
    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
    explicit operator bool() const noexcept { return m_ok; }

private:
    bool m_shouldUninit = false;
    bool m_ok = false;
};

bool CreateWicFactory(ScopedCom<IWICImagingFactory>& factory) {
    const HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory, reinterpret_cast<void**>(factory.Put()));
    return SUCCEEDED(hr) && static_cast<bool>(factory);
}

bool ReadHGlobalToVector(HGLOBAL hMem, std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!hMem) return false;
    const SIZE_T sz = GlobalSize(hMem);
    if (sz == 0) return false;
    const void* locked = GlobalLock(hMem);
    if (!locked) return false;
    const auto* ptr = static_cast<const std::uint8_t*>(locked);
    outBytes.assign(ptr, ptr + sz);
    GlobalUnlock(hMem);
    return true;
}

bool EncodeWicCommon(const WbPixelBuffer& srcBuf, const GUID& containerFormat,
                     bool useRgb24, WbColor bgColor, int jpegQuality,
                     std::vector<std::uint8_t>& outBytes) {
    outBytes.clear();
    if (!srcBuf.IsValid()) return false;

    ComScope com;
    if (!com) return false;
    ScopedCom<IWICImagingFactory> factory;
    if (!CreateWicFactory(factory)) return false;

    ScopedCom<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, stream.Put()))) return false;

    ScopedCom<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(containerFormat, nullptr, encoder.Put()))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ScopedCom<IWICBitmapFrameEncode> frame;
    ScopedCom<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(frame.Put(), props.Put()))) return false;

    if (containerFormat == GUID_ContainerFormatJpeg && props) {
        PROPBAG2 option{};
        wchar_t name[] = L"ImageQuality";
        option.pstrName = name;
        VARIANT val;
        VariantInit(&val);
        val.vt = VT_R4;
        val.fltVal = std::clamp(static_cast<float>(jpegQuality), 1.0f, 100.0f) / 100.0f;
        props->Write(1, &option, &val);
    }

    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(static_cast<UINT>(srcBuf.width), static_cast<UINT>(srcBuf.height)))) return false;

    const WbPixelBuffer straight = srcBuf.premultiplied ? srcBuf.ToStraight() : srcBuf;
    if (useRgb24) {
        WICPixelFormatGUID targetFmt = GUID_WICPixelFormat24bppBGR;
        if (FAILED(frame->SetPixelFormat(&targetFmt))) return false;
        const UINT stride = static_cast<UINT>(straight.width * 3);
        std::vector<std::uint8_t> bgr(static_cast<std::size_t>(stride) * static_cast<std::size_t>(straight.height));
        const std::size_t pixelCount = static_cast<std::size_t>(straight.width) * static_cast<std::size_t>(straight.height);
        for (std::size_t i = 0; i < pixelCount; ++i) {
            const std::uint32_t r = straight.pixels[i * 4u + 0u];
            const std::uint32_t g = straight.pixels[i * 4u + 1u];
            const std::uint32_t b = straight.pixels[i * 4u + 2u];
            const std::uint32_t a = straight.pixels[i * 4u + 3u];
            const std::uint32_t inv = 255u - a;
            bgr[i * 3u + 0u] = static_cast<std::uint8_t>((b * a + static_cast<std::uint32_t>(bgColor.b) * inv + 127u) / 255u);
            bgr[i * 3u + 1u] = static_cast<std::uint8_t>((g * a + static_cast<std::uint32_t>(bgColor.g) * inv + 127u) / 255u);
            bgr[i * 3u + 2u] = static_cast<std::uint8_t>((r * a + static_cast<std::uint32_t>(bgColor.r) * inv + 127u) / 255u);
        }
        if (FAILED(frame->WritePixels(static_cast<UINT>(straight.height), stride, static_cast<UINT>(bgr.size()), bgr.data()))) {
            return false;
        }
    } else {
        WICPixelFormatGUID targetFmt = GUID_WICPixelFormat32bppBGRA;
        if (FAILED(frame->SetPixelFormat(&targetFmt))) return false;
        std::vector<std::uint8_t> bgra = straight.ToBgraBytes();
        const UINT stride = static_cast<UINT>(straight.width * 4);
        if (FAILED(frame->WritePixels(static_cast<UINT>(straight.height), stride, static_cast<UINT>(bgra.size()), bgra.data()))) {
            return false;
        }
    }

    if (FAILED(frame->Commit())) return false;
    if (FAILED(encoder->Commit())) return false;

    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    const auto streamSize = static_cast<std::size_t>(stat.cbSize.QuadPart);
    HGLOBAL hMem = nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &hMem)) || !hMem) return false;
    const void* locked = GlobalLock(hMem);
    if (!locked) return false;
    const auto* ptr = static_cast<const std::uint8_t*>(locked);
    outBytes.assign(ptr, ptr + streamSize);
    GlobalUnlock(hMem);
    return !outBytes.empty();
}

std::string DetectMimeFromContainerGuid(const GUID& g) {
    if (g == GUID_ContainerFormatPng)  return "image/png";
    if (g == GUID_ContainerFormatJpeg) return "image/jpeg";
    if (g == GUID_ContainerFormatBmp)  return "image/bmp";
    if (g == GUID_ContainerFormatGif)  return "image/gif";
    if (g == GUID_ContainerFormatTiff) return "image/tiff";
    return "image/unknown";
}

bool DecodeWicDecoderToOutput(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, WbDecodedImage& outImage) {
    outImage = {};
    GUID container{};
    if (SUCCEEDED(decoder->GetContainerFormat(&container))) {
        outImage.mimeType = DetectMimeFromContainerGuid(container);
    } else {
        outImage.mimeType = "image/unknown";
    }

    ScopedCom<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, frame.Put()))) return false;

    UINT w = 0, h = 0;
    if (FAILED(frame->GetSize(&w, &h)) || w == 0 || h == 0 || w > kMaxExportDim || h > kMaxExportDim) {
        return false;
    }

    ScopedCom<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(converter.Put()))) return false;
    if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return false;
    }

    const UINT stride = w * 4u;
    std::vector<std::uint8_t> bgra(static_cast<std::size_t>(stride) * static_cast<std::size_t>(h));
    if (FAILED(converter->CopyPixels(nullptr, stride, static_cast<UINT>(bgra.size()), bgra.data()))) {
        return false;
    }

    outImage.buffer = WbPixelBuffer::FromBgraBytes(static_cast<int>(w), static_cast<int>(h), bgra, false);
    outImage.originalWidth = static_cast<int>(w);
    outImage.originalHeight = static_cast<int>(h);
    EncodePngWic(outImage.buffer, outImage.pngBytes);
    return outImage.buffer.IsValid();
}

bool SetClipboardBytes(UINT format, const void* data, std::size_t size) {
    if (!data || size == 0) return false;
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!hMem) return false;
    void* dst = GlobalLock(hMem);
    if (!dst) {
        GlobalFree(hMem);
        return false;
    }
    std::memcpy(dst, data, size);
    GlobalUnlock(hMem);
    if (!SetClipboardData(format, hMem)) {
        GlobalFree(hMem);
        return false;
    }
    return true;
}

bool DecodeDibMemoryToBuffer(const std::uint8_t* data, std::size_t size, WbPixelBuffer& outBuf) {
    if (!data || size < sizeof(BITMAPINFOHEADER)) return false;
    const auto* bih = reinterpret_cast<const BITMAPINFOHEADER*>(data);
    if (bih->biSize < sizeof(BITMAPINFOHEADER) || bih->biSize > size) return false;

    const int w = static_cast<int>(bih->biWidth);
    const bool topDown = (bih->biHeight < 0);
    const int h = (bih->biHeight < 0) ? -static_cast<int>(bih->biHeight) : static_cast<int>(bih->biHeight);
    if (w <= 0 || h <= 0 || w > kMaxExportDim || h > kMaxExportDim) return false;
    if (bih->biBitCount != 24 && bih->biBitCount != 32) return false;

    std::size_t colorTableBytes = 0;
    std::uint32_t rMask = 0x00FF0000u, gMask = 0x0000FF00u, bMask = 0x000000FFu, aMask = 0xFF000000u;
    if (bih->biCompression == BI_BITFIELDS && bih->biSize == sizeof(BITMAPINFOHEADER)) {
        if (bih->biSize + 12u > size) return false;
        std::memcpy(&rMask, data + bih->biSize, 4);
        std::memcpy(&gMask, data + bih->biSize + 4, 4);
        std::memcpy(&bMask, data + bih->biSize + 8, 4);
        colorTableBytes = 12u;
    } else if (bih->biSize >= sizeof(BITMAPV4HEADER) && bih->biCompression == BI_BITFIELDS) {
        std::memcpy(&rMask, data + 40u, 4);
        std::memcpy(&gMask, data + 44u, 4);
        std::memcpy(&bMask, data + 48u, 4);
        std::memcpy(&aMask, data + 52u, 4);
    } else if (bih->biCompression != BI_RGB && bih->biCompression != BI_BITFIELDS) {
        return false;
    }
    if (bih->biClrUsed > 0) {
        colorTableBytes += static_cast<std::size_t>(bih->biClrUsed) * sizeof(RGBQUAD);
    }

    const std::size_t pixelOffset = static_cast<std::size_t>(bih->biSize) + colorTableBytes;
    const std::size_t bytesPerPx = static_cast<std::size_t>(bih->biBitCount / 8);
    const std::size_t stride = ((static_cast<std::size_t>(w) * bytesPerPx) + 3u) & ~std::size_t(3u);
    if (pixelOffset + stride * static_cast<std::size_t>(h) > size) return false;

    auto extractMasked = [](std::uint32_t px, std::uint32_t mask) -> std::uint8_t {
        if (mask == 0u) return 0u;
        int shift = 0;
        std::uint32_t m = mask;
        while ((m & 1u) == 0u && shift < 32) {
            m >>= 1;
            ++shift;
        }
        const std::uint32_t raw = (px & mask) >> shift;
        return (m == 0u) ? 0u : static_cast<std::uint8_t>((raw * 255u) / m);
    };

    outBuf.Resize(w, h, WbColor::Transparent(), false);
    const bool standard32 = (bih->biBitCount == 32 &&
                             rMask == 0x00FF0000u && gMask == 0x0000FF00u && bMask == 0x000000FFu);
    bool anyNonZeroAlpha = false;
    if (bih->biBitCount == 32 && aMask != 0u) {
        for (int y = 0; y < h && !anyNonZeroAlpha; ++y) {
            const std::uint8_t* row = data + pixelOffset + static_cast<std::size_t>(y) * stride;
            for (int x = 0; x < w; ++x) {
                std::uint32_t px = 0;
                std::memcpy(&px, row + static_cast<std::size_t>(x) * 4u, 4);
                if ((px & aMask) != 0u) {
                    anyNonZeroAlpha = true;
                    break;
                }
            }
        }
    }

    for (int y = 0; y < h; ++y) {
        const int srcY = topDown ? y : (h - 1 - y);
        const std::uint8_t* row = data + pixelOffset + static_cast<std::size_t>(srcY) * stride;
        for (int x = 0; x < w; ++x) {
            WbColor col{};
            if (bih->biBitCount == 24) {
                col.b = row[static_cast<std::size_t>(x) * 3u + 0u];
                col.g = row[static_cast<std::size_t>(x) * 3u + 1u];
                col.r = row[static_cast<std::size_t>(x) * 3u + 2u];
                col.a = 255u;
            } else if (standard32) {
                col.b = row[static_cast<std::size_t>(x) * 4u + 0u];
                col.g = row[static_cast<std::size_t>(x) * 4u + 1u];
                col.r = row[static_cast<std::size_t>(x) * 4u + 2u];
                col.a = anyNonZeroAlpha ? row[static_cast<std::size_t>(x) * 4u + 3u] : 255u;
            } else {
                std::uint32_t px = 0;
                std::memcpy(&px, row + static_cast<std::size_t>(x) * 4u, 4);
                col.r = extractMasked(px, rMask);
                col.g = extractMasked(px, gMask);
                col.b = extractMasked(px, bMask);
                col.a = (anyNonZeroAlpha && aMask != 0u) ? extractMasked(px, aMask) : 255u;
            }
            outBuf.SetPixel(x, y, col);
        }
    }
    return true;
}

#endif // _WIN32

} // namespace

// ---------------------------------------------------------------------------
// WbPixelBuffer
// ---------------------------------------------------------------------------

bool WbPixelBuffer::IsValid() const noexcept {
    if (width <= 0 || height <= 0 || width > kMaxExportDim || height > kMaxExportDim) {
        return false;
    }
    const std::size_t expected = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    return pixels.size() == expected;
}

std::size_t WbPixelBuffer::ByteCount() const noexcept {
    return pixels.size();
}

void WbPixelBuffer::Resize(int w, int h, WbColor fill, bool isPremultiplied) {
    if (w <= 0 || h <= 0 || w > kMaxExportDim || h > kMaxExportDim) {
        width = 0;
        height = 0;
        premultiplied = false;
        pixels.clear();
        return;
    }
    width = w;
    height = h;
    premultiplied = isPremultiplied;
    pixels.resize(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u);
    Clear(fill);
}

void WbPixelBuffer::Clear(WbColor fill) {
    if (!IsValid()) return;
    std::uint8_t r = fill.r, g = fill.g, b = fill.b, a = fill.a;
    if (premultiplied) {
        r = static_cast<std::uint8_t>((static_cast<std::uint32_t>(r) * a + 127u) / 255u);
        g = static_cast<std::uint8_t>((static_cast<std::uint32_t>(g) * a + 127u) / 255u);
        b = static_cast<std::uint8_t>((static_cast<std::uint32_t>(b) * a + 127u) / 255u);
    }
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    for (std::size_t i = 0; i < count; ++i) {
        pixels[i * 4u + 0u] = r;
        pixels[i * 4u + 1u] = g;
        pixels[i * 4u + 2u] = b;
        pixels[i * 4u + 3u] = a;
    }
}

void WbPixelBuffer::SetPixel(int x, int y, WbColor color) {
    if (x < 0 || y < 0 || x >= width || y >= height || !IsValid()) return;
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
    pixels[idx + 0u] = color.r;
    pixels[idx + 1u] = color.g;
    pixels[idx + 2u] = color.b;
    pixels[idx + 3u] = color.a;
}

WbColor WbPixelBuffer::GetPixel(int x, int y) const noexcept {
    if (x < 0 || y < 0 || x >= width || y >= height || !IsValid()) return WbColor::Transparent();
    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
    return { pixels[idx + 0u], pixels[idx + 1u], pixels[idx + 2u], pixels[idx + 3u] };
}

void WbPixelBuffer::BlendPixel(int x, int y, WbColor src, float coverage) {
    if (x < 0 || y < 0 || x >= width || y >= height || coverage <= 0.0f || src.a == 0u || !IsValid()) return;
    const float sa = std::clamp((static_cast<float>(src.a) / 255.0f) * coverage, 0.0f, 1.0f);
    if (sa <= 0.0f) return;

    const std::size_t idx = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
    if (premultiplied) {
        const float invSa = 1.0f - sa;
        pixels[idx + 0u] = ClampByte(static_cast<float>(src.r) * sa + static_cast<float>(pixels[idx + 0u]) * invSa);
        pixels[idx + 1u] = ClampByte(static_cast<float>(src.g) * sa + static_cast<float>(pixels[idx + 1u]) * invSa);
        pixels[idx + 2u] = ClampByte(static_cast<float>(src.b) * sa + static_cast<float>(pixels[idx + 2u]) * invSa);
        pixels[idx + 3u] = ClampByte(255.0f * sa + static_cast<float>(pixels[idx + 3u]) * invSa);
        return;
    }

    const float da = static_cast<float>(pixels[idx + 3u]) / 255.0f;
    const float outA = sa + da * (1.0f - sa);
    if (outA <= 1e-6f) {
        pixels[idx + 0u] = 0;
        pixels[idx + 1u] = 0;
        pixels[idx + 2u] = 0;
        pixels[idx + 3u] = 0;
        return;
    }
    const float invOut = 1.0f / outA;
    pixels[idx + 0u] = ClampByte((static_cast<float>(src.r) * sa + static_cast<float>(pixels[idx + 0u]) * da * (1.0f - sa)) * invOut);
    pixels[idx + 1u] = ClampByte((static_cast<float>(src.g) * sa + static_cast<float>(pixels[idx + 1u]) * da * (1.0f - sa)) * invOut);
    pixels[idx + 2u] = ClampByte((static_cast<float>(src.b) * sa + static_cast<float>(pixels[idx + 2u]) * da * (1.0f - sa)) * invOut);
    pixels[idx + 3u] = ClampByte(outA * 255.0f);
}

WbPixelBuffer WbPixelBuffer::ToStraight() const {
    if (!IsValid() || !premultiplied) return *this;
    WbPixelBuffer out;
    out.width = width;
    out.height = height;
    out.premultiplied = false;
    out.pixels.resize(pixels.size());
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint8_t a = pixels[i * 4u + 3u];
        if (a == 0u) {
            out.pixels[i * 4u + 0u] = 0;
            out.pixels[i * 4u + 1u] = 0;
            out.pixels[i * 4u + 2u] = 0;
            out.pixels[i * 4u + 3u] = 0;
        } else if (a == 255u) {
            out.pixels[i * 4u + 0u] = pixels[i * 4u + 0u];
            out.pixels[i * 4u + 1u] = pixels[i * 4u + 1u];
            out.pixels[i * 4u + 2u] = pixels[i * 4u + 2u];
            out.pixels[i * 4u + 3u] = 255u;
        } else {
            const float inv = 255.0f / static_cast<float>(a);
            out.pixels[i * 4u + 0u] = ClampByte(static_cast<float>(pixels[i * 4u + 0u]) * inv);
            out.pixels[i * 4u + 1u] = ClampByte(static_cast<float>(pixels[i * 4u + 1u]) * inv);
            out.pixels[i * 4u + 2u] = ClampByte(static_cast<float>(pixels[i * 4u + 2u]) * inv);
            out.pixels[i * 4u + 3u] = a;
        }
    }
    return out;
}

WbPixelBuffer WbPixelBuffer::ToPremultiplied() const {
    if (!IsValid() || premultiplied) return *this;
    WbPixelBuffer out;
    out.width = width;
    out.height = height;
    out.premultiplied = true;
    out.pixels.resize(pixels.size());
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t a = pixels[i * 4u + 3u];
        out.pixels[i * 4u + 0u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(pixels[i * 4u + 0u]) * a + 127u) / 255u);
        out.pixels[i * 4u + 1u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(pixels[i * 4u + 1u]) * a + 127u) / 255u);
        out.pixels[i * 4u + 2u] = static_cast<std::uint8_t>((static_cast<std::uint32_t>(pixels[i * 4u + 2u]) * a + 127u) / 255u);
        out.pixels[i * 4u + 3u] = static_cast<std::uint8_t>(a);
    }
    return out;
}

std::vector<std::uint8_t> WbPixelBuffer::ToRgbBytes(WbColor bgColor) const {
    if (!IsValid()) return {};
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<std::uint8_t> rgb(count * 3u);
    for (std::size_t i = 0; i < count; ++i) {
        const std::uint32_t r = pixels[i * 4u + 0u];
        const std::uint32_t g = pixels[i * 4u + 1u];
        const std::uint32_t b = pixels[i * 4u + 2u];
        const std::uint32_t a = pixels[i * 4u + 3u];
        const std::uint32_t inv = 255u - a;
        if (premultiplied) {
            rgb[i * 3u + 0u] = static_cast<std::uint8_t>((std::min)(255u, r + (static_cast<std::uint32_t>(bgColor.r) * inv + 127u) / 255u));
            rgb[i * 3u + 1u] = static_cast<std::uint8_t>((std::min)(255u, g + (static_cast<std::uint32_t>(bgColor.g) * inv + 127u) / 255u));
            rgb[i * 3u + 2u] = static_cast<std::uint8_t>((std::min)(255u, b + (static_cast<std::uint32_t>(bgColor.b) * inv + 127u) / 255u));
        } else {
            rgb[i * 3u + 0u] = static_cast<std::uint8_t>((r * a + static_cast<std::uint32_t>(bgColor.r) * inv + 127u) / 255u);
            rgb[i * 3u + 1u] = static_cast<std::uint8_t>((g * a + static_cast<std::uint32_t>(bgColor.g) * inv + 127u) / 255u);
            rgb[i * 3u + 2u] = static_cast<std::uint8_t>((b * a + static_cast<std::uint32_t>(bgColor.b) * inv + 127u) / 255u);
        }
    }
    return rgb;
}

std::vector<std::uint8_t> WbPixelBuffer::ToBgraBytes() const {
    if (!IsValid()) return {};
    std::vector<std::uint8_t> bgra(pixels.size());
    const std::size_t count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    for (std::size_t i = 0; i < count; ++i) {
        bgra[i * 4u + 0u] = pixels[i * 4u + 2u];
        bgra[i * 4u + 1u] = pixels[i * 4u + 1u];
        bgra[i * 4u + 2u] = pixels[i * 4u + 0u];
        bgra[i * 4u + 3u] = pixels[i * 4u + 3u];
    }
    return bgra;
}

WbPixelBuffer WbPixelBuffer::FromBgraBytes(
    int w, int h, const std::vector<std::uint8_t>& bgra, bool isPremultiplied) {
    WbPixelBuffer out;
    if (w <= 0 || h <= 0 || w > kMaxExportDim || h > kMaxExportDim) return out;
    const std::size_t expected = static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u;
    if (bgra.size() < expected) return out;
    out.width = w;
    out.height = h;
    out.premultiplied = isPremultiplied;
    out.pixels.resize(expected);
    const std::size_t count = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    for (std::size_t i = 0; i < count; ++i) {
        out.pixels[i * 4u + 0u] = bgra[i * 4u + 2u];
        out.pixels[i * 4u + 1u] = bgra[i * 4u + 1u];
        out.pixels[i * 4u + 2u] = bgra[i * 4u + 0u];
        out.pixels[i * 4u + 3u] = bgra[i * 4u + 3u];
    }
    return out;
}

// ---------------------------------------------------------------------------
// Software rasterizer primitives
// ---------------------------------------------------------------------------

namespace Raster {

void FillRect(WbPixelBuffer& dst, float x, float y, float w, float h, WbColor color) {
    if (!dst.IsValid() || color.a == 0u || w <= 0.0f || h <= 0.0f) return;
    const int x0 = (std::max)(0, static_cast<int>(std::floor(x)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(y)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(x + w)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(y + h)));
    for (int py = y0; py <= y1; ++py) {
        const float cy = (std::min)(static_cast<float>(py + 1), y + h) - (std::max)(static_cast<float>(py), y);
        if (cy <= 0.0f) continue;
        for (int px = x0; px <= x1; ++px) {
            const float cx = (std::min)(static_cast<float>(px + 1), x + w) - (std::max)(static_cast<float>(px), x);
            if (cx <= 0.0f) continue;
            dst.BlendPixel(px, py, color, std::clamp(cx * cy, 0.0f, 1.0f));
        }
    }
}

void StrokeRect(WbPixelBuffer& dst, float x, float y, float w, float h,
                float strokeWidth, WbColor color, bool dashed) {
    if (!dst.IsValid() || color.a == 0u) return;
    const WbVec2 p0{ x, y }, p1{ x + w, y }, p2{ x + w, y + h }, p3{ x, y + h };
    DrawLine(dst, p0, p1, strokeWidth, color, dashed);
    DrawLine(dst, p1, p2, strokeWidth, color, dashed);
    DrawLine(dst, p2, p3, strokeWidth, color, dashed);
    DrawLine(dst, p3, p0, strokeWidth, color, dashed);
}

void FillRoundRect(WbPixelBuffer& dst, float x, float y, float w, float h, float radius, WbColor color) {
    if (!dst.IsValid() || color.a == 0u || w <= 0.0f || h <= 0.0f) return;
    const float rad = std::clamp(radius, 0.0f, (std::min)(w, h) * 0.5f);
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hx = w * 0.5f - rad;
    const float hy = h * 0.5f - rad;
    const int x0 = (std::max)(0, static_cast<int>(std::floor(x - 1.0f)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(y - 1.0f)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(x + w + 1.0f)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(y + h + 1.0f)));
    for (int py = y0; py <= y1; ++py) {
        const float dy = std::fabs(static_cast<float>(py) + 0.5f - cy) - hy;
        for (int px = x0; px <= x1; ++px) {
            const float dx = std::fabs(static_cast<float>(px) + 0.5f - cx) - hx;
            const float ox = (std::max)(dx, 0.0f);
            const float oy = (std::max)(dy, 0.0f);
            const float sd = std::sqrt(ox * ox + oy * oy) + (std::min)((std::max)(dx, dy), 0.0f) - rad;
            const float cov = 1.0f - SmoothStep01(-0.5f, 0.5f, sd);
            if (cov > 0.0f) dst.BlendPixel(px, py, color, cov);
        }
    }
}

void StrokeRoundRect(WbPixelBuffer& dst, float x, float y, float w, float h,
                     float radius, float strokeWidth, WbColor color, bool dashed) {
    if (!dst.IsValid() || color.a == 0u || w <= 0.0f || h <= 0.0f) return;
    if (dashed) {
        const float rad = std::clamp(radius, 0.0f, (std::min)(w, h) * 0.5f);
        std::vector<WbVec2> pts;
        const std::array<WbVec2, 4> c = {
            WbVec2{x + w - rad, y + rad}, WbVec2{x + w - rad, y + h - rad},
            WbVec2{x + rad, y + h - rad}, WbVec2{x + rad, y + rad}
        };
        const float sa[4] = { -static_cast<float>(kWbPi) * 0.5f, 0.0f, static_cast<float>(kWbPi) * 0.5f, static_cast<float>(kWbPi) };
        for (int k = 0; k < 4; ++k) {
            for (int s = 0; s <= 6; ++s) {
                const float a = sa[k] + static_cast<float>(s) * (static_cast<float>(kWbPi) * 0.5f / 6.0f);
                pts.push_back({ c[k].x + rad * std::cos(a), c[k].y + rad * std::sin(a) });
            }
        }
        StrokePolygon(dst, pts, strokeWidth, color, true, true);
        return;
    }
    const float rad = std::clamp(radius, 0.0f, (std::min)(w, h) * 0.5f);
    const float halfW = (std::max)(0.5f, strokeWidth * 0.5f);
    const float cx = x + w * 0.5f;
    const float cy = y + h * 0.5f;
    const float hx = w * 0.5f - rad;
    const float hy = h * 0.5f - rad;
    const int x0 = (std::max)(0, static_cast<int>(std::floor(x - halfW - 1.0f)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(y - halfW - 1.0f)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(x + w + halfW + 1.0f)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(y + h + halfW + 1.0f)));
    for (int py = y0; py <= y1; ++py) {
        const float dy = std::fabs(static_cast<float>(py) + 0.5f - cy) - hy;
        for (int px = x0; px <= x1; ++px) {
            const float dx = std::fabs(static_cast<float>(px) + 0.5f - cx) - hx;
            const float ox = (std::max)(dx, 0.0f);
            const float oy = (std::max)(dy, 0.0f);
            const float sd = std::fabs(std::sqrt(ox * ox + oy * oy) + (std::min)((std::max)(dx, dy), 0.0f) - rad) - halfW;
            const float cov = 1.0f - SmoothStep01(-0.5f, 0.5f, sd);
            if (cov > 0.0f) dst.BlendPixel(px, py, color, cov);
        }
    }
}

void FillCircle(WbPixelBuffer& dst, float cx, float cy, float radius, WbColor color) {
    if (!dst.IsValid() || color.a == 0u || radius <= 0.0f) return;
    const int x0 = (std::max)(0, static_cast<int>(std::floor(cx - radius - 1.0f)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(cy - radius - 1.0f)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(cx + radius + 1.0f)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(cy + radius + 1.0f)));
    for (int py = y0; py <= y1; ++py) {
        const float dy = static_cast<float>(py) + 0.5f - cy;
        for (int px = x0; px <= x1; ++px) {
            const float dx = static_cast<float>(px) + 0.5f - cx;
            const float sd = std::sqrt(dx * dx + dy * dy) - radius;
            const float cov = 1.0f - SmoothStep01(-0.5f, 0.5f, sd);
            if (cov > 0.0f) dst.BlendPixel(px, py, color, cov);
        }
    }
}

void StrokeCircle(WbPixelBuffer& dst, float cx, float cy, float radius,
                  float strokeWidth, WbColor color, bool dashed) {
    if (!dst.IsValid() || color.a == 0u || radius <= 0.0f) return;
    if (dashed) {
        constexpr int kSeg = 48;
        std::vector<WbVec2> pts;
        pts.reserve(kSeg);
        for (int i = 0; i < kSeg; ++i) {
            const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
            pts.push_back({ cx + radius * std::cos(a), cy + radius * std::sin(a) });
        }
        StrokePolygon(dst, pts, strokeWidth, color, true, true);
        return;
    }
    const float halfW = (std::max)(0.5f, strokeWidth * 0.5f);
    const int x0 = (std::max)(0, static_cast<int>(std::floor(cx - radius - halfW - 1.0f)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(cy - radius - halfW - 1.0f)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(cx + radius + halfW + 1.0f)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(cy + radius + halfW + 1.0f)));
    for (int py = y0; py <= y1; ++py) {
        const float dy = static_cast<float>(py) + 0.5f - cy;
        for (int px = x0; px <= x1; ++px) {
            const float dx = static_cast<float>(px) + 0.5f - cx;
            const float sd = std::fabs(std::sqrt(dx * dx + dy * dy) - radius) - halfW;
            const float cov = 1.0f - SmoothStep01(-0.5f, 0.5f, sd);
            if (cov > 0.0f) dst.BlendPixel(px, py, color, cov);
        }
    }
}

void FillEllipse(WbPixelBuffer& dst, float cx, float cy, float rx, float ry, WbColor color) {
    if (!dst.IsValid() || color.a == 0u || rx <= 0.0f || ry <= 0.0f) return;
    constexpr int kSeg = 56;
    std::vector<WbVec2> pts;
    pts.reserve(kSeg);
    for (int i = 0; i < kSeg; ++i) {
        const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
        pts.push_back({ cx + rx * std::cos(a), cy + ry * std::sin(a) });
    }
    FillPolygon(dst, pts, color);
}

void StrokeEllipse(WbPixelBuffer& dst, float cx, float cy, float rx, float ry,
                   float strokeWidth, WbColor color, bool dashed) {
    if (!dst.IsValid() || color.a == 0u || rx <= 0.0f || ry <= 0.0f) return;
    constexpr int kSeg = 56;
    std::vector<WbVec2> pts;
    pts.reserve(kSeg);
    for (int i = 0; i < kSeg; ++i) {
        const float a = static_cast<float>(i) * 2.0f * static_cast<float>(kWbPi) / static_cast<float>(kSeg);
        pts.push_back({ cx + rx * std::cos(a), cy + ry * std::sin(a) });
    }
    StrokePolygon(dst, pts, strokeWidth, color, true, dashed);
}

void DrawLine(WbPixelBuffer& dst, WbVec2 a, WbVec2 b, float width, WbColor color,
              bool dashed, float dashLen, float gapLen) {
    if (!dst.IsValid() || color.a == 0u || width <= 0.0f) return;
    const float len = WbVec2::Distance(a, b);
    if (len < 1e-4f) {
        FillCircle(dst, a.x, a.y, (std::max)(0.5f, width * 0.5f), color);
        return;
    }

    if (dashed && dashLen > 0.5f && gapLen > 0.5f) {
        const WbVec2 dir = (b - a) / len;
        float pos = 0.0f;
        while (pos < len) {
            const float endPos = (std::min)(len, pos + dashLen);
            DrawLine(dst, a + dir * pos, a + dir * endPos, width, color, false);
            pos += dashLen + gapLen;
        }
        return;
    }

    const float halfW = (std::max)(0.5f, width * 0.5f);
    const int x0 = (std::max)(0, static_cast<int>(std::floor((std::min)(a.x, b.x) - halfW - 1.0f)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor((std::min)(a.y, b.y) - halfW - 1.0f)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil((std::max)(a.x, b.x) + halfW + 1.0f)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil((std::max)(a.y, b.y) + halfW + 1.0f)));
    for (int py = y0; py <= y1; ++py) {
        const float fy = static_cast<float>(py) + 0.5f;
        for (int px = x0; px <= x1; ++px) {
            const float d = DistancePointToSegment({ static_cast<float>(px) + 0.5f, fy }, a, b);
            const float cov = 1.0f - SmoothStep01(halfW - 0.5f, halfW + 0.5f, d);
            if (cov > 0.0f) {
                dst.BlendPixel(px, py, color, cov);
            }
        }
    }
}

void DrawArrow(WbPixelBuffer& dst, WbVec2 a, WbVec2 b, float width, WbColor color, bool doubleEnded) {
    if (!dst.IsValid() || color.a == 0u) return;
    DrawLine(dst, a, b, width, color, false);
    const WbVec2 dir = (b - a).Normalized();
    if (dir.LengthSq() < 1e-6f) return;
    const WbVec2 perp{ -dir.y, dir.x };
    const float headLen = (std::max)(10.0f, width * 4.5f);
    const float headHalfW = headLen * 0.45f;

    FillPolygon(dst, { b, b - dir * headLen + perp * headHalfW, b - dir * headLen - perp * headHalfW }, color);
    if (doubleEnded) {
        FillPolygon(dst, { a, a + dir * headLen + perp * headHalfW, a + dir * headLen - perp * headHalfW }, color);
    }
}

void FillPolygon(WbPixelBuffer& dst, const std::vector<WbVec2>& pts, WbColor color) {
    if (!dst.IsValid() || color.a == 0u || pts.size() < 3u) return;
    float minX = pts[0].x, maxX = pts[0].x, minY = pts[0].y, maxY = pts[0].y;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        minX = (std::min)(minX, pts[i].x);
        maxX = (std::max)(maxX, pts[i].x);
        minY = (std::min)(minY, pts[i].y);
        maxY = (std::max)(maxY, pts[i].y);
    }
    const int y0 = (std::max)(0, static_cast<int>(std::floor(minY)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(maxY)));
    const int x0 = (std::max)(0, static_cast<int>(std::floor(minX)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(maxX)));
    if (x0 > x1 || y0 > y1) return;

    // 4x vertical supersampled even-odd scanline fill for crisp diagonal anti-aliasing.
    std::vector<float> nodes;
    nodes.reserve(pts.size());
    std::vector<float> rowCov(static_cast<std::size_t>(x1 - x0 + 1), 0.0f);
    constexpr float kSubOffsets[4] = { 0.125f, 0.375f, 0.625f, 0.875f };

    for (int py = y0; py <= y1; ++py) {
        std::fill(rowCov.begin(), rowCov.end(), 0.0f);
        for (float sy : kSubOffsets) {
            const float fy = static_cast<float>(py) + sy;
            nodes.clear();
            for (std::size_t i = 0, j = pts.size() - 1u; i < pts.size(); j = i++) {
                const WbVec2& p1 = pts[i];
                const WbVec2& p2 = pts[j];
                if ((p1.y < fy && p2.y >= fy) || (p2.y < fy && p1.y >= fy)) {
                    const float t = (fy - p1.y) / (p2.y - p1.y);
                    nodes.push_back(p1.x + t * (p2.x - p1.x));
                }
            }
            std::sort(nodes.begin(), nodes.end());
            for (std::size_t k = 0; k + 1 < nodes.size(); k += 2) {
                const float lx = (std::max)(static_cast<float>(x0), nodes[k]);
                const float rx = (std::min)(static_cast<float>(x1 + 1), nodes[k + 1]);
                if (rx <= lx) continue;
                const int ix0 = static_cast<int>(std::floor(lx));
                const int ix1 = (std::min)(x1, static_cast<int>(std::floor(rx)));
                for (int px = ix0; px <= ix1; ++px) {
                    const float cov = (std::min)(static_cast<float>(px + 1), rx) - (std::max)(static_cast<float>(px), lx);
                    if (cov > 0.0f) {
                        rowCov[static_cast<std::size_t>(px - x0)] += cov * 0.25f;
                    }
                }
            }
        }
        for (int px = x0; px <= x1; ++px) {
            const float cov = rowCov[static_cast<std::size_t>(px - x0)];
            if (cov > 0.0f) {
                dst.BlendPixel(px, py, color, std::clamp(cov, 0.0f, 1.0f));
            }
        }
    }
}

void StrokePolygon(WbPixelBuffer& dst, const std::vector<WbVec2>& pts, float width,
                   WbColor color, bool closed, bool dashed) {
    if (!dst.IsValid() || color.a == 0u || pts.size() < 2u) return;
    const std::size_t segCount = closed ? pts.size() : (pts.size() - 1u);
    if (!dashed) {
        for (std::size_t i = 0; i < segCount; ++i) {
            DrawLine(dst, pts[i], pts[(i + 1u) % pts.size()], width, color, false);
        }
        return;
    }

    const float dashLen = (std::max)(6.0f, width * 3.5f);
    const float gapLen = (std::max)(4.0f, width * 2.2f);
    const float cycle = dashLen + gapLen;
    float accum = 0.0f;
    for (std::size_t i = 0; i < segCount; ++i) {
        const WbVec2 a = pts[i];
        const WbVec2 b = pts[(i + 1u) % pts.size()];
        const float len = WbVec2::Distance(a, b);
        if (len < 1e-4f) continue;
        const WbVec2 dir = (b - a) / len;
        float pos = 0.0f;
        while (pos < len) {
            const float mod = std::fmod(accum + pos, cycle);
            if (mod < dashLen) {
                const float step = (std::min)(len - pos, dashLen - mod);
                DrawLine(dst, a + dir * pos, a + dir * (pos + step), width, color, false);
                pos += step;
            } else {
                pos += (std::min)(len - pos, cycle - mod);
            }
        }
        accum += len;
    }
}

void DrawQuadraticBezier(WbPixelBuffer& dst, WbVec2 p0, WbVec2 p1, WbVec2 p2,
                         float width, WbColor color, int segments) {
    const int n = (std::max)(4, segments);
    WbVec2 prev = p0;
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float u = 1.0f - t;
        const WbVec2 pt = p0 * (u * u) + p1 * (2.0f * u * t) + p2 * (t * t);
        DrawLine(dst, prev, pt, width, color, false);
        prev = pt;
    }
}

void DrawCubicBezier(WbPixelBuffer& dst, WbVec2 p0, WbVec2 p1, WbVec2 p2, WbVec2 p3,
                     float width, WbColor color, int segments) {
    const int n = (std::max)(6, segments);
    WbVec2 prev = p0;
    for (int i = 1; i <= n; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(n);
        const float u = 1.0f - t;
        const WbVec2 pt = p0 * (u * u * u) + p1 * (3.0f * u * u * t) +
                          p2 * (3.0f * u * t * t) + p3 * (t * t * t);
        DrawLine(dst, prev, pt, width, color, false);
        prev = pt;
    }
}

void DrawBitmapText(WbPixelBuffer& dst, const std::string& utf8, float x, float y,
                    float maxWidth, float fontSize, WbColor color,
                    WbTextAlign align, bool wordWrap, bool bold, bool underline) {
    if (!dst.IsValid() || color.a == 0u || utf8.empty()) return;
    const float pxPerDot = (std::max)(1.0f, fontSize / 7.0f);
    const float asciiAdv = pxPerDot * 6.0f;
    const float wideAdv = pxPerDot * 7.5f;
    const float lineH = pxPerDot * 9.5f;

    auto glyphWidth = [&](std::uint32_t cp) -> float {
        return cp < 0x80u ? asciiAdv : wideAdv;
    };

    const std::vector<std::uint32_t> cps = DecodeUtf8All(utf8);
    struct TextLine {
        std::vector<std::uint32_t> glyphs;
        float width = 0.0f;
    };
    std::vector<TextLine> lines;
    TextLine cur;
    for (std::uint32_t cp : cps) {
        if (cp == '\r') continue;
        if (cp == '\n') {
            lines.push_back(std::move(cur));
            cur = {};
            continue;
        }
        const float gw = glyphWidth(cp);
        if (wordWrap && maxWidth > wideAdv && !cur.glyphs.empty() && cur.width + gw > maxWidth) {
            lines.push_back(std::move(cur));
            cur = {};
        }
        cur.glyphs.push_back(cp);
        cur.width += gw;
    }
    lines.push_back(std::move(cur));

    for (std::size_t li = 0; li < lines.size(); ++li) {
        const TextLine& line = lines[li];
        float cursorX = x;
        if (align == WbTextAlign::Center) {
            cursorX = x + (maxWidth - line.width) * 0.5f;
        } else if (align == WbTextAlign::Right) {
            cursorX = x + (maxWidth - line.width);
        }
        const float lineY = y + static_cast<float>(li) * lineH;

        for (std::uint32_t cp : line.glyphs) {
            if (cp >= 0x20u && cp <= 0x7Eu) {
                const auto& cols = kFont5x7[cp - 0x20u];
                for (int col = 0; col < 5; ++col) {
                    const std::uint8_t bits = cols[col];
                    for (int row = 0; row < 7; ++row) {
                        if ((bits & (1u << row)) != 0u) {
                            const float gx = cursorX + static_cast<float>(col) * pxPerDot;
                            const float gy = lineY + static_cast<float>(row) * pxPerDot;
                            FillRect(dst, gx, gy, pxPerDot + (bold ? 0.6f : 0.0f), pxPerDot, color);
                        }
                    }
                }
                cursorX += asciiAdv;
            } else {
                // Non-ASCII / CJK fallback glyph marker so headless exports remain visibly laid out.
                const float gw = wideAdv - pxPerDot;
                const float gh = pxPerDot * 6.5f;
                StrokeRect(dst, cursorX + 0.5f, lineY + 0.5f, gw - 1.0f, gh - 1.0f, (std::max)(1.0f, pxPerDot * 0.65f), color);
                DrawLine(dst, { cursorX + 1.5f, lineY + gh * 0.5f }, { cursorX + gw - 1.5f, lineY + gh * 0.5f },
                         (std::max)(0.8f, pxPerDot * 0.45f), color.WithOpacity(0.7f));
                cursorX += wideAdv;
            }
        }
        if (underline && line.width > 0.0f) {
            float startX = x;
            if (align == WbTextAlign::Center) startX = x + (maxWidth - line.width) * 0.5f;
            else if (align == WbTextAlign::Right) startX = x + (maxWidth - line.width);
            DrawLine(dst, { startX, lineY + pxPerDot * 7.8f }, { startX + line.width, lineY + pxPerDot * 7.8f },
                     (std::max)(1.0f, pxPerDot * 0.7f), color);
        }
    }
}

void DrawPattern(WbPixelBuffer& dst, WbExtendedPattern pattern, WbColor bgColor,
                 WbColor patternColor, float panX, float panY, float zoom) {
    if (!dst.IsValid() || pattern == WbExtendedPattern::Blank) return;
    const float z = std::clamp(zoom, 0.1f, 8.0f);
    WbColor lineCol = patternColor;
    if (lineCol.a == 0u) {
        lineCol = bgColor.IsLight() ? WbColor::FromRgba(24, 34, 48, 52) : WbColor::FromRgba(235, 242, 250, 56);
    }
    const WbColor minorCol = lineCol.WithOpacity(0.55f);
    const WbColor strongCol = lineCol.WithOpacity(1.0f);

    auto startOffset = [&](float step) -> float {
        float off = std::fmod(panX, step);
        if (off > 0.0f) off -= step;
        return off;
    };
    auto startOffsetY = [&](float step) -> float {
        float off = std::fmod(panY, step);
        if (off > 0.0f) off -= step;
        return off;
    };

    const float W = static_cast<float>(dst.width);
    const float H = static_cast<float>(dst.height);

    switch (pattern) {
    case WbExtendedPattern::Blank:
        break;
    case WbExtendedPattern::Dots: {
        const float step = (std::max)(8.0f, 32.0f * z);
        const float r = (std::max)(1.0f, 1.5f * z);
        for (float y = startOffsetY(step); y <= H + step; y += step) {
            for (float x = startOffset(step); x <= W + step; x += step) {
                FillCircle(dst, x, y, r, lineCol);
            }
        }
        break;
    }
    case WbExtendedPattern::Grid: {
        const float step = (std::max)(10.0f, 32.0f * z);
        for (float x = startOffset(step); x <= W + step; x += step) {
            DrawLine(dst, { x, 0.0f }, { x, H }, 1.0f, lineCol);
        }
        for (float y = startOffsetY(step); y <= H + step; y += step) {
            DrawLine(dst, { 0.0f, y }, { W, y }, 1.0f, lineCol);
        }
        break;
    }
    case WbExtendedPattern::RuledLines: {
        const float step = (std::max)(14.0f, 40.0f * z);
        for (float y = startOffsetY(step); y <= H + step; y += step) {
            DrawLine(dst, { 0.0f, y }, { W, y }, 1.2f, lineCol);
        }
        break;
    }
    case WbExtendedPattern::TianZiGe:
    case WbExtendedPattern::MiZiGe: {
        const float cell = (std::max)(36.0f, 96.0f * z);
        const float gap = cell * 0.14f;
        const float stride = cell + gap;
        const WbColor boxCol = bgColor.IsLight() ? WbColor::FromRgba(214, 72, 72, 120) : WbColor::FromRgba(248, 130, 130, 115);
        const WbColor dashCol = boxCol.WithOpacity(0.65f);
        for (float y = startOffsetY(stride); y <= H + stride; y += stride) {
            for (float x = startOffset(stride); x <= W + stride; x += stride) {
                StrokeRect(dst, x, y, cell, cell, 1.3f, boxCol, false);
                DrawLine(dst, { x + cell * 0.5f, y }, { x + cell * 0.5f, y + cell }, 1.0f, dashCol, true, 5.0f, 4.0f);
                DrawLine(dst, { x, y + cell * 0.5f }, { x + cell, y + cell * 0.5f }, 1.0f, dashCol, true, 5.0f, 4.0f);
                if (pattern == WbExtendedPattern::MiZiGe) {
                    DrawLine(dst, { x, y }, { x + cell, y + cell }, 1.0f, dashCol, true, 5.0f, 4.0f);
                    DrawLine(dst, { x + cell, y }, { x, y + cell }, 1.0f, dashCol, true, 5.0f, 4.0f);
                }
            }
        }
        break;
    }
    case WbExtendedPattern::PinyinGrid: {
        const float rowH = (std::max)(10.0f, 18.0f * z);
        const float groupStride = rowH * 4.5f;
        const WbColor midCol = bgColor.IsLight() ? WbColor::FromRgba(220, 72, 72, 100) : WbColor::FromRgba(245, 130, 130, 95);
        for (float y = startOffsetY(groupStride); y <= H + groupStride; y += groupStride) {
            DrawLine(dst, { 0.0f, y }, { W, y }, 1.1f, strongCol);
            DrawLine(dst, { 0.0f, y + rowH }, { W, y + rowH }, 1.0f, midCol, true, 6.0f, 4.0f);
            DrawLine(dst, { 0.0f, y + rowH * 2.0f }, { W, y + rowH * 2.0f }, 1.2f, midCol);
            DrawLine(dst, { 0.0f, y + rowH * 3.0f }, { W, y + rowH * 3.0f }, 1.1f, strongCol);
        }
        break;
    }
    case WbExtendedPattern::EnglishFourLine: {
        const float rowH = (std::max)(10.0f, 20.0f * z);
        const float groupStride = rowH * 4.4f;
        const WbColor baseCol = bgColor.IsLight() ? WbColor::FromRgba(220, 68, 68, 110) : WbColor::FromRgba(248, 132, 132, 110);
        for (float y = startOffsetY(groupStride); y <= H + groupStride; y += groupStride) {
            DrawLine(dst, { 0.0f, y }, { W, y }, 1.0f, minorCol);
            DrawLine(dst, { 0.0f, y + rowH }, { W, y + rowH }, 1.0f, minorCol, true, 5.0f, 4.0f);
            DrawLine(dst, { 0.0f, y + rowH * 2.0f }, { W, y + rowH * 2.0f }, 1.3f, baseCol);
            DrawLine(dst, { 0.0f, y + rowH * 3.0f }, { W, y + rowH * 3.0f }, 1.0f, minorCol);
        }
        break;
    }
    case WbExtendedPattern::MusicStaff: {
        const float lineGap = (std::max)(6.0f, 12.0f * z);
        const float staffStride = lineGap * 8.0f;
        for (float y = startOffsetY(staffStride); y <= H + staffStride; y += staffStride) {
            for (int l = 0; l < 5; ++l) {
                DrawLine(dst, { 0.0f, y + static_cast<float>(l) * lineGap },
                         { W, y + static_cast<float>(l) * lineGap }, 1.1f, strongCol);
            }
        }
        break;
    }
    case WbExtendedPattern::CoordinateAxes: {
        const float step = (std::max)(16.0f, 48.0f * z);
        for (float x = startOffset(step); x <= W + step; x += step) {
            DrawLine(dst, { x, 0.0f }, { x, H }, 1.0f, minorCol);
        }
        for (float y = startOffsetY(step); y <= H + step; y += step) {
            DrawLine(dst, { 0.0f, y }, { W, y }, 1.0f, minorCol);
        }
        const float ox = std::clamp(panX + W * 0.5f, 24.0f, W - 24.0f);
        const float oy = std::clamp(panY + H * 0.5f, 24.0f, H - 24.0f);
        const WbColor axisCol = bgColor.IsLight() ? WbColor::FromRgba(35, 45, 60, 210) : WbColor::FromRgba(235, 240, 248, 210);
        DrawArrow(dst, { 12.0f, oy }, { W - 12.0f, oy }, 2.0f, axisCol, false);
        DrawArrow(dst, { ox, H - 12.0f }, { ox, 12.0f }, 2.0f, axisCol, false);
        for (float x = ox + step; x < W - 24.0f; x += step) DrawLine(dst, { x, oy - 4.0f }, { x, oy + 4.0f }, 1.2f, axisCol);
        for (float x = ox - step; x > 24.0f; x -= step) DrawLine(dst, { x, oy - 4.0f }, { x, oy + 4.0f }, 1.2f, axisCol);
        for (float y = oy + step; y < H - 24.0f; y += step) DrawLine(dst, { ox - 4.0f, y }, { ox + 4.0f, y }, 1.2f, axisCol);
        for (float y = oy - step; y > 24.0f; y -= step) DrawLine(dst, { ox - 4.0f, y }, { ox + 4.0f, y }, 1.2f, axisCol);
        break;
    }
    case WbExtendedPattern::IsometricDots: {
        const float dx = (std::max)(12.0f, 36.0f * z);
        const float dy = dx * 0.8660254f;
        const float r = (std::max)(1.0f, 1.5f * z);
        int rowIdx = 0;
        for (float y = startOffsetY(dy); y <= H + dy; y += dy, ++rowIdx) {
            const float xShift = (rowIdx % 2 != 0) ? dx * 0.5f : 0.0f;
            for (float x = startOffset(dx) - dx + xShift; x <= W + dx; x += dx) {
                FillCircle(dst, x, y, r, lineCol);
            }
        }
        break;
    }
    }
}

void BlitImage(WbPixelBuffer& dst, const WbPixelBuffer& src, const WbRect& cropNorm,
               const WbRect& localBounds, const WbTransform& xform, float opacity,
               bool flipX, bool flipY) {
    if (!dst.IsValid() || !src.IsValid() || opacity <= 0.0f) return;
    const WbRect r = localBounds.Normalized();
    if (r.Empty()) return;

    const WbRect crop = cropNorm.Empty() ? WbRect{ 0.0f, 0.0f, 1.0f, 1.0f } : cropNorm.Normalized();
    const float u0 = std::clamp(crop.Left(), 0.0f, 1.0f);
    const float v0 = std::clamp(crop.Top(), 0.0f, 1.0f);
    const float u1 = std::clamp(crop.Right(), 0.0f, 1.0f);
    const float v1 = std::clamp(crop.Bottom(), 0.0f, 1.0f);
    if (u1 <= u0 || v1 <= v0) return;

    const std::array<WbVec2, 4> corners = {
        xform.TransformPoint({ r.Left(), r.Top() }),
        xform.TransformPoint({ r.Right(), r.Top() }),
        xform.TransformPoint({ r.Right(), r.Bottom() }),
        xform.TransformPoint({ r.Left(), r.Bottom() })
    };
    float minX = corners[0].x, maxX = corners[0].x, minY = corners[0].y, maxY = corners[0].y;
    for (int i = 1; i < 4; ++i) {
        minX = (std::min)(minX, corners[i].x);
        maxX = (std::max)(maxX, corners[i].x);
        minY = (std::min)(minY, corners[i].y);
        maxY = (std::max)(maxY, corners[i].y);
    }
    const int x0 = (std::max)(0, static_cast<int>(std::floor(minX)));
    const int x1 = (std::min)(dst.width - 1, static_cast<int>(std::ceil(maxX)));
    const int y0 = (std::max)(0, static_cast<int>(std::floor(minY)));
    const int y1 = (std::min)(dst.height - 1, static_cast<int>(std::ceil(maxY)));

    const WbPixelBuffer straightSrc = src.premultiplied ? src.ToStraight() : src;
    for (int py = y0; py <= y1; ++py) {
        for (int px = x0; px <= x1; ++px) {
            const WbVec2 local = xform.InverseTransformPoint({ static_cast<float>(px) + 0.5f, static_cast<float>(py) + 0.5f });
            if (local.x < r.Left() || local.x > r.Right() || local.y < r.Top() || local.y > r.Bottom()) {
                continue;
            }
            float nu = (local.x - r.Left()) / r.width;
            float nv = (local.y - r.Top()) / r.height;
            if (flipX) nu = 1.0f - nu;
            if (flipY) nv = 1.0f - nv;
            const float su = (u0 + nu * (u1 - u0)) * static_cast<float>(straightSrc.width - 1);
            const float sv = (v0 + nv * (v1 - v0)) * static_cast<float>(straightSrc.height - 1);
            const int sx = std::clamp(static_cast<int>(std::floor(su)), 0, straightSrc.width - 1);
            const int sy = std::clamp(static_cast<int>(std::floor(sv)), 0, straightSrc.height - 1);
            const int sx2 = (std::min)(sx + 1, straightSrc.width - 1);
            const int sy2 = (std::min)(sy + 1, straightSrc.height - 1);
            const float fx = std::clamp(su - static_cast<float>(sx), 0.0f, 1.0f);
            const float fy = std::clamp(sv - static_cast<float>(sy), 0.0f, 1.0f);

            const WbColor c00 = straightSrc.GetPixel(sx, sy);
            const WbColor c10 = straightSrc.GetPixel(sx2, sy);
            const WbColor c01 = straightSrc.GetPixel(sx, sy2);
            const WbColor c11 = straightSrc.GetPixel(sx2, sy2);
            auto bilerp = [&](std::uint8_t a, std::uint8_t b, std::uint8_t c, std::uint8_t d) -> std::uint8_t {
                const float top = static_cast<float>(a) + (static_cast<float>(b) - static_cast<float>(a)) * fx;
                const float bot = static_cast<float>(c) + (static_cast<float>(d) - static_cast<float>(c)) * fx;
                return ClampByte(top + (bot - top) * fy);
            };
            const WbColor sampled{
                bilerp(c00.r, c10.r, c01.r, c11.r),
                bilerp(c00.g, c10.g, c01.g, c11.g),
                bilerp(c00.b, c10.b, c01.b, c11.b),
                bilerp(c00.a, c10.a, c01.a, c11.a)
            };
            dst.BlendPixel(px, py, sampled, opacity);
        }
    }
}

} // namespace Raster

// ---------------------------------------------------------------------------
// Pure-CPU page renderer
// ---------------------------------------------------------------------------

WbPixelBuffer RenderPageSoftware(
    const WbDocument& doc, std::size_t pageIndex, const WbExportOptions& options,
    WbImageDecodeCallback imageDecoder) {
    WbPixelBuffer out;
    if (pageIndex >= doc.pages.size()) return out;

    const WbPage& page = doc.pages[pageIndex];
    const int scale = std::clamp(options.scale, 1, 4);
    const int baseW = std::clamp(options.baseWidth, 16, kMaxExportDim);
    const int baseH = std::clamp(options.baseHeight, 16, kMaxExportDim);
    const int outW = (std::min)(kMaxExportDim, baseW * scale);
    const int outH = (std::min)(kMaxExportDim, baseH * scale);
    const float margin = static_cast<float>(std::clamp(options.marginPx, 0, baseW / 4) * scale);

    out.Resize(outW, outH, options.includeBackground ? page.bgColor : WbColor::Transparent(), false);

    CanvasMapper map;
    if (!options.sourceWorldBounds.Empty()) {
        const WbRect sb = options.sourceWorldBounds.Normalized();
        const float availW = (std::max)(1.0f, static_cast<float>(outW) - margin * 2.0f);
        const float availH = (std::max)(1.0f, static_cast<float>(outH) - margin * 2.0f);
        const float fitScale = (std::min)(availW / sb.width, availH / sb.height);
        map.scaleX = fitScale;
        map.scaleY = fitScale;
        map.offsetX = margin + (availW - sb.width * fitScale) * 0.5f - sb.Left() * fitScale;
        map.offsetY = margin + (availH - sb.height * fitScale) * 0.5f - sb.Top() * fitScale;
    } else {
        const float z = std::clamp(page.zoom, 0.1f, 8.0f) * static_cast<float>(scale);
        map.scaleX = z;
        map.scaleY = z;
        map.offsetX = margin + static_cast<float>(page.viewportX) * static_cast<float>(scale);
        map.offsetY = margin + static_cast<float>(page.viewportY) * static_cast<float>(scale);
    }

    if (options.includePattern) {
        Raster::DrawPattern(out, page.pattern, page.bgColor, page.patternColor,
                            map.offsetX, map.offsetY, map.scaleX);
    }

    // Optional page background image.
    if (options.includeBackground && page.bgImageAssetId != kWbInvalidId) {
        if (const WbAsset* bgAsset = FindAsset(doc, page.bgImageAssetId)) {
            WbPixelBuffer bgImg;
            if (TryDecodeAssetDefault(*bgAsset, imageDecoder, bgImg)) {
                WbRect dstRect{ 0.0f, 0.0f, static_cast<float>(outW), static_cast<float>(outH) };
                Raster::BlitImage(out, bgImg, { 0, 0, 1, 1 }, dstRect, WbTransform::Identity(),
                                  std::clamp(page.bgImageOpacity, 0.0f, 1.0f), false, false);
            }
        }
    }

    // Sort visible objects by zOrder ascending (stable order for ties).
    std::vector<std::size_t> order;
    order.reserve(page.objects.size());
    for (std::size_t i = 0; i < page.objects.size(); ++i) {
        if (!page.objects[i].hidden && page.objects[i].opacity > 0.0f) {
            order.push_back(i);
        }
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
        return page.objects[a].zOrder < page.objects[b].zOrder;
    });

    std::unordered_map<WbId, WbPixelBuffer> decodedCache;
    for (std::size_t idx : order) {
        const WbObject& obj = page.objects[idx];
        switch (obj.kind) {
        case WbObjectKind::StrokeGroup:
            DrawObjectStroke(out, obj, map);
            break;
        case WbObjectKind::Shape:
            DrawObjectShape(out, obj, map);
            break;
        case WbObjectKind::Image: {
            const WbAsset* asset = FindAsset(doc, obj.image.assetId);
            WbPixelBuffer* imgBuf = nullptr;
            if (asset) {
                auto it = decodedCache.find(asset->id);
                if (it == decodedCache.end()) {
                    WbPixelBuffer tmp;
                    if (TryDecodeAssetDefault(*asset, imageDecoder, tmp)) {
                        it = decodedCache.emplace(asset->id, std::move(tmp)).first;
                    }
                }
                if (it != decodedCache.end()) imgBuf = &it->second;
            }
            if (imgBuf && imgBuf->IsValid()) {
                WbTransform worldXf = obj.transform;
                worldXf.tx = worldXf.tx * map.scaleX + map.offsetX;
                worldXf.ty = worldXf.ty * map.scaleY + map.offsetY;
                worldXf.scaleX *= map.scaleX;
                worldXf.scaleY *= map.scaleY;
                Raster::BlitImage(out, *imgBuf, obj.image.cropRect, obj.localBounds, worldXf,
                                  std::clamp(obj.image.opacity * obj.opacity, 0.0f, 1.0f),
                                  obj.image.flipX, obj.image.flipY);
            } else {
                const WbRect r = obj.localBounds.Normalized();
                const WbVec2 p0 = ObjToPixel(obj, map, { r.Left(), r.Top() });
                const WbVec2 p1 = ObjToPixel(obj, map, { r.Right(), r.Bottom() });
                const WbColor ph = WbColor::FromRgba(128, 138, 150, 140);
                Raster::StrokeRect(out, (std::min)(p0.x, p1.x), (std::min)(p0.y, p1.y),
                                   std::fabs(p1.x - p0.x), std::fabs(p1.y - p0.y), 1.5f, ph);
                Raster::DrawLine(out, p0, p1, 1.0f, ph);
                Raster::DrawLine(out, { p0.x, p1.y }, { p1.x, p0.y }, 1.0f, ph);
            }
            break;
        }
        case WbObjectKind::Text:
        case WbObjectKind::StickyNote:
            DrawObjectTextOrSticky(out, obj, map);
            break;
        case WbObjectKind::MindMap:
            DrawObjectMindMap(out, obj, map);
            break;
        case WbObjectKind::Mask:
            DrawObjectMask(out, obj, map);
            break;
        case WbObjectKind::Group:
            break;
        }
    }

    return out;
}

// ---------------------------------------------------------------------------
// Pure-C++ BMP encode/decode (cross-platform)
// ---------------------------------------------------------------------------

std::vector<std::uint8_t> EncodeBmpBytes(const WbPixelBuffer& buf, WbColor bgColor) {
    if (!buf.IsValid()) return {};
    const std::size_t rowStride = ((static_cast<std::size_t>(buf.width) * 3u) + 3u) & ~std::size_t(3u);
    const std::size_t pixelBytes = rowStride * static_cast<std::size_t>(buf.height);
    const std::size_t fileSize = 54u + pixelBytes;

    std::vector<std::uint8_t> out;
    out.reserve(fileSize);

    // BITMAPFILEHEADER (14 bytes)
    out.push_back('B');
    out.push_back('M');
    WriteLe32(out, static_cast<std::uint32_t>(fileSize));
    WriteLe16(out, 0u);
    WriteLe16(out, 0u);
    WriteLe32(out, 54u);

    // BITMAPINFOHEADER (40 bytes)
    WriteLe32(out, 40u);
    WriteLe32(out, static_cast<std::uint32_t>(buf.width));
    WriteLe32(out, static_cast<std::uint32_t>(buf.height)); // positive => bottom-up
    WriteLe16(out, 1u);
    WriteLe16(out, 24u);
    WriteLe32(out, 0u); // BI_RGB
    WriteLe32(out, static_cast<std::uint32_t>(pixelBytes));
    WriteLe32(out, 2835u); // 72 DPI
    WriteLe32(out, 2835u);
    WriteLe32(out, 0u);
    WriteLe32(out, 0u);

    const std::vector<std::uint8_t> rgb = buf.ToRgbBytes(bgColor);
    const std::size_t pad = rowStride - static_cast<std::size_t>(buf.width) * 3u;
    for (int y = buf.height - 1; y >= 0; --y) {
        const std::size_t rowBase = static_cast<std::size_t>(y) * static_cast<std::size_t>(buf.width) * 3u;
        for (int x = 0; x < buf.width; ++x) {
            const std::size_t p = rowBase + static_cast<std::size_t>(x) * 3u;
            out.push_back(rgb[p + 2u]); // B
            out.push_back(rgb[p + 1u]); // G
            out.push_back(rgb[p + 0u]); // R
        }
        for (std::size_t p = 0; p < pad; ++p) {
            out.push_back(0u);
        }
    }
    return out;
}

bool SaveBmpFile(const WbPixelBuffer& buf, const std::filesystem::path& path, WbColor bgColor) {
    const std::vector<std::uint8_t> bytes = EncodeBmpBytes(buf, bgColor);
    return !bytes.empty() && WriteBinaryFile(path, bytes);
}

bool DecodeBmpBytes(const std::vector<std::uint8_t>& bytes, WbPixelBuffer& outBuffer) {
    outBuffer = {};
    if (bytes.size() < 54u || bytes[0] != 'B' || bytes[1] != 'M') return false;
    const std::uint32_t dataOffset = ReadLe32(bytes.data() + 10u);
    const std::uint32_t infoSize = ReadLe32(bytes.data() + 14u);
    if (infoSize < 40u || 14u + infoSize > bytes.size()) return false;

    const std::int32_t w = ReadLeI32(bytes.data() + 18u);
    const std::int32_t rawH = ReadLeI32(bytes.data() + 22u);
    const std::uint16_t planes = ReadLe16(bytes.data() + 26u);
    const std::uint16_t bpp = ReadLe16(bytes.data() + 28u);
    const std::uint32_t compression = ReadLe32(bytes.data() + 30u);

    const bool topDown = rawH < 0;
    const std::int32_t h = topDown ? -rawH : rawH;
    if (w <= 0 || h <= 0 || w > kMaxExportDim || h > kMaxExportDim) return false;
    if (planes != 1u || (bpp != 24u && bpp != 32u) || compression != 0u) return false;

    const std::size_t bytesPerPx = static_cast<std::size_t>(bpp / 8u);
    const std::size_t stride = ((static_cast<std::size_t>(w) * bytesPerPx) + 3u) & ~std::size_t(3u);
    if (dataOffset + stride * static_cast<std::size_t>(h) > bytes.size()) return false;

    outBuffer.Resize(static_cast<int>(w), static_cast<int>(h), WbColor::Transparent(), false);
    for (int y = 0; y < static_cast<int>(h); ++y) {
        const int srcY = topDown ? y : (static_cast<int>(h) - 1 - y);
        const std::uint8_t* row = bytes.data() + dataOffset + static_cast<std::size_t>(srcY) * stride;
        for (int x = 0; x < static_cast<int>(w); ++x) {
            const std::size_t off = static_cast<std::size_t>(x) * bytesPerPx;
            const std::uint8_t b = row[off + 0u];
            const std::uint8_t g = row[off + 1u];
            const std::uint8_t r = row[off + 2u];
            const std::uint8_t a = (bpp == 32u) ? row[off + 3u] : 255u;
            outBuffer.SetPixel(x, y, { r, g, b, a });
        }
    }
    return true;
}

// ---------------------------------------------------------------------------
// High-level export orchestration
// ---------------------------------------------------------------------------

std::vector<std::size_t> ResolveExportPageIndices(const WbDocument& doc, const WbExportOptions& options) {
    std::vector<std::size_t> indices;
    if (options.pageIndices.empty()) {
        indices.reserve(doc.pages.size());
        for (std::size_t i = 0; i < doc.pages.size(); ++i) {
            indices.push_back(i);
        }
        return indices;
    }
    std::unordered_set<std::size_t> seen;
    for (std::size_t idx : options.pageIndices) {
        if (idx < doc.pages.size() && seen.insert(idx).second) {
            indices.push_back(idx);
        }
    }
    return indices;
}

std::vector<std::uint8_t> ExportPagesToPdf(
    const WbDocument& doc, const WbExportOptions& options, WbRenderPageCallback renderPage) {
    const std::vector<std::size_t> indices = ResolveExportPageIndices(doc, options);
    if (indices.empty()) return {};

    WbPdfWriter pdf;
    pdf.SetTitle(options.pdfTitle.empty() ? doc.title : options.pdfTitle);
    pdf.SetAuthor(options.pdfAuthor);
    pdf.SetSubject(options.pdfSubject);
    pdf.SetCreator("Inkeys WhiteboardPro");

    const int scale = std::clamp(options.scale, 1, 4);
    for (std::size_t idx : indices) {
        WbPixelBuffer pageBuf;
        if (renderPage) {
            pageBuf = renderPage(doc, idx, options);
        }
        if (!pageBuf.IsValid()) {
            pageBuf = RenderPageSoftware(doc, idx, options);
        }
        if (!pageBuf.IsValid()) continue;

        const WbColor bg = doc.pages[idx].bgColor.a > 0u ? doc.pages[idx].bgColor : WbColor::White();
        const double pageWpt = static_cast<double>(pageBuf.width) * 72.0 / (96.0 * static_cast<double>(scale));
        const double pageHpt = static_cast<double>(pageBuf.height) * 72.0 / (96.0 * static_cast<double>(scale));

        bool added = false;
#ifdef _WIN32
        std::vector<std::uint8_t> jpgBytes;
        if (EncodeJpegWic(pageBuf, std::clamp(options.jpegQuality, 1, 100), jpgBytes, bg)) {
            added = pdf.AddJpegPage(pageBuf.width, pageBuf.height, jpgBytes, pageWpt, pageHpt);
        }
#endif
        if (!added) {
            const std::vector<std::uint8_t> rgb = pageBuf.ToRgbBytes(bg);
            pdf.AddRgbPage(pageBuf.width, pageBuf.height, rgb, pageWpt, pageHpt);
        }
    }

    if (pdf.PageCount() == 0u) return {};
    return pdf.BuildPdfBytes();
}

std::vector<WbExportFileOutput> ExportDocumentToBytes(
    const WbDocument& doc, const WbExportOptions& options, WbRenderPageCallback renderPage) {
    std::vector<WbExportFileOutput> results;
    if (options.exportFormat == WbExportFormat::Pdf) {
        std::vector<std::uint8_t> pdfBytes = ExportPagesToPdf(doc, options, std::move(renderPage));
        if (!pdfBytes.empty()) {
            results.push_back({ "document.pdf", std::move(pdfBytes) });
        }
        return results;
    }
    if (options.exportFormat == WbExportFormat::Inkb) {
        // .inkb JSON serialization is owned by WhiteboardPro.Serialize.
        return results;
    }

    const std::vector<std::size_t> indices = ResolveExportPageIndices(doc, options);
    for (std::size_t outIdx = 0; outIdx < indices.size(); ++outIdx) {
        const std::size_t pageIdx = indices[outIdx];
        WbPixelBuffer pageBuf;
        if (renderPage) {
            pageBuf = renderPage(doc, pageIdx, options);
        }
        if (!pageBuf.IsValid()) {
            pageBuf = RenderPageSoftware(doc, pageIdx, options);
        }
        if (!pageBuf.IsValid()) continue;

        const WbColor bg = doc.pages[pageIdx].bgColor.a > 0u ? doc.pages[pageIdx].bgColor : WbColor::White();
        std::vector<std::uint8_t> bytes;
        std::string ext;

        switch (options.exportFormat) {
        case WbExportFormat::Png:
            ext = ".png";
#ifdef _WIN32
            if (!EncodePngWic(pageBuf, bytes)) return {};
#else
            return {};
#endif
            break;
        case WbExportFormat::Jpg:
            ext = ".jpg";
#ifdef _WIN32
            if (!EncodeJpegWic(pageBuf, std::clamp(options.jpegQuality, 1, 100), bytes, bg)) return {};
#else
            return {};
#endif
            break;
        case WbExportFormat::Bmp:
            ext = ".bmp";
            bytes = EncodeBmpBytes(pageBuf, bg);
            break;
        default:
            break;
        }
        if (!bytes.empty()) {
            results.push_back({ FormatPageFilename(outIdx + 1u, ext), std::move(bytes) });
        }
    }
    return results;
}

bool ExportDocumentToFiles(
    const WbDocument& doc, const std::filesystem::path& targetPath,
    const WbExportOptions& options, WbRenderPageCallback renderPage,
    std::vector<std::filesystem::path>* outWrittenPaths) {
    if (outWrittenPaths) outWrittenPaths->clear();
    if (targetPath.empty()) return false;

    const std::vector<WbExportFileOutput> outputs = ExportDocumentToBytes(doc, options, std::move(renderPage));
    if (outputs.empty()) return false;

    const std::string ext = LowerExt(targetPath);
    const bool singleFileTarget =
        (options.exportFormat == WbExportFormat::Pdf) ||
        (outputs.size() == 1u && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".bmp"));

    if (singleFileTarget) {
        if (!WriteBinaryFile(targetPath, outputs[0].bytes)) return false;
        if (outWrittenPaths) outWrittenPaths->push_back(targetPath);
        return true;
    }

    std::error_code ec;
    std::filesystem::create_directories(targetPath, ec);
    if (ec) return false;
    for (const auto& item : outputs) {
        const std::filesystem::path fullPath = targetPath / item.suggestedFilename;
        if (!WriteBinaryFile(fullPath, item.bytes)) return false;
        if (outWrittenPaths) outWrittenPaths->push_back(fullPath);
    }
    return true;
}

// ---------------------------------------------------------------------------
// Windows WIC & Clipboard helpers
// ---------------------------------------------------------------------------

#ifdef _WIN32

bool EncodePngWic(const WbPixelBuffer& buf, std::vector<std::uint8_t>& outBytes) {
    return EncodeWicCommon(buf, GUID_ContainerFormatPng, false, WbColor::Transparent(), 100, outBytes);
}

bool EncodePngWicToFile(const WbPixelBuffer& buf, const std::filesystem::path& path) {
    std::vector<std::uint8_t> bytes;
    return EncodePngWic(buf, bytes) && WriteBinaryFile(path, bytes);
}

bool EncodeJpegWic(const WbPixelBuffer& buf, int quality, std::vector<std::uint8_t>& outBytes, WbColor bgColor) {
    return EncodeWicCommon(buf, GUID_ContainerFormatJpeg, true, bgColor, quality, outBytes);
}

bool EncodeJpegWicToFile(const WbPixelBuffer& buf, int quality, const std::filesystem::path& path, WbColor bgColor) {
    std::vector<std::uint8_t> bytes;
    return EncodeJpegWic(buf, quality, bytes, bgColor) && WriteBinaryFile(path, bytes);
}

bool EncodeBmpWic(const WbPixelBuffer& buf, std::vector<std::uint8_t>& outBytes, WbColor bgColor) {
    return EncodeWicCommon(buf, GUID_ContainerFormatBmp, true, bgColor, 100, outBytes);
}

bool EncodeBmpWicToFile(const WbPixelBuffer& buf, const std::filesystem::path& path, WbColor bgColor) {
    std::vector<std::uint8_t> bytes;
    return EncodeBmpWic(buf, bytes, bgColor) && WriteBinaryFile(path, bytes);
}

bool DecodeImageWic(const std::vector<std::uint8_t>& bytes, WbDecodedImage& outImage) {
    outImage = {};
    if (bytes.empty()) return false;

    ComScope com;
    if (!com) return false;
    ScopedCom<IWICImagingFactory> factory;
    if (!CreateWicFactory(factory)) return false;

    ScopedCom<IWICStream> stream;
    if (FAILED(factory->CreateStream(stream.Put()))) return false;
    // WIC InitializeFromMemory accepts non-const BYTE* for read-only decoding.
    if (FAILED(stream->InitializeFromMemory(
            const_cast<BYTE*>(bytes.data()), static_cast<DWORD>(bytes.size())))) {
        return false;
    }

    ScopedCom<IWICBitmapDecoder> decoder;
    if (FAILED(factory->CreateDecoderFromStream(
            stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.Put()))) {
        return false;
    }
    return DecodeWicDecoderToOutput(factory.Get(), decoder.Get(), outImage);
}

bool DecodeImageWicFromFile(const std::filesystem::path& path, WbDecodedImage& outImage) {
    std::vector<std::uint8_t> bytes;
    if (!ReadBinaryFile(path, bytes)) return false;
    return DecodeImageWic(bytes, outImage);
}

bool CopyImageToClipboard(HWND hwnd, const WbPixelBuffer& buf, WbColor bgColor) {
    if (!buf.IsValid()) return false;
    const WbPixelBuffer straight = buf.premultiplied ? buf.ToStraight() : buf;

    std::vector<std::uint8_t> pngBytes;
    const bool havePng = EncodePngWic(straight, pngBytes);

    // Build CF_DIBV5 (32-bit BGRA bottom-up with BI_BITFIELDS masks for alpha-aware apps).
    const std::size_t dibV5RowBytes = static_cast<std::size_t>(straight.width) * 4u;
    const std::size_t dibV5ImgSize = dibV5RowBytes * static_cast<std::size_t>(straight.height);
    std::vector<std::uint8_t> dibV5(sizeof(BITMAPV5HEADER) + dibV5ImgSize, 0u);
    {
        auto* hdr = reinterpret_cast<BITMAPV5HEADER*>(dibV5.data());
        hdr->bV5Size = sizeof(BITMAPV5HEADER);
        hdr->bV5Width = straight.width;
        hdr->bV5Height = straight.height;
        hdr->bV5Planes = 1;
        hdr->bV5BitCount = 32;
        hdr->bV5Compression = BI_BITFIELDS;
        hdr->bV5SizeImage = static_cast<DWORD>(dibV5ImgSize);
        hdr->bV5RedMask = 0x00FF0000u;
        hdr->bV5GreenMask = 0x0000FF00u;
        hdr->bV5BlueMask = 0x000000FFu;
        hdr->bV5AlphaMask = 0xFF000000u;
        hdr->bV5CSType = LCS_WINDOWS_COLOR_SPACE;
        hdr->bV5Intent = LCS_GM_IMAGES;

        std::uint8_t* dst = dibV5.data() + sizeof(BITMAPV5HEADER);
        for (int y = 0; y < straight.height; ++y) {
            const int srcY = straight.height - 1 - y;
            std::uint8_t* row = dst + static_cast<std::size_t>(y) * dibV5RowBytes;
            for (int x = 0; x < straight.width; ++x) {
                const WbColor px = straight.GetPixel(x, srcY);
                row[static_cast<std::size_t>(x) * 4u + 0u] = px.b;
                row[static_cast<std::size_t>(x) * 4u + 1u] = px.g;
                row[static_cast<std::size_t>(x) * 4u + 2u] = px.r;
                row[static_cast<std::size_t>(x) * 4u + 3u] = px.a;
            }
        }
    }

    // Build legacy CF_DIB (24-bit BGR bottom-up composited over bgColor).
    const std::vector<std::uint8_t> bmpFile = EncodeBmpBytes(straight, bgColor);
    const std::size_t dibOffset = 14u;
    const bool haveDib24 = (bmpFile.size() > dibOffset);

    if (!OpenClipboard(hwnd)) return false;
    EmptyClipboard();

    bool anyOk = false;
    if (havePng) {
        const UINT pngFmt = RegisterClipboardFormatW(L"PNG");
        if (pngFmt != 0u && SetClipboardBytes(pngFmt, pngBytes.data(), pngBytes.size())) {
            anyOk = true;
        }
    }
    if (SetClipboardBytes(CF_DIBV5, dibV5.data(), dibV5.size())) {
        anyOk = true;
    }
    if (haveDib24 && SetClipboardBytes(CF_DIB, bmpFile.data() + dibOffset, bmpFile.size() - dibOffset)) {
        anyOk = true;
    }

    CloseClipboard();
    return anyOk;
}

bool LoadImageFromClipboard(HWND hwnd, WbDecodedImage& outImage) {
    outImage = {};
    if (!OpenClipboard(hwnd)) {
        if (!hwnd || !OpenClipboard(nullptr)) return false;
    }

    bool loaded = false;

    // 1. Registered "PNG" format (preserves alpha & lossless pixels).
    const UINT pngFmt = RegisterClipboardFormatW(L"PNG");
    if (pngFmt != 0u && IsClipboardFormatAvailable(pngFmt)) {
        std::vector<std::uint8_t> pngBytes;
        if (ReadHGlobalToVector(GetClipboardData(pngFmt), pngBytes) &&
            DecodeImageWic(pngBytes, outImage)) {
            loaded = true;
        }
    }

    // 2. CF_DIBV5
    if (!loaded && IsClipboardFormatAvailable(CF_DIBV5)) {
        std::vector<std::uint8_t> dibBytes;
        if (ReadHGlobalToVector(GetClipboardData(CF_DIBV5), dibBytes) &&
            DecodeDibMemoryToBuffer(dibBytes.data(), dibBytes.size(), outImage.buffer)) {
            outImage.originalWidth = outImage.buffer.width;
            outImage.originalHeight = outImage.buffer.height;
            outImage.mimeType = "image/png";
            EncodePngWic(outImage.buffer, outImage.pngBytes);
            loaded = true;
        }
    }

    // 3. CF_DIB
    if (!loaded && IsClipboardFormatAvailable(CF_DIB)) {
        std::vector<std::uint8_t> dibBytes;
        if (ReadHGlobalToVector(GetClipboardData(CF_DIB), dibBytes) &&
            DecodeDibMemoryToBuffer(dibBytes.data(), dibBytes.size(), outImage.buffer)) {
            outImage.originalWidth = outImage.buffer.width;
            outImage.originalHeight = outImage.buffer.height;
            outImage.mimeType = "image/png";
            EncodePngWic(outImage.buffer, outImage.pngBytes);
            loaded = true;
        }
    }

    // 4. CF_BITMAP
    if (!loaded && IsClipboardFormatAvailable(CF_BITMAP)) {
        auto hBmp = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        BITMAP bm{};
        if (hBmp && GetObjectW(hBmp, sizeof(bm), &bm) == sizeof(bm) && bm.bmWidth > 0 && bm.bmHeight > 0) {
            HDC hdc = GetDC(hwnd);
            if (hdc) {
                BITMAPINFO bi{};
                bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bi.bmiHeader.biWidth = bm.bmWidth;
                bi.bmiHeader.biHeight = -bm.bmHeight; // top-down
                bi.bmiHeader.biPlanes = 1;
                bi.bmiHeader.biBitCount = 32;
                bi.bmiHeader.biCompression = BI_RGB;
                std::vector<std::uint8_t> bgra(static_cast<std::size_t>(bm.bmWidth) * static_cast<std::size_t>(bm.bmHeight) * 4u);
                if (GetDIBits(hdc, hBmp, 0, static_cast<UINT>(bm.bmHeight), bgra.data(), &bi, DIB_RGB_COLORS) > 0) {
                    // Force opaque if all alpha bytes are zero.
                    bool anyAlpha = false;
                    for (std::size_t i = 3; i < bgra.size(); i += 4) {
                        if (bgra[i] != 0u) { anyAlpha = true; break; }
                    }
                    if (!anyAlpha) {
                        for (std::size_t i = 3; i < bgra.size(); i += 4) bgra[i] = 255u;
                    }
                    outImage.buffer = WbPixelBuffer::FromBgraBytes(bm.bmWidth, bm.bmHeight, bgra, false);
                    outImage.originalWidth = bm.bmWidth;
                    outImage.originalHeight = bm.bmHeight;
                    outImage.mimeType = "image/png";
                    EncodePngWic(outImage.buffer, outImage.pngBytes);
                    loaded = outImage.buffer.IsValid();
                }
                ReleaseDC(hwnd, hdc);
            }
        }
    }

    // 5. CF_HDROP (image file copied in Explorer via Ctrl+C; clipboard owns HDROP, never DragFinish).
    if (!loaded && IsClipboardFormatAvailable(CF_HDROP)) {
        auto hDrop = static_cast<HDROP>(GetClipboardData(CF_HDROP));
        if (hDrop) {
            const UINT count = DragQueryFileW(hDrop, 0xFFFFFFFFu, nullptr, 0);
            for (UINT i = 0; i < count && !loaded; ++i) {
                const UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
                if (len == 0u || len > 32767u) continue;
                std::wstring pathBuf(static_cast<std::size_t>(len), L'\0');
                if (DragQueryFileW(hDrop, i, pathBuf.data(), len + 1u) > 0u) {
                    if (DecodeImageWicFromFile(std::filesystem::path(pathBuf), outImage) &&
                        outImage.buffer.IsValid()) {
                        loaded = true;
                    }
                }
            }
        }
    }

    CloseClipboard();
    return loaded;
}

#endif // _WIN32

} // namespace Inkeys::WhiteboardPro

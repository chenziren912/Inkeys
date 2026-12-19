#include "WhiteboardPro.Serialize.h"
#include "WhiteboardPro.Document.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace Inkeys::WhiteboardPro
{
	namespace
	{
		constexpr const char* kFormatTag = "Inkeys.WhiteboardPro";
		constexpr int kMaxJsonDepth = 64;
		constexpr std::uint64_t kMaxMaskPixels = 16384ULL * 16384ULL;

		// =====================================================================
		// Base64 codec (RFC 4648)
		// =====================================================================
		constexpr char kB64Table[] =
			"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

		int B64Value(unsigned char c) noexcept
		{
			if (c >= 'A' && c <= 'Z') return c - 'A';
			if (c >= 'a' && c <= 'z') return (c - 'a') + 26;
			if (c >= '0' && c <= '9') return (c - '0') + 52;
			if (c == '+') return 62;
			if (c == '/') return 63;
			return -1;
		}

		// =====================================================================
		// JSON value model (stores raw integer representations for exact 64-bit IDs)
		// =====================================================================
		struct JsonValue
		{
			enum class Type : std::uint8_t
			{
				Null,
				Bool,
				Number,
				String,
				Array,
				Object
			};

			Type type = Type::Null;
			bool boolVal = false;
			double numVal = 0.0;
			std::string numText;
			std::string strVal;
			std::vector<JsonValue> arrVal;
			std::vector<std::pair<std::string, JsonValue>> objVal;

			[[nodiscard]] const JsonValue* Find(std::string_view key) const noexcept
			{
				if (type != Type::Object) return nullptr;
				for (const auto& [k, v] : objVal)
				{
					if (k == key) return &v;
				}
				return nullptr;
			}
		};

		// =====================================================================
		// RFC-8259 UTF-8 JSON Writer
		// =====================================================================
		class JsonWriter
		{
		public:
			explicit JsonWriter(bool pretty) : pretty_(pretty) {}

			std::string& Buffer() noexcept { return out_; }

			void BeginObject()
			{
				out_.push_back('{');
				++depth_;
			}

			void EndObject(bool hadItems)
			{
				--depth_;
				if (pretty_ && hadItems)
				{
					NewLine();
				}
				out_.push_back('}');
			}

			void BeginArray()
			{
				out_.push_back('[');
				++depth_;
			}

			void EndArray(bool hadItems)
			{
				--depth_;
				if (pretty_ && hadItems)
				{
					NewLine();
				}
				out_.push_back(']');
			}

			void Key(std::string_view key, bool& first)
			{
				if (!first) out_.push_back(',');
				first = false;
				if (pretty_) NewLine();
				WriteString(key);
				out_.push_back(':');
				if (pretty_) out_.push_back(' ');
			}

			void ArrayItem(bool& first)
			{
				if (!first) out_.push_back(',');
				first = false;
				if (pretty_) NewLine();
			}

			void WriteBool(bool v)
			{
				out_.append(v ? "true" : "false");
			}

			void WriteUInt64(std::uint64_t v)
			{
				char buf[32];
				const auto res = std::to_chars(buf, buf + sizeof(buf), v);
				out_.append(buf, static_cast<std::size_t>(res.ptr - buf));
			}

			void WriteInt64(std::int64_t v)
			{
				char buf[32];
				const auto res = std::to_chars(buf, buf + sizeof(buf), v);
				out_.append(buf, static_cast<std::size_t>(res.ptr - buf));
			}

			void WriteDouble(double v)
			{
				if (!std::isfinite(v))
				{
					out_.push_back('0');
					return;
				}
				if (v == 0.0) v = 0.0; // Avoid "-0".
				char buf[64];
				const auto res = std::to_chars(buf, buf + sizeof(buf), v);
				out_.append(buf, static_cast<std::size_t>(res.ptr - buf));
			}

			void WriteFloat(float v)
			{
				if (!std::isfinite(v))
				{
					out_.push_back('0');
					return;
				}
				if (v == 0.0f) v = 0.0f;
				char buf[64];
				const auto res = std::to_chars(buf, buf + sizeof(buf), v);
				out_.append(buf, static_cast<std::size_t>(res.ptr - buf));
			}

			void WriteString(std::string_view s)
			{
				static constexpr char kHex[] = "0123456789abcdef";
				out_.push_back('"');
				for (const unsigned char c : s)
				{
					switch (c)
					{
					case '"': out_.append("\\\""); break;
					case '\\': out_.append("\\\\"); break;
					case '\b': out_.append("\\b"); break;
					case '\f': out_.append("\\f"); break;
					case '\n': out_.append("\\n"); break;
					case '\r': out_.append("\\r"); break;
					case '\t': out_.append("\\t"); break;
					default:
						if (c < 0x20)
						{
							out_.append("\\u00");
							out_.push_back(kHex[(c >> 4) & 0x0F]);
							out_.push_back(kHex[c & 0x0F]);
						}
						else
						{
							out_.push_back(static_cast<char>(c));
						}
						break;
					}
				}
				out_.push_back('"');
			}

			void WriteColor(const WbColor& c)
			{
				out_.push_back('[');
				WriteUInt64(c.r);
				out_.push_back(',');
				WriteUInt64(c.g);
				out_.push_back(',');
				WriteUInt64(c.b);
				out_.push_back(',');
				WriteUInt64(c.a);
				out_.push_back(']');
			}

			void WriteRect(const WbRect& r)
			{
				out_.push_back('[');
				WriteFloat(r.x);
				out_.push_back(',');
				WriteFloat(r.y);
				out_.push_back(',');
				WriteFloat(r.width);
				out_.push_back(',');
				WriteFloat(r.height);
				out_.push_back(']');
			}

		private:
			void NewLine()
			{
				out_.push_back('\n');
				for (int i = 0; i < depth_; ++i)
				{
					out_.append("  ");
				}
			}

			bool pretty_ = false;
			int depth_ = 0;
			std::string out_;
		};

		// =====================================================================
		// RFC-8259 UTF-8 JSON Recursive-Descent Parser
		// =====================================================================
		class JsonParser
		{
		public:
			explicit JsonParser(std::string_view input) : input_(input) {}

			bool Parse(JsonValue& out, std::string& outError)
			{
				SkipUtf8Bom();
				SkipWs();
				if (!ParseValue(out, 0, outError))
				{
					return false;
				}
				SkipWs();
				if (pos_ != input_.size())
				{
					return Fail("Unexpected trailing content", outError);
				}
				return true;
			}

		private:
			bool Fail(const char* msg, std::string& outError) const
			{
				outError = std::string(msg) + " at offset " + std::to_string(pos_);
				return false;
			}

			void SkipUtf8Bom() noexcept
			{
				if (input_.size() >= 3 &&
					static_cast<unsigned char>(input_[0]) == 0xEF &&
					static_cast<unsigned char>(input_[1]) == 0xBB &&
					static_cast<unsigned char>(input_[2]) == 0xBF)
				{
					pos_ = 3;
				}
			}

			void SkipWs() noexcept
			{
				while (pos_ < input_.size())
				{
					const char c = input_[pos_];
					if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
					{
						++pos_;
					}
					else
					{
						break;
					}
				}
			}

			static void AppendUtf8(std::string& dst, std::uint32_t cp)
			{
				if (cp <= 0x7Fu)
				{
					dst.push_back(static_cast<char>(cp));
				}
				else if (cp <= 0x7FFu)
				{
					dst.push_back(static_cast<char>(0xC0u | (cp >> 6)));
					dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
				}
				else if (cp <= 0xFFFFu)
				{
					dst.push_back(static_cast<char>(0xE0u | (cp >> 12)));
					dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
					dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
				}
				else
				{
					dst.push_back(static_cast<char>(0xF0u | (cp >> 18)));
					dst.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
					dst.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
					dst.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
				}
			}

			bool ParseHex4(std::uint32_t& outVal) noexcept
			{
				if (pos_ + 4 > input_.size()) return false;
				std::uint32_t val = 0;
				for (int i = 0; i < 4; ++i)
				{
					const char c = input_[pos_++];
					val <<= 4;
					if (c >= '0' && c <= '9') val |= static_cast<std::uint32_t>(c - '0');
					else if (c >= 'a' && c <= 'f') val |= static_cast<std::uint32_t>(c - 'a' + 10);
					else if (c >= 'A' && c <= 'F') val |= static_cast<std::uint32_t>(c - 'A' + 10);
					else return false;
				}
				outVal = val;
				return true;
			}

			bool ParseString(std::string& outStr, std::string& outError)
			{
				if (pos_ >= input_.size() || input_[pos_] != '"')
				{
					return Fail("Expected '\"'", outError);
				}
				++pos_;
				outStr.clear();

				while (pos_ < input_.size())
				{
					const unsigned char c = static_cast<unsigned char>(input_[pos_++]);
					if (c == '"') return true;
					if (c < 0x20)
					{
						return Fail("Unescaped control character in string", outError);
					}
					if (c == '\\')
					{
						if (pos_ >= input_.size())
						{
							return Fail("Unterminated escape sequence", outError);
						}
						const char esc = input_[pos_++];
						switch (esc)
						{
						case '"': outStr.push_back('"'); break;
						case '\\': outStr.push_back('\\'); break;
						case '/': outStr.push_back('/'); break;
						case 'b': outStr.push_back('\b'); break;
						case 'f': outStr.push_back('\f'); break;
						case 'n': outStr.push_back('\n'); break;
						case 'r': outStr.push_back('\r'); break;
						case 't': outStr.push_back('\t'); break;
						case 'u':
						{
							std::uint32_t u1 = 0;
							if (!ParseHex4(u1))
							{
								return Fail("Invalid \\u escape", outError);
							}
							if (u1 >= 0xD800u && u1 <= 0xDBFFu)
							{
								if (pos_ + 2 > input_.size() || input_[pos_] != '\\' || input_[pos_ + 1] != 'u')
								{
									return Fail("Missing low surrogate", outError);
								}
								pos_ += 2;
								std::uint32_t u2 = 0;
								if (!ParseHex4(u2) || u2 < 0xDC00u || u2 > 0xDFFFu)
								{
									return Fail("Invalid low surrogate", outError);
								}
								const std::uint32_t cp =
									0x10000u + (((u1 - 0xD800u) << 10) | (u2 - 0xDC00u));
								AppendUtf8(outStr, cp);
							}
							else if (u1 >= 0xDC00u && u1 <= 0xDFFFu)
							{
								return Fail("Unexpected lone low surrogate", outError);
							}
							else
							{
								AppendUtf8(outStr, u1);
							}
							break;
						}
						default:
							return Fail("Invalid escape character", outError);
						}
					}
					else
					{
						outStr.push_back(static_cast<char>(c));
					}
				}
				return Fail("Unterminated string", outError);
			}

			bool ParseNumber(JsonValue& out, std::string& outError)
			{
				const std::size_t start = pos_;
				if (pos_ < input_.size() && input_[pos_] == '-') ++pos_;
				if (pos_ >= input_.size()) return Fail("Invalid number", outError);

				if (input_[pos_] == '0')
				{
					++pos_;
					if (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9')
					{
						return Fail("Leading zeros not allowed in JSON number", outError);
					}
				}
				else if (input_[pos_] >= '1' && input_[pos_] <= '9')
				{
					while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
				}
				else
				{
					return Fail("Invalid number", outError);
				}

				if (pos_ < input_.size() && input_[pos_] == '.')
				{
					++pos_;
					if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
					{
						return Fail("Invalid fraction in number", outError);
					}
					while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
				}

				if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E'))
				{
					++pos_;
					if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) ++pos_;
					if (pos_ >= input_.size() || input_[pos_] < '0' || input_[pos_] > '9')
					{
						return Fail("Invalid exponent in number", outError);
					}
					while (pos_ < input_.size() && input_[pos_] >= '0' && input_[pos_] <= '9') ++pos_;
				}

				const std::string_view token = input_.substr(start, pos_ - start);
				double val = 0.0;
				const auto res = std::from_chars(token.data(), token.data() + token.size(), val);
				if (res.ec != std::errc{} || !std::isfinite(val))
				{
					// Still allow unsigned 64-bit integers larger than double precision if valid integer syntax.
					std::uint64_t dummy = 0;
					const auto ires = std::from_chars(token.data(), token.data() + token.size(), dummy);
					if (ires.ec != std::errc{} || ires.ptr != token.data() + token.size())
					{
						return Fail("Number out of range", outError);
					}
				}

				out.type = JsonValue::Type::Number;
				out.numVal = val;
				out.numText.assign(token);
				return true;
			}

			bool ParseArray(JsonValue& out, int depth, std::string& outError)
			{
				if (depth >= kMaxJsonDepth) return Fail("Maximum JSON nesting depth exceeded", outError);
				++pos_; // skip '['
				out.type = JsonValue::Type::Array;
				SkipWs();
				if (pos_ < input_.size() && input_[pos_] == ']')
				{
					++pos_;
					return true;
				}
				while (true)
				{
					SkipWs();
					JsonValue elem;
					if (!ParseValue(elem, depth + 1, outError)) return false;
					out.arrVal.push_back(std::move(elem));
					SkipWs();
					if (pos_ >= input_.size()) return Fail("Unterminated array", outError);
					if (input_[pos_] == ']')
					{
						++pos_;
						return true;
					}
					if (input_[pos_] != ',') return Fail("Expected ',' or ']' in array", outError);
					++pos_;
				}
			}

			bool ParseObject(JsonValue& out, int depth, std::string& outError)
			{
				if (depth >= kMaxJsonDepth) return Fail("Maximum JSON nesting depth exceeded", outError);
				++pos_; // skip '{'
				out.type = JsonValue::Type::Object;
				SkipWs();
				if (pos_ < input_.size() && input_[pos_] == '}')
				{
					++pos_;
					return true;
				}
				while (true)
				{
					SkipWs();
					std::string key;
					if (!ParseString(key, outError)) return false;
					SkipWs();
					if (pos_ >= input_.size() || input_[pos_] != ':')
					{
						return Fail("Expected ':' after object key", outError);
					}
					++pos_;
					SkipWs();
					JsonValue val;
					if (!ParseValue(val, depth + 1, outError)) return false;
					out.objVal.emplace_back(std::move(key), std::move(val));
					SkipWs();
					if (pos_ >= input_.size()) return Fail("Unterminated object", outError);
					if (input_[pos_] == '}')
					{
						++pos_;
						return true;
					}
					if (input_[pos_] != ',') return Fail("Expected ',' or '}' in object", outError);
					++pos_;
				}
			}

			bool ParseValue(JsonValue& out, int depth, std::string& outError)
			{
				if (pos_ >= input_.size()) return Fail("Unexpected end of JSON input", outError);
				const char c = input_[pos_];
				if (c == '{') return ParseObject(out, depth, outError);
				if (c == '[') return ParseArray(out, depth, outError);
				if (c == '"')
				{
					out.type = JsonValue::Type::String;
					return ParseString(out.strVal, outError);
				}
				if (c == 't')
				{
					if (input_.substr(pos_, 4) == "true")
					{
						pos_ += 4;
						out.type = JsonValue::Type::Bool;
						out.boolVal = true;
						return true;
					}
					return Fail("Invalid literal", outError);
				}
				if (c == 'f')
				{
					if (input_.substr(pos_, 5) == "false")
					{
						pos_ += 5;
						out.type = JsonValue::Type::Bool;
						out.boolVal = false;
						return true;
					}
					return Fail("Invalid literal", outError);
				}
				if (c == 'n')
				{
					if (input_.substr(pos_, 4) == "null")
					{
						pos_ += 4;
						out.type = JsonValue::Type::Null;
						return true;
					}
					return Fail("Invalid literal", outError);
				}
				if (c == '-' || (c >= '0' && c <= '9'))
				{
					return ParseNumber(out, outError);
				}
				return Fail("Unexpected character in JSON value", outError);
			}

			std::string_view input_;
			std::size_t pos_ = 0;
		};

		// =====================================================================
		// Enum string mappings
		// =====================================================================
		template <typename E>
		struct EnumEntry
		{
			E value;
			const char* name;
		};

		template <typename E, std::size_t N>
		const char* EnumToString(E v, const std::array<EnumEntry<E>, N>& table, const char* fallback) noexcept
		{
			for (const auto& e : table)
			{
				if (e.value == v) return e.name;
			}
			return fallback;
		}

		template <typename E, std::size_t N>
		bool EnumFromString(std::string_view s, const std::array<EnumEntry<E>, N>& table, E& out) noexcept
		{
			for (const auto& e : table)
			{
				if (s == e.name)
				{
					out = e.value;
					return true;
				}
			}
			return false;
		}

		constexpr std::array<EnumEntry<WbObjectKind>, 8> kObjectKindTable = {{
			{ WbObjectKind::StrokeGroup, "StrokeGroup" },
			{ WbObjectKind::Shape, "Shape" },
			{ WbObjectKind::Image, "Image" },
			{ WbObjectKind::Text, "Text" },
			{ WbObjectKind::StickyNote, "StickyNote" },
			{ WbObjectKind::MindMap, "MindMap" },
			{ WbObjectKind::Mask, "Mask" },
			{ WbObjectKind::Group, "Group" }
		}};

		constexpr std::array<EnumEntry<WbExtendedPattern>, 11> kPatternTable = {{
			{ WbExtendedPattern::Blank, "Blank" },
			{ WbExtendedPattern::Dots, "Dots" },
			{ WbExtendedPattern::Grid, "Grid" },
			{ WbExtendedPattern::RuledLines, "RuledLines" },
			{ WbExtendedPattern::TianZiGe, "TianZiGe" },
			{ WbExtendedPattern::MiZiGe, "MiZiGe" },
			{ WbExtendedPattern::PinyinGrid, "PinyinGrid" },
			{ WbExtendedPattern::EnglishFourLine, "EnglishFourLine" },
			{ WbExtendedPattern::MusicStaff, "MusicStaff" },
			{ WbExtendedPattern::CoordinateAxes, "CoordinateAxes" },
			{ WbExtendedPattern::IsometricDots, "IsometricDots" }
		}};

		constexpr std::array<EnumEntry<WbPenStyle>, 5> kPenStyleTable = {{
			{ WbPenStyle::Ballpoint, "Ballpoint" },
			{ WbPenStyle::Highlighter, "Highlighter" },
			{ WbPenStyle::Brush, "Brush" },
			{ WbPenStyle::Dashed, "Dashed" },
			{ WbPenStyle::SmartPen, "SmartPen" }
		}};

		constexpr std::array<EnumEntry<WbShapeKind>, 24> kShapeKindTable = {{
			{ WbShapeKind::Line, "Line" },
			{ WbShapeKind::DashedLine, "DashedLine" },
			{ WbShapeKind::Arrow, "Arrow" },
			{ WbShapeKind::DoubleArrow, "DoubleArrow" },
			{ WbShapeKind::Rect, "Rect" },
			{ WbShapeKind::RoundRect, "RoundRect" },
			{ WbShapeKind::Circle, "Circle" },
			{ WbShapeKind::Ellipse, "Ellipse" },
			{ WbShapeKind::Triangle, "Triangle" },
			{ WbShapeKind::RightTriangle, "RightTriangle" },
			{ WbShapeKind::IsoscelesTriangle, "IsoscelesTriangle" },
			{ WbShapeKind::Diamond, "Diamond" },
			{ WbShapeKind::Parallelogram, "Parallelogram" },
			{ WbShapeKind::Trapezoid, "Trapezoid" },
			{ WbShapeKind::RegularPolygon, "RegularPolygon" },
			{ WbShapeKind::Star5, "Star5" },
			{ WbShapeKind::FunctionPlot, "FunctionPlot" },
			{ WbShapeKind::SolidCube, "SolidCube" },
			{ WbShapeKind::SolidCuboid, "SolidCuboid" },
			{ WbShapeKind::SolidCylinder, "SolidCylinder" },
			{ WbShapeKind::SolidCone, "SolidCone" },
			{ WbShapeKind::SolidPyramid, "SolidPyramid" },
			{ WbShapeKind::SolidPrism, "SolidPrism" },
			{ WbShapeKind::SolidSphere, "SolidSphere" }
		}};

		constexpr std::array<EnumEntry<WbFunctionKind>, 9> kFunctionKindTable = {{
			{ WbFunctionKind::Linear, "Linear" },
			{ WbFunctionKind::Quadratic, "Quadratic" },
			{ WbFunctionKind::Cubic, "Cubic" },
			{ WbFunctionKind::Sine, "Sine" },
			{ WbFunctionKind::Cosine, "Cosine" },
			{ WbFunctionKind::Tangent, "Tangent" },
			{ WbFunctionKind::Reciprocal, "Reciprocal" },
			{ WbFunctionKind::Exponential, "Exponential" },
			{ WbFunctionKind::Logarithm, "Logarithm" }
		}};

		constexpr std::array<EnumEntry<WbTextAlign>, 3> kTextAlignTable = {{
			{ WbTextAlign::Left, "Left" },
			{ WbTextAlign::Center, "Center" },
			{ WbTextAlign::Right, "Right" }
		}};

		constexpr std::array<EnumEntry<WbMindMapLayout>, 3> kMindMapLayoutTable = {{
			{ WbMindMapLayout::TreeRight, "TreeRight" },
			{ WbMindMapLayout::MindMapRadial, "MindMapRadial" },
			{ WbMindMapLayout::OrgChartDown, "OrgChartDown" }
		}};

		// =====================================================================
		// Typed read helpers
		// =====================================================================
		bool ReadUInt64(const JsonValue& v, std::uint64_t& out) noexcept
		{
			if (v.type != JsonValue::Type::Number) return false;
			std::uint64_t parsed = 0;
			const auto res = std::from_chars(
				v.numText.data(), v.numText.data() + v.numText.size(), parsed);
			if (res.ec == std::errc{} && res.ptr == v.numText.data() + v.numText.size())
			{
				out = parsed;
				return true;
			}
			return false;
		}

		bool ReadInt32(const JsonValue& v, std::int32_t& out) noexcept
		{
			if (v.type != JsonValue::Type::Number) return false;
			std::int32_t parsed = 0;
			const auto res = std::from_chars(
				v.numText.data(), v.numText.data() + v.numText.size(), parsed);
			if (res.ec == std::errc{} && res.ptr == v.numText.data() + v.numText.size())
			{
				out = parsed;
				return true;
			}
			return false;
		}

		bool ReadUInt32(const JsonValue& v, std::uint32_t& out) noexcept
		{
			std::uint64_t tmp = 0;
			if (!ReadUInt64(v, tmp) || tmp > (std::numeric_limits<std::uint32_t>::max)()) return false;
			out = static_cast<std::uint32_t>(tmp);
			return true;
		}

		void ReadOptionalString(const JsonValue& obj, std::string_view key, std::string& out)
		{
			if (const auto* v = obj.Find(key); v && v->type == JsonValue::Type::String)
			{
				out = v->strVal;
			}
		}

		void ReadOptionalBool(const JsonValue& obj, std::string_view key, bool& out) noexcept
		{
			if (const auto* v = obj.Find(key); v && v->type == JsonValue::Type::Bool)
			{
				out = v->boolVal;
			}
		}

		void ReadOptionalFloat(const JsonValue& obj, std::string_view key, float& out) noexcept
		{
			if (const auto* v = obj.Find(key); v && v->type == JsonValue::Type::Number && std::isfinite(v->numVal))
			{
				out = static_cast<float>(v->numVal);
			}
		}

		void ReadOptionalDouble(const JsonValue& obj, std::string_view key, double& out) noexcept
		{
			if (const auto* v = obj.Find(key); v && v->type == JsonValue::Type::Number && std::isfinite(v->numVal))
			{
				out = v->numVal;
			}
		}

		void ReadOptionalId(const JsonValue& obj, std::string_view key, WbId& out) noexcept
		{
			if (const auto* v = obj.Find(key))
			{
				std::uint64_t tmp = 0;
				if (ReadUInt64(*v, tmp)) out = tmp;
			}
		}

		void ReadOptionalInt32(const JsonValue& obj, std::string_view key, std::int32_t& out) noexcept
		{
			if (const auto* v = obj.Find(key))
			{
				std::int32_t tmp = 0;
				if (ReadInt32(*v, tmp)) out = tmp;
			}
		}

		void ReadOptionalUInt32(const JsonValue& obj, std::string_view key, std::uint32_t& out) noexcept
		{
			if (const auto* v = obj.Find(key))
			{
				std::uint32_t tmp = 0;
				if (ReadUInt32(*v, tmp)) out = tmp;
			}
		}

		bool ReadColor(const JsonValue& v, WbColor& out) noexcept
		{
			if (v.type != JsonValue::Type::Array || v.arrVal.size() != 4) return false;
			std::array<std::uint8_t, 4> ch{};
			for (std::size_t i = 0; i < 4; ++i)
			{
				std::uint64_t n = 0;
				if (!ReadUInt64(v.arrVal[i], n) || n > 255) return false;
				ch[i] = static_cast<std::uint8_t>(n);
			}
			out = { ch[0], ch[1], ch[2], ch[3] };
			return true;
		}

		void ReadOptionalColor(const JsonValue& obj, std::string_view key, WbColor& out) noexcept
		{
			if (const auto* v = obj.Find(key))
			{
				WbColor tmp;
				if (ReadColor(*v, tmp)) out = tmp;
			}
		}

		bool ReadRect(const JsonValue& v, WbRect& out) noexcept
		{
			if (v.type != JsonValue::Type::Array || v.arrVal.size() != 4) return false;
			std::array<float, 4> vals{};
			for (std::size_t i = 0; i < 4; ++i)
			{
				if (v.arrVal[i].type != JsonValue::Type::Number || !std::isfinite(v.arrVal[i].numVal))
				{
					return false;
				}
				vals[i] = static_cast<float>(v.arrVal[i].numVal);
			}
			out = { vals[0], vals[1], vals[2], vals[3] };
			return true;
		}

		void ReadOptionalRect(const JsonValue& obj, std::string_view key, WbRect& out) noexcept
		{
			if (const auto* v = obj.Find(key))
			{
				WbRect tmp;
				if (ReadRect(*v, tmp)) out = tmp;
			}
		}

		// =====================================================================
		// Domain serialize helpers
		// =====================================================================
		void WriteStroke(JsonWriter& w, const WbStrokeData& s)
		{
			w.BeginObject();
			bool first = true;
			w.Key("style", first);
			w.WriteString(EnumToString(s.style, kPenStyleTable, "Ballpoint"));
			w.Key("color", first);
			w.WriteColor(s.color);
			w.Key("baseWidth", first);
			w.WriteFloat(s.baseWidth);
			w.Key("opacity", first);
			w.WriteFloat(s.opacity);
			w.Key("smoothed", first);
			w.WriteBool(s.smoothed);
			w.Key("points", first);
			w.BeginArray();
			bool pf = true;
			for (const auto& pt : s.points)
			{
				w.ArrayItem(pf);
				w.Buffer().push_back('[');
				w.WriteFloat(pt.x);
				w.Buffer().push_back(',');
				w.WriteFloat(pt.y);
				w.Buffer().push_back(',');
				w.WriteFloat(pt.pressure);
				w.Buffer().push_back(',');
				w.WriteFloat(pt.timeSec);
				w.Buffer().push_back(']');
			}
			w.EndArray(!s.points.empty());
			w.EndObject(true);
		}

		void WriteShape(JsonWriter& w, const WbShapeData& sh)
		{
			w.BeginObject();
			bool f = true;
			w.Key("kind", f);
			w.WriteString(EnumToString(sh.kind, kShapeKindTable, "Rect"));
			w.Key("fillColor", f);
			w.WriteColor(sh.fillColor);
			w.Key("strokeColor", f);
			w.WriteColor(sh.strokeColor);
			w.Key("strokeWidth", f);
			w.WriteFloat(sh.strokeWidth);
			w.Key("dashed", f);
			w.WriteBool(sh.dashed);
			w.Key("cornerRadius", f);
			w.WriteFloat(sh.cornerRadius);
			w.Key("sides", f);
			w.WriteInt64(sh.sides);
			w.Key("trapezoidTopRatio", f);
			w.WriteFloat(sh.trapezoidTopRatio);
			w.Key("skewRatio", f);
			w.WriteFloat(sh.skewRatio);
			w.Key("functionKind", f);
			w.WriteString(EnumToString(sh.functionKind, kFunctionKindTable, "Linear"));
			w.Key("fnA", f);
			w.WriteFloat(sh.fnA);
			w.Key("fnB", f);
			w.WriteFloat(sh.fnB);
			w.Key("fnC", f);
			w.WriteFloat(sh.fnC);
			w.Key("domainMin", f);
			w.WriteFloat(sh.domainMin);
			w.Key("domainMax", f);
			w.WriteFloat(sh.domainMax);
			w.Key("yaw", f);
			w.WriteFloat(sh.yaw);
			w.Key("pitch", f);
			w.WriteFloat(sh.pitch);
			w.Key("roll", f);
			w.WriteFloat(sh.roll);
			w.Key("auxiliaryFlags", f);
			w.WriteUInt64(sh.auxiliaryFlags);
			w.EndObject(true);
		}

		void WriteImage(JsonWriter& w, const WbImageData& img)
		{
			w.BeginObject();
			bool f = true;
			w.Key("assetId", f);
			w.WriteUInt64(img.assetId);
			w.Key("pixelWidth", f);
			w.WriteInt64(img.pixelWidth);
			w.Key("pixelHeight", f);
			w.WriteInt64(img.pixelHeight);
			w.Key("cropRect", f);
			w.WriteRect(img.cropRect);
			w.Key("opacity", f);
			w.WriteFloat(img.opacity);
			w.Key("flipX", f);
			w.WriteBool(img.flipX);
			w.Key("flipY", f);
			w.WriteBool(img.flipY);
			w.EndObject(true);
		}

		void WriteText(JsonWriter& w, const WbTextData& td)
		{
			w.BeginObject();
			bool f = true;
			w.Key("text", f);
			w.WriteString(td.text);
			w.Key("style", f);
			w.BeginObject();
			bool sf = true;
			w.Key("fontFamily", sf);
			w.WriteString(td.style.fontFamily);
			w.Key("fontSize", sf);
			w.WriteFloat(td.style.fontSize);
			w.Key("bold", sf);
			w.WriteBool(td.style.bold);
			w.Key("italic", sf);
			w.WriteBool(td.style.italic);
			w.Key("underline", sf);
			w.WriteBool(td.style.underline);
			w.Key("align", sf);
			w.WriteString(EnumToString(td.style.align, kTextAlignTable, "Left"));
			w.Key("textColor", sf);
			w.WriteColor(td.style.textColor);
			w.Key("bgColor", sf);
			w.WriteColor(td.style.bgColor);
			w.Key("borderColor", sf);
			w.WriteColor(td.style.borderColor);
			w.Key("borderWidth", sf);
			w.WriteFloat(td.style.borderWidth);
			w.Key("padding", sf);
			w.WriteFloat(td.style.padding);
			w.Key("wordWrap", sf);
			w.WriteBool(td.style.wordWrap);
			w.EndObject(true);
			w.EndObject(true);
		}

		void WriteMindMap(JsonWriter& w, const WbMindMapData& mm)
		{
			w.BeginObject();
			bool f = true;
			w.Key("layout", f);
			w.WriteString(EnumToString(mm.layout, kMindMapLayoutTable, "MindMapRadial"));
			w.Key("rootId", f);
			w.WriteUInt64(mm.rootId);
			w.Key("hGap", f);
			w.WriteFloat(mm.hGap);
			w.Key("vGap", f);
			w.WriteFloat(mm.vGap);
			w.Key("nodes", f);
			w.BeginArray();
			bool nf = true;
			for (const auto& node : mm.nodes)
			{
				w.ArrayItem(nf);
				w.BeginObject();
				bool kf = true;
				w.Key("id", kf);
				w.WriteUInt64(node.id);
				w.Key("parentId", kf);
				w.WriteUInt64(node.parentId);
				w.Key("text", kf);
				w.WriteString(node.text);
				w.Key("color", kf);
				w.WriteColor(node.color);
				w.Key("textColor", kf);
				w.WriteColor(node.textColor);
				w.Key("collapsed", kf);
				w.WriteBool(node.collapsed);
				w.Key("rect", kf);
				w.WriteRect(node.rect);
				w.EndObject(true);
			}
			w.EndArray(!mm.nodes.empty());
			w.EndObject(true);
		}

		void WriteMask(JsonWriter& w, const WbMaskData& mask)
		{
			w.BeginObject();
			bool f = true;
			w.Key("bounds", f);
			w.WriteRect(mask.bounds);
			w.Key("gridW", f);
			w.WriteInt64(mask.gridW);
			w.Key("gridH", f);
			w.WriteInt64(mask.gridH);
			w.Key("color", f);
			w.WriteColor(mask.color);
			w.Key("label", f);
			w.WriteString(mask.label);
			w.Key("alphaBase64", f);
			w.WriteString(Base64Encode(mask.alpha));
			w.EndObject(true);
		}

		void WriteObject(JsonWriter& w, const WbObject& obj)
		{
			w.BeginObject();
			bool f = true;
			w.Key("id", f);
			w.WriteUInt64(obj.id);
			w.Key("kind", f);
			w.WriteString(EnumToString(obj.kind, kObjectKindTable, "Shape"));
			w.Key("zOrder", f);
			w.WriteInt64(obj.zOrder);
			w.Key("groupId", f);
			w.WriteUInt64(obj.groupId);
			w.Key("parentId", f);
			w.WriteUInt64(obj.parentId);
			w.Key("locked", f);
			w.WriteBool(obj.locked);
			w.Key("hidden", f);
			w.WriteBool(obj.hidden);
			w.Key("infiniteClone", f);
			w.WriteBool(obj.infiniteClone);
			w.Key("opacity", f);
			w.WriteFloat(obj.opacity);
			if (!obj.name.empty())
			{
				w.Key("name", f);
				w.WriteString(obj.name);
			}
			w.Key("transform", f);
			w.Buffer().push_back('[');
			w.WriteFloat(obj.transform.tx);
			w.Buffer().push_back(',');
			w.WriteFloat(obj.transform.ty);
			w.Buffer().push_back(',');
			w.WriteFloat(obj.transform.scaleX);
			w.Buffer().push_back(',');
			w.WriteFloat(obj.transform.scaleY);
			w.Buffer().push_back(',');
			w.WriteFloat(obj.transform.rotationRad);
			w.Buffer().push_back(']');

			w.Key("localBounds", f);
			w.WriteRect(obj.localBounds);

			switch (obj.kind)
			{
			case WbObjectKind::StrokeGroup:
				w.Key("strokes", f);
				w.BeginArray();
				{
					bool sf = true;
					for (const auto& s : obj.strokes)
					{
						w.ArrayItem(sf);
						WriteStroke(w, s);
					}
				}
				w.EndArray(!obj.strokes.empty());
				break;
			case WbObjectKind::Shape:
				w.Key("shape", f);
				WriteShape(w, obj.shape);
				break;
			case WbObjectKind::Image:
				w.Key("image", f);
				WriteImage(w, obj.image);
				break;
			case WbObjectKind::Text:
			case WbObjectKind::StickyNote:
				w.Key("text", f);
				WriteText(w, obj.text);
				break;
			case WbObjectKind::MindMap:
				w.Key("mindMap", f);
				WriteMindMap(w, obj.mindMap);
				break;
			case WbObjectKind::Mask:
				w.Key("mask", f);
				WriteMask(w, obj.mask);
				break;
			case WbObjectKind::Group:
				break;
			}
			w.EndObject(true);
		}

		bool ReadStroke(const JsonValue& v, WbStrokeData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Stroke entry must be an object";
				return false;
			}
			if (const auto* s = v.Find("style"); s && s->type == JsonValue::Type::String)
			{
				EnumFromString(s->strVal, kPenStyleTable, out.style);
			}
			ReadOptionalColor(v, "color", out.color);
			ReadOptionalFloat(v, "baseWidth", out.baseWidth);
			ReadOptionalFloat(v, "opacity", out.opacity);
			ReadOptionalBool(v, "smoothed", out.smoothed);
			if (const auto* pts = v.Find("points"); pts)
			{
				if (pts->type != JsonValue::Type::Array)
				{
					outError = "Stroke points must be an array";
					return false;
				}
				out.points.reserve(pts->arrVal.size());
				for (const auto& pt : pts->arrVal)
				{
					if (pt.type != JsonValue::Type::Array || pt.arrVal.size() < 2 ||
						pt.arrVal[0].type != JsonValue::Type::Number ||
						pt.arrVal[1].type != JsonValue::Type::Number ||
						!std::isfinite(pt.arrVal[0].numVal) ||
						!std::isfinite(pt.arrVal[1].numVal))
					{
						outError = "Stroke point must have numeric [x, y]";
						return false;
					}
					WbStrokePoint sp;
					sp.x = static_cast<float>(pt.arrVal[0].numVal);
					sp.y = static_cast<float>(pt.arrVal[1].numVal);
					if (pt.arrVal.size() >= 3 && pt.arrVal[2].type == JsonValue::Type::Number &&
						std::isfinite(pt.arrVal[2].numVal))
					{
						sp.pressure = static_cast<float>(pt.arrVal[2].numVal);
					}
					if (pt.arrVal.size() >= 4 && pt.arrVal[3].type == JsonValue::Type::Number &&
						std::isfinite(pt.arrVal[3].numVal))
					{
						sp.timeSec = static_cast<float>(pt.arrVal[3].numVal);
					}
					out.points.push_back(sp);
				}
			}
			return true;
		}

		bool ReadShape(const JsonValue& v, WbShapeData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Shape payload must be an object";
				return false;
			}
			if (const auto* k = v.Find("kind"); k && k->type == JsonValue::Type::String)
			{
				EnumFromString(k->strVal, kShapeKindTable, out.kind);
			}
			ReadOptionalColor(v, "fillColor", out.fillColor);
			ReadOptionalColor(v, "strokeColor", out.strokeColor);
			ReadOptionalFloat(v, "strokeWidth", out.strokeWidth);
			ReadOptionalBool(v, "dashed", out.dashed);
			ReadOptionalFloat(v, "cornerRadius", out.cornerRadius);
			std::int32_t sides = out.sides;
			ReadOptionalInt32(v, "sides", sides);
			out.sides = sides;
			ReadOptionalFloat(v, "trapezoidTopRatio", out.trapezoidTopRatio);
			ReadOptionalFloat(v, "skewRatio", out.skewRatio);
			if (const auto* fk = v.Find("functionKind"); fk && fk->type == JsonValue::Type::String)
			{
				EnumFromString(fk->strVal, kFunctionKindTable, out.functionKind);
			}
			ReadOptionalFloat(v, "fnA", out.fnA);
			ReadOptionalFloat(v, "fnB", out.fnB);
			ReadOptionalFloat(v, "fnC", out.fnC);
			ReadOptionalFloat(v, "domainMin", out.domainMin);
			ReadOptionalFloat(v, "domainMax", out.domainMax);
			ReadOptionalFloat(v, "yaw", out.yaw);
			ReadOptionalFloat(v, "pitch", out.pitch);
			ReadOptionalFloat(v, "roll", out.roll);
			ReadOptionalUInt32(v, "auxiliaryFlags", out.auxiliaryFlags);
			return true;
		}

		bool ReadImage(const JsonValue& v, WbImageData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Image payload must be an object";
				return false;
			}
			ReadOptionalId(v, "assetId", out.assetId);
			std::int32_t pw = out.pixelWidth;
			std::int32_t ph = out.pixelHeight;
			ReadOptionalInt32(v, "pixelWidth", pw);
			ReadOptionalInt32(v, "pixelHeight", ph);
			out.pixelWidth = pw;
			out.pixelHeight = ph;
			ReadOptionalRect(v, "cropRect", out.cropRect);
			ReadOptionalFloat(v, "opacity", out.opacity);
			ReadOptionalBool(v, "flipX", out.flipX);
			ReadOptionalBool(v, "flipY", out.flipY);
			return true;
		}

		bool ReadText(const JsonValue& v, WbTextData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Text payload must be an object";
				return false;
			}
			ReadOptionalString(v, "text", out.text);
			if (const auto* st = v.Find("style"); st && st->type == JsonValue::Type::Object)
			{
				ReadOptionalString(*st, "fontFamily", out.style.fontFamily);
				ReadOptionalFloat(*st, "fontSize", out.style.fontSize);
				ReadOptionalBool(*st, "bold", out.style.bold);
				ReadOptionalBool(*st, "italic", out.style.italic);
				ReadOptionalBool(*st, "underline", out.style.underline);
				if (const auto* al = st->Find("align"); al && al->type == JsonValue::Type::String)
				{
					EnumFromString(al->strVal, kTextAlignTable, out.style.align);
				}
				ReadOptionalColor(*st, "textColor", out.style.textColor);
				ReadOptionalColor(*st, "bgColor", out.style.bgColor);
				ReadOptionalColor(*st, "borderColor", out.style.borderColor);
				ReadOptionalFloat(*st, "borderWidth", out.style.borderWidth);
				ReadOptionalFloat(*st, "padding", out.style.padding);
				ReadOptionalBool(*st, "wordWrap", out.style.wordWrap);
			}
			return true;
		}

		bool ReadMindMap(const JsonValue& v, WbMindMapData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "MindMap payload must be an object";
				return false;
			}
			if (const auto* l = v.Find("layout"); l && l->type == JsonValue::Type::String)
			{
				EnumFromString(l->strVal, kMindMapLayoutTable, out.layout);
			}
			ReadOptionalId(v, "rootId", out.rootId);
			ReadOptionalFloat(v, "hGap", out.hGap);
			ReadOptionalFloat(v, "vGap", out.vGap);
			if (const auto* nodes = v.Find("nodes"); nodes)
			{
				if (nodes->type != JsonValue::Type::Array)
				{
					outError = "MindMap nodes must be an array";
					return false;
				}
				out.nodes.reserve(nodes->arrVal.size());
				for (const auto& nv : nodes->arrVal)
				{
					if (nv.type != JsonValue::Type::Object)
					{
						outError = "MindMap node must be an object";
						return false;
					}
					WbMindMapNode node;
					ReadOptionalId(nv, "id", node.id);
					ReadOptionalId(nv, "parentId", node.parentId);
					ReadOptionalString(nv, "text", node.text);
					ReadOptionalColor(nv, "color", node.color);
					ReadOptionalColor(nv, "textColor", node.textColor);
					ReadOptionalBool(nv, "collapsed", node.collapsed);
					ReadOptionalRect(nv, "rect", node.rect);
					out.nodes.push_back(std::move(node));
				}
			}
			return true;
		}

		bool ReadMask(const JsonValue& v, WbMaskData& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Mask payload must be an object";
				return false;
			}
			ReadOptionalRect(v, "bounds", out.bounds);
			std::int32_t gw = 0;
			std::int32_t gh = 0;
			ReadOptionalInt32(v, "gridW", gw);
			ReadOptionalInt32(v, "gridH", gh);
			if (gw < 0 || gh < 0)
			{
				outError = "Mask grid dimensions must be non-negative";
				return false;
			}
			const std::uint64_t totalPixels = static_cast<std::uint64_t>(gw) * static_cast<std::uint64_t>(gh);
			if (totalPixels > kMaxMaskPixels)
			{
				outError = "Mask grid dimensions exceed safety limit";
				return false;
			}
			out.gridW = gw;
			out.gridH = gh;
			ReadOptionalColor(v, "color", out.color);
			ReadOptionalString(v, "label", out.label);
			if (const auto* b64 = v.Find("alphaBase64"); b64 && b64->type == JsonValue::Type::String)
			{
				if (!Base64Decode(b64->strVal, out.alpha, &outError))
				{
					return false;
				}
			}
			if (totalPixels > 0 && out.alpha.size() != static_cast<std::size_t>(totalPixels))
			{
				outError = "Mask alpha buffer size does not match gridW * gridH";
				return false;
			}
			return true;
		}

		bool ReadObject(const JsonValue& v, WbObject& out, std::string& outError)
		{
			if (v.type != JsonValue::Type::Object)
			{
				outError = "Object entry must be an object";
				return false;
			}
			ReadOptionalId(v, "id", out.id);
			if (const auto* k = v.Find("kind"); k && k->type == JsonValue::Type::String)
			{
				if (!EnumFromString(k->strVal, kObjectKindTable, out.kind))
				{
					outError = "Unknown object kind: " + k->strVal;
					return false;
				}
			}
			else
			{
				outError = "Object missing required 'kind' string";
				return false;
			}
			ReadOptionalInt32(v, "zOrder", out.zOrder);
			ReadOptionalId(v, "groupId", out.groupId);
			ReadOptionalId(v, "parentId", out.parentId);
			ReadOptionalBool(v, "locked", out.locked);
			ReadOptionalBool(v, "hidden", out.hidden);
			ReadOptionalBool(v, "infiniteClone", out.infiniteClone);
			ReadOptionalFloat(v, "opacity", out.opacity);
			ReadOptionalString(v, "name", out.name);
			if (const auto* tr = v.Find("transform"); tr && tr->type == JsonValue::Type::Array && tr->arrVal.size() == 5)
			{
				for (std::size_t i = 0; i < 5; ++i)
				{
					if (tr->arrVal[i].type != JsonValue::Type::Number || !std::isfinite(tr->arrVal[i].numVal))
					{
						outError = "Object 'transform' entries must be finite numbers";
						return false;
					}
				}
				out.transform.tx = static_cast<float>(tr->arrVal[0].numVal);
				out.transform.ty = static_cast<float>(tr->arrVal[1].numVal);
				out.transform.scaleX = static_cast<float>(tr->arrVal[2].numVal);
				out.transform.scaleY = static_cast<float>(tr->arrVal[3].numVal);
				out.transform.rotationRad = static_cast<float>(tr->arrVal[4].numVal);
			}
			ReadOptionalRect(v, "localBounds", out.localBounds);

			switch (out.kind)
			{
			case WbObjectKind::StrokeGroup:
				if (const auto* arr = v.Find("strokes"); arr)
				{
					if (arr->type != JsonValue::Type::Array)
					{
						outError = "Object 'strokes' must be an array";
						return false;
					}
					out.strokes.reserve(arr->arrVal.size());
					for (const auto& sv : arr->arrVal)
					{
						WbStrokeData sd;
						if (!ReadStroke(sv, sd, outError)) return false;
						out.strokes.push_back(std::move(sd));
					}
				}
				break;
			case WbObjectKind::Shape:
				if (const auto* sv = v.Find("shape"); sv && !ReadShape(*sv, out.shape, outError)) return false;
				break;
			case WbObjectKind::Image:
				if (const auto* iv = v.Find("image"); iv && !ReadImage(*iv, out.image, outError)) return false;
				break;
			case WbObjectKind::Text:
			case WbObjectKind::StickyNote:
				if (const auto* tv = v.Find("text"); tv && !ReadText(*tv, out.text, outError)) return false;
				break;
			case WbObjectKind::MindMap:
				if (const auto* mv = v.Find("mindMap"); mv && !ReadMindMap(*mv, out.mindMap, outError)) return false;
				break;
			case WbObjectKind::Mask:
				if (const auto* mk = v.Find("mask"); mk && !ReadMask(*mk, out.mask, outError)) return false;
				break;
			case WbObjectKind::Group:
				break;
			}
			return true;
		}

		std::filesystem::path Utf8ToPath(std::string_view utf8Path)
		{
			std::u8string u8;
			u8.reserve(utf8Path.size());
			for (const char c : utf8Path)
			{
				u8.push_back(static_cast<char8_t>(static_cast<unsigned char>(c)));
			}
			return std::filesystem::path(u8);
		}
	}

	// =========================================================================
	// Public Base64 API
	// =========================================================================
	std::string Base64Encode(const std::uint8_t* data, std::size_t size)
	{
		if (!data || size == 0) return {};
		std::string out;
		out.reserve(((size + 2) / 3) * 4);
		std::size_t i = 0;
		while (i + 3 <= size)
		{
			const std::uint32_t triple =
				(static_cast<std::uint32_t>(data[i]) << 16) |
				(static_cast<std::uint32_t>(data[i + 1]) << 8) |
				static_cast<std::uint32_t>(data[i + 2]);
			out.push_back(kB64Table[(triple >> 18) & 0x3Fu]);
			out.push_back(kB64Table[(triple >> 12) & 0x3Fu]);
			out.push_back(kB64Table[(triple >> 6) & 0x3Fu]);
			out.push_back(kB64Table[triple & 0x3Fu]);
			i += 3;
		}
		if (i < size)
		{
			const std::uint32_t b0 = data[i];
			const bool hasB1 = (i + 1 < size);
			const std::uint32_t b1 = hasB1 ? data[i + 1] : 0u;
			const std::uint32_t triple = (b0 << 16) | (b1 << 8);
			out.push_back(kB64Table[(triple >> 18) & 0x3Fu]);
			out.push_back(kB64Table[(triple >> 12) & 0x3Fu]);
			out.push_back(hasB1 ? kB64Table[(triple >> 6) & 0x3Fu] : '=');
			out.push_back('=');
		}
		return out;
	}

	std::string Base64Encode(const std::vector<std::uint8_t>& bytes)
	{
		return Base64Encode(bytes.data(), bytes.size());
	}

	bool Base64Decode(
		std::string_view encoded,
		std::vector<std::uint8_t>& outBytes,
		std::string* outError)
	{
		outBytes.clear();
		std::string clean;
		clean.reserve(encoded.size());
		for (const char c : encoded)
		{
			if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
			clean.push_back(c);
		}
		if (clean.empty()) return true;
		if (clean.size() % 4 != 0)
		{
			if (outError) *outError = "Invalid Base64 length";
			return false;
		}

		outBytes.reserve((clean.size() / 4) * 3);
		for (std::size_t i = 0; i < clean.size(); i += 4)
		{
			const char c0 = clean[i];
			const char c1 = clean[i + 1];
			const char c2 = clean[i + 2];
			const char c3 = clean[i + 3];
			const bool isLast = (i + 4 == clean.size());

			const int v0 = B64Value(static_cast<unsigned char>(c0));
			const int v1 = B64Value(static_cast<unsigned char>(c1));
			if (v0 < 0 || v1 < 0)
			{
				outBytes.clear();
				if (outError) *outError = "Invalid Base64 character";
				return false;
			}

			if (c2 == '=')
			{
				if (!isLast || c3 != '=')
				{
					outBytes.clear();
					if (outError) *outError = "Invalid Base64 padding";
					return false;
				}
				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18) |
					(static_cast<std::uint32_t>(v1) << 12);
				outBytes.push_back(static_cast<std::uint8_t>((triple >> 16) & 0xFFu));
			}
			else if (c3 == '=')
			{
				if (!isLast)
				{
					outBytes.clear();
					if (outError) *outError = "Invalid Base64 padding";
					return false;
				}
				const int v2 = B64Value(static_cast<unsigned char>(c2));
				if (v2 < 0)
				{
					outBytes.clear();
					if (outError) *outError = "Invalid Base64 character";
					return false;
				}
				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18) |
					(static_cast<std::uint32_t>(v1) << 12) |
					(static_cast<std::uint32_t>(v2) << 6);
				outBytes.push_back(static_cast<std::uint8_t>((triple >> 16) & 0xFFu));
				outBytes.push_back(static_cast<std::uint8_t>((triple >> 8) & 0xFFu));
			}
			else
			{
				const int v2 = B64Value(static_cast<unsigned char>(c2));
				const int v3 = B64Value(static_cast<unsigned char>(c3));
				if (v2 < 0 || v3 < 0)
				{
					outBytes.clear();
					if (outError) *outError = "Invalid Base64 character";
					return false;
				}
				const std::uint32_t triple =
					(static_cast<std::uint32_t>(v0) << 18) |
					(static_cast<std::uint32_t>(v1) << 12) |
					(static_cast<std::uint32_t>(v2) << 6) |
					static_cast<std::uint32_t>(v3);
				outBytes.push_back(static_cast<std::uint8_t>((triple >> 16) & 0xFFu));
				outBytes.push_back(static_cast<std::uint8_t>((triple >> 8) & 0xFFu));
				outBytes.push_back(static_cast<std::uint8_t>(triple & 0xFFu));
			}
		}
		return true;
	}

	// =========================================================================
	// Public JSON / .inkb serialization API
	// =========================================================================
	WbSerializeResult SaveToJsonString(const WbDocument& doc, std::string& outJson, bool pretty)
	{
		try
		{
			JsonWriter w(pretty);
			w.BeginObject();
			bool f = true;
			w.Key("format", f);
			w.WriteString(kFormatTag);
			w.Key("schemaVersion", f);
			w.WriteUInt64(doc.schemaVersion == 0 ? kWbSchemaVersion : doc.schemaVersion);
			w.Key("title", f);
			w.WriteString(doc.title);
			w.Key("activePageIndex", f);
			w.WriteUInt64(static_cast<std::uint64_t>(doc.activePageIndex));
			w.Key("nextId", f);
			w.WriteUInt64(doc.nextId);

			w.Key("pages", f);
			w.BeginArray();
			bool pf = true;
			for (const auto& page : doc.pages)
			{
				w.ArrayItem(pf);
				w.BeginObject();
				bool kf = true;
				w.Key("id", kf);
				w.WriteUInt64(page.id);
				w.Key("name", kf);
				w.WriteString(page.name);
				w.Key("bgColor", kf);
				w.WriteColor(page.bgColor);
				w.Key("pattern", kf);
				w.WriteString(EnumToString(page.pattern, kPatternTable, "Blank"));
				w.Key("patternColor", kf);
				w.WriteColor(page.patternColor);
				w.Key("bgImageAssetId", kf);
				w.WriteUInt64(page.bgImageAssetId);
				w.Key("bgImageOpacity", kf);
				w.WriteFloat(page.bgImageOpacity);
				w.Key("viewportX", kf);
				w.WriteDouble(page.viewportX);
				w.Key("viewportY", kf);
				w.WriteDouble(page.viewportY);
				w.Key("zoom", kf);
				w.WriteFloat(page.zoom);
				w.Key("objects", kf);
				w.BeginArray();
				bool of = true;
				for (const auto& obj : page.objects)
				{
					w.ArrayItem(of);
					WriteObject(w, obj);
				}
				w.EndArray(!page.objects.empty());
				w.EndObject(true);
			}
			w.EndArray(!doc.pages.empty());

			w.Key("assets", f);
			w.BeginArray();
			bool af = true;
			for (const auto& asset : doc.assets)
			{
				w.ArrayItem(af);
				w.BeginObject();
				bool kf = true;
				w.Key("id", kf);
				w.WriteUInt64(asset.id);
				w.Key("mimeType", kf);
				w.WriteString(asset.mimeType);
				if (!asset.name.empty())
				{
					w.Key("name", kf);
					w.WriteString(asset.name);
				}
				w.Key("contentHash", kf);
				w.WriteUInt64(asset.contentHash);
				w.Key("dataBase64", kf);
				w.WriteString(Base64Encode(asset.bytes));
				w.EndObject(true);
			}
			w.EndArray(!doc.assets.empty());
			w.EndObject(true);

			outJson = std::move(w.Buffer());
			return { true, {} };
		}
		catch (...)
		{
			return { false, "Out of memory or unexpected error while serializing document" };
		}
	}

	WbSerializeResult LoadFromJsonString(std::string_view json, WbDocument& outDoc)
	{
		try
		{
			JsonParser parser(json);
			JsonValue root;
			std::string err;
			if (!parser.Parse(root, err))
			{
				return { false, std::move(err) };
			}
			if (root.type != JsonValue::Type::Object)
			{
				return { false, "Root JSON value must be an object" };
			}

			if (const auto* fmt = root.Find("format"))
			{
				if (fmt->type != JsonValue::Type::String || fmt->strVal != kFormatTag)
				{
					return { false, "Unrecognized WhiteboardPro format header" };
				}
			}

			const auto* ver = root.Find("schemaVersion");
			if (!ver)
			{
				return { false, "Missing required 'schemaVersion' field" };
			}
			std::uint32_t schemaVersion = 0;
			if (!ReadUInt32(*ver, schemaVersion) || schemaVersion == 0 || schemaVersion > kWbSchemaVersion)
			{
				return { false, "Unsupported schemaVersion" };
			}

			WbDocument doc;
			doc.schemaVersion = schemaVersion;
			ReadOptionalString(root, "title", doc.title);

			if (const auto* ap = root.Find("activePageIndex"))
			{
				std::uint64_t idx = 0;
				if (!ReadUInt64(*ap, idx))
				{
					return { false, "Invalid 'activePageIndex'" };
				}
				doc.activePageIndex = static_cast<std::size_t>(idx);
			}
			ReadOptionalId(root, "nextId", doc.nextId);

			const auto* pages = root.Find("pages");
			if (!pages || pages->type != JsonValue::Type::Array)
			{
				return { false, "Missing or invalid 'pages' array" };
			}

			doc.pages.reserve(pages->arrVal.size());
			for (const auto& pv : pages->arrVal)
			{
				if (pv.type != JsonValue::Type::Object)
				{
					return { false, "Page entry must be an object" };
				}
				WbPage page;
				ReadOptionalId(pv, "id", page.id);
				ReadOptionalString(pv, "name", page.name);
				ReadOptionalColor(pv, "bgColor", page.bgColor);
				if (const auto* pat = pv.Find("pattern"); pat && pat->type == JsonValue::Type::String)
				{
					EnumFromString(pat->strVal, kPatternTable, page.pattern);
				}
				ReadOptionalColor(pv, "patternColor", page.patternColor);
				ReadOptionalId(pv, "bgImageAssetId", page.bgImageAssetId);
				ReadOptionalFloat(pv, "bgImageOpacity", page.bgImageOpacity);
				ReadOptionalDouble(pv, "viewportX", page.viewportX);
				ReadOptionalDouble(pv, "viewportY", page.viewportY);
				ReadOptionalFloat(pv, "zoom", page.zoom);
				page.zoom = std::clamp(page.zoom, 0.1f, 8.0f);

				if (const auto* objs = pv.Find("objects"))
				{
					if (objs->type != JsonValue::Type::Array)
					{
						return { false, "Page 'objects' must be an array" };
					}
					page.objects.reserve(objs->arrVal.size());
					for (const auto& ov : objs->arrVal)
					{
						WbObject obj;
						if (!ReadObject(ov, obj, err))
						{
							return { false, std::move(err) };
						}
						page.objects.push_back(std::move(obj));
					}
				}
				doc.pages.push_back(std::move(page));
			}

			if (const auto* assets = root.Find("assets"))
			{
				if (assets->type != JsonValue::Type::Array)
				{
					return { false, "'assets' must be an array" };
				}
				doc.assets.reserve(assets->arrVal.size());
				for (const auto& av : assets->arrVal)
				{
					if (av.type != JsonValue::Type::Object)
					{
						return { false, "Asset entry must be an object" };
					}
					WbAsset asset;
					ReadOptionalId(av, "id", asset.id);
					ReadOptionalString(av, "mimeType", asset.mimeType);
					ReadOptionalString(av, "name", asset.name);
					ReadOptionalId(av, "contentHash", asset.contentHash);
					if (const auto* b64 = av.Find("dataBase64"))
					{
						if (b64->type != JsonValue::Type::String)
						{
							return { false, "Asset 'dataBase64' must be a string" };
						}
						if (!Base64Decode(b64->strVal, asset.bytes, &err))
						{
							return { false, std::move(err) };
						}
					}
					if (asset.contentHash == 0 && !asset.bytes.empty())
					{
						asset.contentHash = WbDocumentStore::ComputeFnv1a64(asset.bytes.data(), asset.bytes.size());
					}
					doc.assets.push_back(std::move(asset));
				}
			}

			// Normalize activePageIndex and nextId via WbDocumentStore.
			WbDocumentStore store(std::move(doc));
			outDoc = store.Document();
			return { true, {} };
		}
		catch (...)
		{
			return { false, "Unexpected error while parsing document" };
		}
	}

	WbSerializeResult SaveToFile(const WbDocument& doc, const std::filesystem::path& path, bool pretty)
	{
		try
		{
			std::string json;
			if (const auto res = SaveToJsonString(doc, json, pretty); !res.ok)
			{
				return res;
			}
			std::error_code ec;
			if (path.has_parent_path())
			{
				std::filesystem::create_directories(path.parent_path(), ec);
			}
			std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
			if (!ofs.is_open())
			{
				return { false, "Failed to open output file for writing" };
			}
			ofs.write(json.data(), static_cast<std::streamsize>(json.size()));
			if (!ofs.good())
			{
				return { false, "Failed while writing document to file" };
			}
			return { true, {} };
		}
		catch (...)
		{
			return { false, "Unexpected error while saving file" };
		}
	}

	WbSerializeResult LoadFromFile(const std::filesystem::path& path, WbDocument& outDoc)
	{
		try
		{
			std::ifstream ifs(path, std::ios::binary | std::ios::ate);
			if (!ifs.is_open())
			{
				return { false, "Failed to open input file for reading" };
			}
			const std::streampos endPos = ifs.tellg();
			if (endPos < 0)
			{
				return { false, "Failed to determine input file size" };
			}
			const std::size_t fileSize = static_cast<std::size_t>(endPos);
			ifs.seekg(0, std::ios::beg);
			std::string data;
			data.resize(fileSize);
			if (fileSize > 0)
			{
				ifs.read(data.data(), static_cast<std::streamsize>(fileSize));
				if (!ifs.good())
				{
					return { false, "Failed while reading input file" };
				}
			}
			return LoadFromJsonString(data, outDoc);
		}
		catch (...)
		{
			return { false, "Unexpected error while loading file" };
		}
	}

	WbSerializeResult SaveToFileUtf8(const WbDocument& doc, std::string_view utf8Path, bool pretty)
	{
		return SaveToFile(doc, Utf8ToPath(utf8Path), pretty);
	}

	WbSerializeResult LoadFromFileUtf8(std::string_view utf8Path, WbDocument& outDoc)
	{
		return LoadFromFile(Utf8ToPath(utf8Path), outDoc);
	}
}

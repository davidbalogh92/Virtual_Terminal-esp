// VT szöveg- és számkezelő segédfüggvények (lásd vt_text.hpp)
#include "vt_text.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace vt_text
{
	namespace
	{
		// ISO 8859-2, 0xA0..0xFF
		constexpr std::uint16_t ISO8859_2_HIGH[96] = {
		  0x00A0, 0x0104, 0x02D8, 0x0141, 0x00A4, 0x013D, 0x015A, 0x00A7, 0x00A8, 0x0160, 0x015E, 0x0164,
		  0x0179, 0x00AD, 0x017D, 0x017B, 0x00B0, 0x0105, 0x02DB, 0x0142, 0x00B4, 0x013E, 0x015B, 0x02C7,
		  0x00B8, 0x0161, 0x015F, 0x0165, 0x017A, 0x02DD, 0x017E, 0x017C, 0x0154, 0x00C1, 0x00C2, 0x0102,
		  0x00C4, 0x0139, 0x0106, 0x00C7, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x011A, 0x00CD, 0x00CE, 0x010E,
		  0x0110, 0x0143, 0x0147, 0x00D3, 0x00D4, 0x0150, 0x00D6, 0x00D7, 0x0158, 0x016E, 0x00DA, 0x0170,
		  0x00DC, 0x00DD, 0x0162, 0x00DF, 0x0155, 0x00E1, 0x00E2, 0x0103, 0x00E4, 0x013A, 0x0107, 0x00E7,
		  0x010D, 0x00E9, 0x0119, 0x00EB, 0x011B, 0x00ED, 0x00EE, 0x010F, 0x0111, 0x0144, 0x0148, 0x00F3,
		  0x00F4, 0x0151, 0x00F6, 0x00F7, 0x0159, 0x016F, 0x00FA, 0x0171, 0x00FC, 0x00FD, 0x0163, 0x02D9,
		};

		// ISO 8859-15, 0xA0..0xFF
		constexpr std::uint16_t ISO8859_15_HIGH[96] = {
		  0x00A0, 0x00A1, 0x00A2, 0x00A3, 0x20AC, 0x00A5, 0x0160, 0x00A7, 0x0161, 0x00A9, 0x00AA, 0x00AB,
		  0x00AC, 0x00AD, 0x00AE, 0x00AF, 0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x017D, 0x00B5, 0x00B6, 0x00B7,
		  0x017E, 0x00B9, 0x00BA, 0x00BB, 0x0152, 0x0153, 0x0178, 0x00BF, 0x00C0, 0x00C1, 0x00C2, 0x00C3,
		  0x00C4, 0x00C5, 0x00C6, 0x00C7, 0x00C8, 0x00C9, 0x00CA, 0x00CB, 0x00CC, 0x00CD, 0x00CE, 0x00CF,
		  0x00D0, 0x00D1, 0x00D2, 0x00D3, 0x00D4, 0x00D5, 0x00D6, 0x00D7, 0x00D8, 0x00D9, 0x00DA, 0x00DB,
		  0x00DC, 0x00DD, 0x00DE, 0x00DF, 0x00E0, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x00E7,
		  0x00E8, 0x00E9, 0x00EA, 0x00EB, 0x00EC, 0x00ED, 0x00EE, 0x00EF, 0x00F0, 0x00F1, 0x00F2, 0x00F3,
		  0x00F4, 0x00F5, 0x00F6, 0x00F7, 0x00F8, 0x00F9, 0x00FA, 0x00FB, 0x00FC, 0x00FD, 0x00FE, 0x00FF,
		};

		// ISO 8859-4, 0xA0..0xFF
		constexpr std::uint16_t ISO8859_4_HIGH[96] = {
		  0x00A0, 0x0104, 0x0138, 0x0156, 0x00A4, 0x0128, 0x013B, 0x00A7, 0x00A8, 0x0160, 0x0112, 0x0122,
		  0x0166, 0x00AD, 0x017D, 0x00AF, 0x00B0, 0x0105, 0x02DB, 0x0157, 0x00B4, 0x0129, 0x013C, 0x02C7,
		  0x00B8, 0x0161, 0x0113, 0x0123, 0x0167, 0x014A, 0x017E, 0x014B, 0x0100, 0x00C1, 0x00C2, 0x00C3,
		  0x00C4, 0x00C5, 0x00C6, 0x012E, 0x010C, 0x00C9, 0x0118, 0x00CB, 0x0116, 0x00CD, 0x00CE, 0x012A,
		  0x0110, 0x0145, 0x014C, 0x0136, 0x00D4, 0x00D5, 0x00D6, 0x00D7, 0x00D8, 0x0172, 0x00DA, 0x00DB,
		  0x00DC, 0x0168, 0x016A, 0x00DF, 0x0101, 0x00E1, 0x00E2, 0x00E3, 0x00E4, 0x00E5, 0x00E6, 0x012F,
		  0x010D, 0x00E9, 0x0119, 0x00EB, 0x0117, 0x00ED, 0x00EE, 0x012B, 0x0111, 0x0146, 0x014D, 0x0137,
		  0x00F4, 0x00F5, 0x00F6, 0x00F7, 0x00F8, 0x0173, 0x00FA, 0x00FB, 0x00FC, 0x0169, 0x016B, 0x02D9,
		};

		// ISO 8859-5, 0xA0..0xFF
		constexpr std::uint16_t ISO8859_5_HIGH[96] = {
		  0x00A0, 0x0401, 0x0402, 0x0403, 0x0404, 0x0405, 0x0406, 0x0407, 0x0408, 0x0409, 0x040A, 0x040B,
		  0x040C, 0x00AD, 0x040E, 0x040F, 0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
		  0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F, 0x0420, 0x0421, 0x0422, 0x0423,
		  0x0424, 0x0425, 0x0426, 0x0427, 0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
		  0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437, 0x0438, 0x0439, 0x043A, 0x043B,
		  0x043C, 0x043D, 0x043E, 0x043F, 0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
		  0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F, 0x2116, 0x0451, 0x0452, 0x0453,
		  0x0454, 0x0455, 0x0456, 0x0457, 0x0458, 0x0459, 0x045A, 0x045B, 0x045C, 0x00A7, 0x045E, 0x045F,
		};

		// ISO 8859-7, 0xA0..0xFF
		constexpr std::uint16_t ISO8859_7_HIGH[96] = {
		  0x00A0, 0x2018, 0x2019, 0x00A3, 0x20AC, 0x20AF, 0x00A6, 0x00A7, 0x00A8, 0x00A9, 0x037A, 0x00AB,
		  0x00AC, 0x00AD, 0xFFFD, 0x2015, 0x00B0, 0x00B1, 0x00B2, 0x00B3, 0x0384, 0x0385, 0x0386, 0x00B7,
		  0x0388, 0x0389, 0x038A, 0x00BB, 0x038C, 0x00BD, 0x038E, 0x038F, 0x0390, 0x0391, 0x0392, 0x0393,
		  0x0394, 0x0395, 0x0396, 0x0397, 0x0398, 0x0399, 0x039A, 0x039B, 0x039C, 0x039D, 0x039E, 0x039F,
		  0x03A0, 0x03A1, 0xFFFD, 0x03A3, 0x03A4, 0x03A5, 0x03A6, 0x03A7, 0x03A8, 0x03A9, 0x03AA, 0x03AB,
		  0x03AC, 0x03AD, 0x03AE, 0x03AF, 0x03B0, 0x03B1, 0x03B2, 0x03B3, 0x03B4, 0x03B5, 0x03B6, 0x03B7,
		  0x03B8, 0x03B9, 0x03BA, 0x03BB, 0x03BC, 0x03BD, 0x03BE, 0x03BF, 0x03C0, 0x03C1, 0x03C2, 0x03C3,
		  0x03C4, 0x03C5, 0x03C6, 0x03C7, 0x03C8, 0x03C9, 0x03CA, 0x03CB, 0x03CC, 0x03CD, 0x03CE, 0xFFFD,
		};

		/// Font Type → a 0xA0..0xFF tartomány táblája, vagy nullptr ha Latin-1 (közvetlen leképezés)
		const std::uint16_t *high_table_for(std::uint8_t fontType)
		{
			switch (fontType)
			{
				case 1:
					return ISO8859_15_HIGH;
				case 2:
					return ISO8859_2_HIGH;
				case 4:
					return ISO8859_4_HIGH;
				case 5:
					return ISO8859_5_HIGH;
				case 7:
					return ISO8859_7_HIGH;
				default:
					return nullptr; // 0 = ISO 8859-1, ismeretlen típusnál is ezt használjuk
			}
		}

		std::uint32_t byte_to_code_point(std::uint8_t value, std::uint8_t fontType)
		{
			if (value < 0xA0)
			{
				return value;
			}
			const std::uint16_t *table = high_table_for(fontType);
			return (nullptr == table) ? value : table[value - 0xA0];
		}

		/// UTF-8 dekódolás; érvénytelen bájtnál U+FFFD
		std::vector<std::uint32_t> decode_utf8(const std::string &utf8)
		{
			std::vector<std::uint32_t> result;
			std::size_t i = 0;
			while (i < utf8.size())
			{
				const auto c = static_cast<std::uint8_t>(utf8[i]);
				std::uint32_t cp = 0xFFFD;
				std::size_t extra = 0;

				if (c < 0x80)
				{
					cp = c;
				}
				else if ((c & 0xE0) == 0xC0)
				{
					cp = c & 0x1F;
					extra = 1;
				}
				else if ((c & 0xF0) == 0xE0)
				{
					cp = c & 0x0F;
					extra = 2;
				}
				else if ((c & 0xF8) == 0xF0)
				{
					cp = c & 0x07;
					extra = 3;
				}

				if ((i + extra) >= utf8.size() && extra > 0)
				{
					result.push_back(0xFFFD);
					break;
				}
				bool valid = true;
				for (std::size_t j = 1; j <= extra; j++)
				{
					const auto cc = static_cast<std::uint8_t>(utf8[i + j]);
					if ((cc & 0xC0) != 0x80)
					{
						valid = false;
						break;
					}
					cp = (cp << 6) | (cc & 0x3F);
				}
				result.push_back(valid ? cp : 0xFFFD);
				i += valid ? (extra + 1) : 1;
			}
			return result;
		}
	} // namespace

	void append_utf8(std::string &out, std::uint32_t cp)
	{
		if (cp < 0x80)
		{
			out.push_back(static_cast<char>(cp));
		}
		else if (cp < 0x800)
		{
			out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else if (cp < 0x10000)
		{
			out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
		else if (cp <= 0x10FFFF)
		{
			out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
			out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
		}
	}

	std::string vt_string_to_utf8(const std::string &raw, std::uint8_t fontType)
	{
		std::string out;
		out.reserve(raw.size() + 8);

		// UTF-16LE (VT v4+ "wide string"), BOM: 0xFF 0xFE
		if ((raw.size() >= 2) && (0xFF == static_cast<std::uint8_t>(raw[0])) && (0xFE == static_cast<std::uint8_t>(raw[1])))
		{
			std::vector<std::uint32_t> units;
			for (std::size_t i = 2; (i + 1) < raw.size(); i += 2)
			{
				units.push_back(static_cast<std::uint8_t>(raw[i]) | (static_cast<std::uint32_t>(static_cast<std::uint8_t>(raw[i + 1])) << 8));
			}
			for (std::size_t i = 0; i < units.size(); i++)
			{
				std::uint32_t cp = units[i];
				if ((cp >= 0xD800) && (cp <= 0xDBFF) && ((i + 1) < units.size()) && (units[i + 1] >= 0xDC00) && (units[i + 1] <= 0xDFFF))
				{
					cp = 0x10000 + ((cp - 0xD800) << 10) + (units[i + 1] - 0xDC00);
					i++;
				}
				if ((0x0D == cp) || (0x0A == cp))
				{
					// CR LF / LF CR egy sortörés
					if (((i + 1) < units.size()) && ((units[i + 1] == 0x0D) || (units[i + 1] == 0x0A)) && (units[i + 1] != cp))
					{
						i++;
					}
					out.push_back('\n');
					continue;
				}
				if (0 == cp)
				{
					break;
				}
				append_utf8(out, cp);
			}
			return out;
		}

		for (std::size_t i = 0; i < raw.size(); i++)
		{
			const auto value = static_cast<std::uint8_t>(raw[i]);

			if ((0x0D == value) || (0x0A == value))
			{
				if (((i + 1) < raw.size()))
				{
					const auto next = static_cast<std::uint8_t>(raw[i + 1]);
					if (((0x0D == next) || (0x0A == next)) && (next != value))
					{
						i++;
					}
				}
				out.push_back('\n');
				continue;
			}
			if (0 == value)
			{
				break; // a VT stringek nincsenek lezárva, de ha mégis, ott vége
			}
			append_utf8(out, byte_to_code_point(value, fontType));
		}
		return out;
	}

	std::string utf8_to_vt_string(const std::string &utf8, std::uint8_t fontType)
	{
		std::string out;
		const std::uint16_t *table = high_table_for(fontType);

		for (const auto cp : decode_utf8(utf8))
		{
			if (cp < 0xA0)
			{
				out.push_back((cp < 0x100) ? static_cast<char>(cp) : '?');
				continue;
			}
			if (nullptr == table)
			{
				out.push_back((cp < 0x100) ? static_cast<char>(cp) : '?');
				continue;
			}
			char found = '?';
			for (std::uint32_t b = 0; b < 96; b++)
			{
				if (table[b] == cp)
				{
					found = static_cast<char>(0xA0 + b);
					break;
				}
			}
			out.push_back(found);
		}
		return out;
	}

	double scaled_value(std::uint32_t rawValue, std::int32_t offset, float scale)
	{
		return (static_cast<double>(rawValue) + static_cast<double>(offset)) * static_cast<double>(scale);
	}

	std::string format_number(double value, const NumberFormat &format)
	{
		const unsigned decimals = (format.decimals > 7) ? 7 : format.decimals;
		char buffer[64] = { 0 };

		if (format.exponential)
		{
			std::snprintf(buffer, sizeof(buffer), "%.*e", decimals, value);
		}
		else
		{
			double shown = value;
			const double factor = std::pow(10.0, decimals);

			if (format.truncate)
			{
				shown = std::trunc(value * factor) / factor;
			}
			else
			{
				shown = std::round(value * factor) / factor;
			}

			if (format.zeroAsBlank && (0.0 == shown))
			{
				return "";
			}
			if (0.0 == shown)
			{
				shown = 0.0; // a "-0" elkerülése
			}
			std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, shown);
		}

		std::string text(buffer);

		if (format.leadingZeros && !format.exponential && (format.fieldWidthChars > text.size()))
		{
			const bool negative = (!text.empty()) && ('-' == text[0]);
			const std::size_t padding = format.fieldWidthChars - text.size();
			text.insert(negative ? 1 : 0, padding, '0');
		}

		if ('.' != format.decimalSymbol)
		{
			for (auto &c : text)
			{
				if ('.' == c)
				{
					c = format.decimalSymbol;
				}
			}
		}
		return text;
	}

	std::uint32_t displayed_to_raw(double displayed, std::int32_t offset, float scale, std::uint32_t minRaw, std::uint32_t maxRaw)
	{
		if (0.0f == scale)
		{
			return minRaw;
		}
		double raw = (displayed / static_cast<double>(scale)) - static_cast<double>(offset);
		raw = std::round(raw);

		if (raw < static_cast<double>(minRaw))
		{
			raw = static_cast<double>(minRaw);
		}
		if (raw > static_cast<double>(maxRaw))
		{
			raw = static_cast<double>(maxRaw);
		}
		return static_cast<std::uint32_t>(raw);
	}

	void font_size_pixels(std::uint8_t fontSizeEnum, std::uint16_t &width, std::uint16_t &height)
	{
		static constexpr std::uint16_t SIZES[15][2] = {
			{ 6, 8 }, { 8, 8 }, { 8, 12 }, { 12, 16 }, { 16, 16 }, { 16, 24 }, { 24, 32 }, { 32, 32 }, { 32, 48 }, { 48, 64 }, { 64, 64 }, { 64, 96 }, { 96, 128 }, { 128, 128 }, { 128, 192 }
		};

		if (fontSizeEnum < 15)
		{
			width = SIZES[fontSizeEnum][0];
			height = SIZES[fontSizeEnum][1];
		}
		else
		{
			width = 8;
			height = 12;
		}
	}

	std::string hex_encode(const std::uint8_t *data, std::size_t length)
	{
		static constexpr char DIGITS[] = "0123456789abcdef";
		std::string out;
		out.reserve(length * 2);
		for (std::size_t i = 0; i < length; i++)
		{
			out.push_back(DIGITS[data[i] >> 4]);
			out.push_back(DIGITS[data[i] & 0x0F]);
		}
		return out;
	}

	std::string hex_encode(const std::vector<std::uint8_t> &data)
	{
		return hex_encode(data.data(), data.size());
	}

	bool hex_decode(const std::string &hex, std::vector<std::uint8_t> &out)
	{
		out.clear();
		if (0 != (hex.size() % 2))
		{
			return false;
		}
		auto nibble = [](char c, std::uint8_t &value) {
			if ((c >= '0') && (c <= '9'))
			{
				value = static_cast<std::uint8_t>(c - '0');
				return true;
			}
			if ((c >= 'a') && (c <= 'f'))
			{
				value = static_cast<std::uint8_t>(c - 'a' + 10);
				return true;
			}
			if ((c >= 'A') && (c <= 'F'))
			{
				value = static_cast<std::uint8_t>(c - 'A' + 10);
				return true;
			}
			return false;
		};
		for (std::size_t i = 0; i < hex.size(); i += 2)
		{
			std::uint8_t hi = 0;
			std::uint8_t lo = 0;
			if (!nibble(hex[i], hi) || !nibble(hex[i + 1], lo))
			{
				out.clear();
				return false;
			}
			out.push_back(static_cast<std::uint8_t>((hi << 4) | lo));
		}
		return true;
	}
} // namespace vt_text

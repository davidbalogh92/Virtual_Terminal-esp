// VT szöveg- és számkezelő segédfüggvények.
// Tiszta C++ (nincs LVGL / ESP függés), ezért PC-n unit tesztelhető (test/ mappa).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vt_text
{
	/// ISO 11783-6 font típus (FontAttributes "Font Type" attribútum) szerinti
	/// 8 bites szöveg → UTF-8. A sortöréseket (CR, LF, CR LF, LF CR) '\n'-re alakítja.
	/// Ha a szöveg UTF-16 BOM-mal (0xFF 0xFE) kezdődik, UTF-16LE-ként dekódolja.
	std::string vt_string_to_utf8(const std::string &raw, std::uint8_t fontType);

	/// UTF-8 → a megadott font típusú 8 bites kódolás (operátori bevitelhez).
	/// A nem ábrázolható karakterek helyére '?' kerül.
	std::string utf8_to_vt_string(const std::string &utf8, std::uint8_t fontType);

	/// Egy Unicode kódpont UTF-8 hozzáfűzése
	void append_utf8(std::string &out, std::uint32_t codePoint);

	struct NumberFormat
	{
		std::uint8_t decimals = 0;
		bool exponential = false; ///< "Format" attribútum: 1 = exponenciális
		bool leadingZeros = false;
		bool zeroAsBlank = false;
		bool truncate = false; ///< Csonkolás kerekítés helyett
		std::uint16_t fieldWidthChars = 0; ///< Vezető nullákhoz: hány karakter fér a mezőbe
		char decimalSymbol = '.';
	};

	/// Kijelzett érték kiszámítása: (nyers + eltolás) * skála
	double scaled_value(std::uint32_t rawValue, std::int32_t offset, float scale);

	/// Szám formázása a VT szabályai szerint. Üres stringet ad, ha "nulla üresként" és az érték 0.
	std::string format_number(double value, const NumberFormat &format);

	/// Operátor által beírt kijelzett érték → nyers érték (kerekítve és a [min,max] tartományba szorítva)
	std::uint32_t displayed_to_raw(double displayed, std::int32_t offset, float scale, std::uint32_t minRaw, std::uint32_t maxRaw);

	/// FontAttributes::FontSize enum (0..14) → karaktercella méret pixelben
	void font_size_pixels(std::uint8_t fontSizeEnum, std::uint16_t &width, std::uint16_t &height);

	/// Bájtok hexa kódolása (verzió címkék fájlnévként tárolásához)
	std::string hex_encode(const std::vector<std::uint8_t> &data);
	std::string hex_encode(const std::uint8_t *data, std::size_t length);

	/// Hexa → bájtok. false, ha érvénytelen.
	bool hex_decode(const std::string &hex, std::vector<std::uint8_t> &out);
} // namespace vt_text

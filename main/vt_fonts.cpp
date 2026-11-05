// Tiny TTF alapú font gyorsítótár (lásd vt_fonts.hpp)
#include "vt_fonts.hpp"

#include "font_data.hpp"
#include "vt_log.hpp"

#include <cmath>
#include <map>
#include <utility>

namespace vt_fonts
{
	namespace
	{
		constexpr const char *TAG = "vt_fonts";

		// DejaVu Sans Mono metrikák (em arányában): karakter szélesség és sormagasság
		constexpr float MONO_ADVANCE_EM = 1233.0f / 2048.0f;
		// A sorméret helyett kissé nagyobb betű: a VT fontok jobban kitöltik a cellát
		constexpr float LINE_HEIGHT_EM = 1.08f;
		constexpr int MIN_EM = 6;
		constexpr int MAX_EM = 200;
		constexpr std::size_t GLYPH_CACHE = 96;

		std::map<std::pair<Face, int>, lv_font_t *> &cache()
		{
			static std::map<std::pair<Face, int>, lv_font_t *> fonts;
			return fonts;
		}

		font_data::Blob blob_for(Face face)
		{
			switch (face)
			{
				case Face::MonoBold:
					return font_data::mono_bold();
				case Face::Sans:
					return font_data::sans();
				case Face::SansBold:
					return font_data::sans_bold();
				case Face::Mono:
				default:
					return font_data::mono();
			}
		}
	} // namespace

	const lv_font_t *get(Face face, int emPixels)
	{
		if (emPixels < MIN_EM)
		{
			emPixels = MIN_EM;
		}
		if (emPixels > MAX_EM)
		{
			emPixels = MAX_EM;
		}
		const auto key = std::make_pair(face, emPixels);
		auto &fonts = cache();
		auto found = fonts.find(key);
		if (found != fonts.end())
		{
			return found->second;
		}

		const auto blob = blob_for(face);
		lv_font_t *font = nullptr;
		if ((nullptr != blob.data) && (blob.size > 0))
		{
			font = lv_tiny_ttf_create_data_ex(blob.data, blob.size, emPixels, LV_FONT_KERNING_NONE, GLYPH_CACHE);
		}
		if (nullptr == font)
		{
			VT_LOGE(TAG, "Font létrehozása sikertelen (%d px), beépített font lesz", emPixels);
			return LV_FONT_DEFAULT;
		}
		// A DejaVu-ban nincsenek LVGL szimbólumok (nyilak, fogaskerék...): ezeket a beépített font adja
		font->fallback = &lv_font_montserrat_20;
		fonts[key] = font;
		return font;
	}

	const lv_font_t *for_cell(int cellWidth, int cellHeight, bool bold, bool proportional, int &letterSpacing)
	{
		letterSpacing = 0;
		if (cellHeight < 1)
		{
			cellHeight = 1;
		}

		if (proportional)
		{
			const int em = static_cast<int>(std::floor(static_cast<float>(cellHeight) / LINE_HEIGHT_EM));
			return get(bold ? Face::SansBold : Face::Sans, em);
		}

		// Fix szélességű: a magasság és a szélesség közül a szűkebb határozza meg
		const float byHeight = static_cast<float>(cellHeight) / LINE_HEIGHT_EM;
		const float byWidth = static_cast<float>(cellWidth) / MONO_ADVANCE_EM;
		int em = static_cast<int>(std::floor(std::min(byHeight, byWidth)));
		if (em < MIN_EM)
		{
			em = MIN_EM;
		}
		const int advance = static_cast<int>(std::lround(MONO_ADVANCE_EM * static_cast<float>(em)));
		letterSpacing = (cellWidth > advance) ? (cellWidth - advance) : 0;
		return get(bold ? Face::MonoBold : Face::Mono, em);
	}

	const lv_font_t *ui(int emPixels, bool bold)
	{
		return get(bold ? Face::SansBold : Face::Sans, emPixels);
	}
} // namespace vt_fonts

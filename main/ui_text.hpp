// A terminál saját felületének nyelve (a gépek felülete ettől független: azt a gép küldi,
// a VT által jelentett nyelv szerint). tr("magyar", "English") – a szöveg a helyén marad.
// Induláskor egyszer állítjuk be (a menü nyelvének váltása újraindítással érvényes).
#pragma once

namespace ui_text
{
	inline bool english = false;

	inline const char *tr(const char *hungarian, const char *englishText)
	{
		return english ? englishText : hungarian;
	}
} // namespace ui_text

using ui_text::tr;

// ISOBUS (CAN) indítása és a feldolgozó task
#pragma once

#include "app_settings.hpp"

#include <cstdint>

class EspVtServer;
class VtStorage;

namespace isobus_task
{
	struct Status
	{
		bool canRunning = false;
		bool addressValid = false;
		std::uint8_t address = 0xFE;
		float busloadPercent = 0.0f;
	};

	/// CAN (TWAI, 250 kbit/s) + VT szerver indítása, majd a feldolgozó task elindítása.
	/// A visszaadott szerver a program végéig él.
	EspVtServer *start(VtStorage &storage, const AppSettings &settings);

	Status status();
} // namespace isobus_task

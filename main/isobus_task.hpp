// ISOBUS (CAN) indítása és a feldolgozó task
#pragma once

#include "app_settings.hpp"

#include <cstdint>
#include <string>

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
		std::uint32_t framesReceived = 0; ///< Fogadott CAN keretek az indulás óta
		std::uint32_t txErrors = 0; ///< TWAI adási hibaszámláló (128 felett: senki nem nyugtáz)
		std::uint32_t rxErrors = 0; ///< TWAI vételi hibaszámláló
		std::uint32_t busErrors = 0; ///< Buszhibák száma az indulás óta
		std::uint32_t rxLost = 0; ///< Elveszett fogadott keret (a TWAI sor megtelt / vételi túlcsordulás), indulás óta
		std::string diagnosis; ///< Rövid magyar összefoglaló, ha valami nincs rendben (különben üres)
	};

	/// CAN (TWAI, 250 kbit/s) + VT szerver indítása, majd a feldolgozó task elindítása.
	/// A visszaadott szerver a program végéig él.
	EspVtServer *start(VtStorage &storage, const AppSettings &settings);

	Status status();
} // namespace isobus_task

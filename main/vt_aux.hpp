// AUX-N (ISO 11783-6 J. melléklet) segédfüggvények: típus kompatibilitás, a hozzárendelési parancs
// összeállítása, a Preferred Assignment parancs értelmezése és a tárolt hozzárendelések formátuma.
// Csak adatkezelés (nincs CAN, nincs LVGL) – PC-n tesztelhető.
//
// Fogalmak:
//  - beviteli egység (input unit): pl. a joystick; a poolja AuxiliaryInputType2 objektumokat tartalmaz,
//    és 1 mp-enként Maintenance üzenetet küld (modellkód + "kész" jelző).
//  - funkció (auxiliary function): a gép (implement) poolja AuxiliaryFunctionType2 objektumokat tartalmaz.
//  - A VT rendeli a beviteli egység egy gombját a gép egy funkciójához (Auxiliary Assignment Type 2
//    parancs a gépnek); utána a gép közvetlenül a beviteli egység állapotüzeneteit figyeli.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace vt_aux
{
	constexpr std::uint8_t FUNCTION_TYPE_REMOVE = 0x1F; ///< Hozzárendelés törlése
	constexpr std::uint16_t NULL_ID = 0xFFFF;

	/// Hozzárendelhető-e egy adott típusú bemenet egy adott típusú funkcióhoz
	bool types_compatible(std::uint8_t functionType, std::uint8_t inputType);

	/// A típus rövid magyar neve a kezelőfelülethez
	const char *type_name(std::uint8_t type);

	/// Auxiliary Assignment Type 2 parancs (VT -> gép), 14 adatbájt 16-ra kitöltve
	/// inputObjectId == NULL_ID: a funkció hozzárendelésének törlése
	std::array<std::uint8_t, 16> assignment_command(std::uint64_t inputUnitName,
	                                                bool storeAsPreferred,
	                                                std::uint8_t functionType,
	                                                std::uint16_t inputObjectId,
	                                                std::uint16_t functionObjectId);

	/// Egy beviteli egység a Preferred Assignment parancsból
	struct PreferredDevice
	{
		std::uint64_t name = 0;
		std::uint16_t modelCode = 0;
		std::vector<std::pair<std::uint16_t, std::uint16_t>> functionToInput; ///< (funkció, bemenet) párok
	};

	/// Preferred Assignment parancs (gép -> VT) értelmezése. false, ha hibás / csonka.
	bool parse_preferred_assignment(const std::uint8_t *data, std::size_t length, std::vector<PreferredDevice> &devices);

	/// A VT által tárolt (a kezelő által választott) hozzárendelés
	struct Assignment
	{
		std::uint64_t implementName = 0; ///< A gép NAME-je
		std::uint16_t functionObjectId = NULL_ID;
		std::uint64_t inputUnitName = 0; ///< A beviteli egység NAME-je
		std::uint16_t inputModelCode = 0;
		std::uint16_t inputObjectId = NULL_ID; ///< NULL_ID: a kezelő kifejezetten törölte

		bool operator==(const Assignment &other) const
		{
			return (implementName == other.implementName) && (functionObjectId == other.functionObjectId) &&
			  (inputUnitName == other.inputUnitName) && (inputModelCode == other.inputModelCode) && (inputObjectId == other.inputObjectId);
		}
	};

	std::vector<std::uint8_t> serialize(const std::vector<Assignment> &assignments);
	bool deserialize(const std::vector<std::uint8_t> &data, std::vector<Assignment> &assignments);
} // namespace vt_aux

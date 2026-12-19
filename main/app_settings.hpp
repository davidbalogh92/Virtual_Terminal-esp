// Tartós terminál beállítások (NVS-ben tárolva).
#pragma once

#include <cstdint>
#include <string>

enum class WifiMode : std::uint8_t
{
	Off = 0,
	AccessPoint = 1, ///< A terminál saját Wi-Fi hálózatot nyit (alapértelmezés)
	Station = 2 ///< A terminál egy meglévő hálózatra csatlakozik (pl. telefon hotspot)
};

struct AppSettings
{
	std::uint8_t brightnessPercent = 80;
	std::uint8_t vtVersion = 4; ///< A jelentett VT verzió (3..6)
	std::uint8_t vtFunctionInstance = 0; ///< 0 = elsődleges VT ("VT1")
	std::string language = "hu"; ///< ISO 639 nyelvkód, amit a terminál a gépeknek küld
	std::string country = "HU";
	WifiMode wifiMode = WifiMode::AccessPoint;
	std::string apPassword = "12345678";
	std::string staSsid;
	std::string staPassword;
	bool dumpReceivedPools = true; ///< Minden feltöltött poolt elment hibakereséshez (/vt/dump)
	bool showSplash = true; ///< „HOME MADE VT” indulóképernyő
	std::uint8_t audioVolume = 70; ///< A hangjelzés hangereje (0..100)
	bool sdLog = true; ///< Napló mentése SD-kártyára
	bool sdCanTrace = false; ///< CAN forgalom mentése SD-kártyára (hibakereséshez)
	/// CAN bitidőzítés: 0 = ISOBUS (87,5% mintavétel, SJW 1), 1 = ISOBUS tűrőbb (87,5%, SJW 2),
	/// 2 = ESP-IDF alapértelmezés (a 0.2.0 előtti viselkedés)
	std::uint8_t canTiming = 0;
	/// Álló, két gépes elrendezés (csak ahol a lap támogatja, pl. Guition JC8012); újraindítás után érvényes
	bool portraitLayout = false;
	std::uint8_t uiLanguage = 0; ///< A terminál saját menüjének nyelve: 0 = magyar, 1 = angol
	/// Álló módban a felső helyre kerülő gép NAME-je (0 = nincs kiválasztva)
	std::uint64_t topWorkingSetName = 0;
};

/// A globális beállítás példány
AppSettings &app_settings();

/// Betöltés NVS-ből (hiányzó kulcsoknál az alapértékek maradnak)
void app_settings_load();

/// Mentés NVS-be
void app_settings_save();

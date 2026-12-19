// Beállítások mentése/betöltése NVS-ben (lásd app_settings.hpp)
#include "app_settings.hpp"

#include "nvs.h"
#include "nvs_flash.h"
#include "vt_log.hpp"

namespace
{
	constexpr const char *TAG = "settings";
	constexpr const char *NAMESPACE = "vtcfg";

	std::string read_string(nvs_handle_t handle, const char *key, const std::string &fallback)
	{
		size_t length = 0;
		if ((ESP_OK != nvs_get_str(handle, key, nullptr, &length)) || (0 == length))
		{
			return fallback;
		}
		std::string value(length, '\0');
		if (ESP_OK != nvs_get_str(handle, key, &value[0], &length))
		{
			return fallback;
		}
		value.resize(length - 1); // lezáró nulla
		return value;
	}

	std::uint8_t read_u8(nvs_handle_t handle, const char *key, std::uint8_t fallback)
	{
		std::uint8_t value = fallback;
		nvs_get_u8(handle, key, &value);
		return value;
	}
} // namespace

AppSettings &app_settings()
{
	static AppSettings settings;
	return settings;
}

void app_settings_load()
{
	auto &s = app_settings();
	nvs_handle_t handle;
	if (ESP_OK != nvs_open(NAMESPACE, NVS_READONLY, &handle))
	{
		VT_LOGI(TAG, "Nincs mentett beállítás, alapértékek");
		return;
	}
	s.brightnessPercent = read_u8(handle, "bright", s.brightnessPercent);
	s.vtVersion = read_u8(handle, "vtver", s.vtVersion);
	s.vtFunctionInstance = read_u8(handle, "vtinst", s.vtFunctionInstance);
	s.language = read_string(handle, "lang", s.language);
	s.country = read_string(handle, "country", s.country);
	s.wifiMode = static_cast<WifiMode>(read_u8(handle, "wifimode", static_cast<std::uint8_t>(s.wifiMode)));
	s.apPassword = read_string(handle, "appass", s.apPassword);
	s.staSsid = read_string(handle, "stassid", s.staSsid);
	s.staPassword = read_string(handle, "stapass", s.staPassword);
	s.dumpReceivedPools = (0 != read_u8(handle, "dump", s.dumpReceivedPools ? 1 : 0));
	s.showSplash = (0 != read_u8(handle, "splash", s.showSplash ? 1 : 0));
	s.audioVolume = read_u8(handle, "volume", s.audioVolume);
	s.sdLog = (0 != read_u8(handle, "sdlog", s.sdLog ? 1 : 0));
	s.sdCanTrace = (0 != read_u8(handle, "sdcan", s.sdCanTrace ? 1 : 0));
	s.canTiming = read_u8(handle, "cantiming", s.canTiming);
	s.portraitLayout = (0 != read_u8(handle, "portrait", s.portraitLayout ? 1 : 0));
	s.uiLanguage = read_u8(handle, "uilang", s.uiLanguage);
	nvs_get_u64(handle, "topws", &s.topWorkingSetName);
	nvs_close(handle);

	if ((s.vtVersion < 3) || (s.vtVersion > 6))
	{
		s.vtVersion = 4;
	}
	if (s.vtFunctionInstance > 3)
	{
		s.vtFunctionInstance = 0;
	}
	if (s.canTiming > 2)
	{
		s.canTiming = 0;
	}
}

void app_settings_save()
{
	const auto &s = app_settings();
	nvs_handle_t handle;
	if (ESP_OK != nvs_open(NAMESPACE, NVS_READWRITE, &handle))
	{
		VT_LOGE(TAG, "NVS nem nyitható meg írásra");
		return;
	}
	nvs_set_u8(handle, "bright", s.brightnessPercent);
	nvs_set_u8(handle, "vtver", s.vtVersion);
	nvs_set_u8(handle, "vtinst", s.vtFunctionInstance);
	nvs_set_str(handle, "lang", s.language.c_str());
	nvs_set_str(handle, "country", s.country.c_str());
	nvs_set_u8(handle, "wifimode", static_cast<std::uint8_t>(s.wifiMode));
	nvs_set_str(handle, "appass", s.apPassword.c_str());
	nvs_set_str(handle, "stassid", s.staSsid.c_str());
	nvs_set_str(handle, "stapass", s.staPassword.c_str());
	nvs_set_u8(handle, "dump", s.dumpReceivedPools ? 1 : 0);
	nvs_set_u8(handle, "splash", s.showSplash ? 1 : 0);
	nvs_set_u8(handle, "volume", s.audioVolume);
	nvs_set_u8(handle, "sdlog", s.sdLog ? 1 : 0);
	nvs_set_u8(handle, "sdcan", s.sdCanTrace ? 1 : 0);
	nvs_set_u8(handle, "cantiming", s.canTiming);
	nvs_set_u8(handle, "portrait", s.portraitLayout ? 1 : 0);
	nvs_set_u8(handle, "uilang", s.uiLanguage);
	nvs_set_u64(handle, "topws", s.topWorkingSetName);
	nvs_commit(handle);
	nvs_close(handle);
}

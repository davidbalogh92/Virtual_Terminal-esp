// PC-s helyettesítők: beállítások, hálózat és CAN állapot
#include "app_settings.hpp"
#include "isobus_task.hpp"
#include "net.h"

#include <cstring>

AppSettings &app_settings()
{
	static AppSettings settings;
	return settings;
}

void app_settings_load()
{
}

void app_settings_save()
{
}

namespace isobus_task
{
	Status status()
	{
		Status s;
		s.canRunning = true;
		s.addressValid = true;
		s.address = 0x26;
		s.busloadPercent = 12.0f;
		return s;
	}
} // namespace isobus_task

extern "C" void net_get_status(net_status_t *status)
{
	std::memset(status, 0, sizeof(*status));
	status->mode = NET_MODE_AP;
	status->connected = true;
	std::strcpy(status->ssid, "ISOBUS-VT-AB12");
	std::strcpy(status->ip, "192.168.4.1");
	status->ota_progress_percent = -1;
}

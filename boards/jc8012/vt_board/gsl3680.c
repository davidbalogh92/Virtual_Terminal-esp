/* Silead GSL3680 érintésvezérlő meghajtó – lásd gsl3680.h */
#include "gsl3680.h"

#include <string.h>

#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "gsl3680_fw.h"

static const char *TAG = "gsl3680";

#define GSL_ADDRESS 0x40
#define GSL_DATA_REG 0x80
#define GSL_MAX_CONTACTS 10
#define GSL_PACKET_SIZE (4 + 4 * GSL_MAX_CONTACTS)
#define GSL_TIMEOUT_MS 50

/* A JC8012P4A1C gyári paraméterei: a firmware szenzor koordinátákat ad (26 meghajtó x 14 érzékelő
 * csatorna, egyenként 64 egység), a panelhez képest felcserélt tengelyekkel. */
#define RAW_X_RANGE (26 * 64)
#define RAW_Y_RANGE (14 * 64)
#define RAW_X_GAIN 4113
#define RAW_Y_GAIN 4119
#define RAW_Y_OFFSET 2
#define GAIN_DIVISOR 4096

static i2c_master_dev_handle_t s_device;
static int s_reset = -1;
static uint16_t s_width;
static uint16_t s_height;
static bool s_pressed;
static uint16_t s_lastX;
static uint16_t s_lastY;
static uint32_t s_readErrors;

static void delay_ms(uint32_t ms)
{
	vTaskDelay(pdMS_TO_TICKS(ms));
}

static bool write_reg(uint8_t reg, const uint8_t *data, size_t length)
{
	uint8_t buffer[5];
	if (length > 4)
	{
		return false;
	}
	buffer[0] = reg;
	memcpy(&buffer[1], data, length);
	return ESP_OK == i2c_master_transmit(s_device, buffer, length + 1, GSL_TIMEOUT_MS);
}

static bool write8(uint8_t reg, uint8_t value)
{
	return write_reg(reg, &value, 1);
}

static bool read_reg(uint8_t reg, uint8_t *data, size_t length)
{
	return ESP_OK == i2c_master_transmit_receive(s_device, &reg, 1, data, length, GSL_TIMEOUT_MS);
}

static bool reset_registers(void)
{
	static const uint8_t ZERO[4] = { 0, 0, 0, 0 };
	if (!write8(0xe0, 0x88))
	{
		return false;
	}
	delay_ms(10);
	if (!write8(0xe4, 0x04))
	{
		return false;
	}
	delay_ms(10);
	if (!write_reg(0xbc, ZERO, sizeof(ZERO)))
	{
		return false;
	}
	delay_ms(10);
	return true;
}

static bool startup(void)
{
	if (!write8(0xe0, 0x00))
	{
		return false;
	}
	delay_ms(10);
	return true;
}

static bool init_chip(void)
{
	gpio_set_level(s_reset, 0);
	delay_ms(20);
	gpio_set_level(s_reset, 1);
	delay_ms(20);

	if (!write8(0x88, 0x01))
	{
		return false;
	}
	delay_ms(5);
	if (!write8(0xe4, 0x04))
	{
		return false;
	}
	delay_ms(5);
	if (!write8(0xe0, 0x00))
	{
		return false;
	}
	delay_ms(20);
	if (!reset_registers())
	{
		return false;
	}

	const size_t count = sizeof(GSLX680_FW) / sizeof(GSLX680_FW[0]);
	for (size_t i = 0; i < count; i++)
	{
		const uint8_t offset = GSLX680_FW[i].offset;
		const uint32_t value = GSLX680_FW[i].val;
		const uint8_t bytes[4] = { (uint8_t)value, (uint8_t)(value >> 8), (uint8_t)(value >> 16), (uint8_t)(value >> 24) };
		/* A lapválasztás (0xf0) egybájtos írás, mint a gyári betöltőben */
		if (!write_reg(offset, bytes, (0xf0 == offset) ? 1 : 4))
		{
			ESP_LOGE(TAG, "Firmware írási hiba a(z) %u. sornál", (unsigned)i);
			return false;
		}
		if (0 == (i & 0x3ff))
		{
			vTaskDelay(1); /* a watchdog ne jelezzen */
		}
	}
	return startup() && reset_registers() && startup();
}

static bool check_firmware(void)
{
	/* Ha fut a firmware, az állapot 5A 5A 5A 5A; ~300 ms-ig várunk rá */
	uint8_t status[4] = { 0, 0, 0, 0 };
	for (int i = 0; i < 10; i++)
	{
		delay_ms(30);
		if (!read_reg(0xb0, status, sizeof(status)))
		{
			continue;
		}
		if ((0x5a == status[0]) && (0x5a == status[1]) && (0x5a == status[2]) && (0x5a == status[3]))
		{
			return true;
		}
	}
	ESP_LOGW(TAG, "Hibás firmware állapot: %02X %02X %02X %02X", status[0], status[1], status[2], status[3]);
	return false;
}

bool gsl3680_init(i2c_master_bus_handle_t bus, int resetGpio, int intGpio, uint16_t panelWidth, uint16_t panelHeight)
{
	s_reset = resetGpio;
	s_width = panelWidth;
	s_height = panelHeight;

	const gpio_config_t resetConfig = {
		.pin_bit_mask = 1ULL << resetGpio,
		.mode = GPIO_MODE_OUTPUT,
	};
	gpio_config(&resetConfig);
	if (intGpio >= 0)
	{
		const gpio_config_t intConfig = {
			.pin_bit_mask = 1ULL << intGpio,
			.mode = GPIO_MODE_INPUT,
			.pull_up_en = GPIO_PULLUP_ENABLE,
		};
		gpio_config(&intConfig);
	}

	const i2c_device_config_t deviceConfig = {
		.dev_addr_length = I2C_ADDR_BIT_LEN_7,
		.device_address = GSL_ADDRESS,
		.scl_speed_hz = 400000,
	};
	if (ESP_OK != i2c_master_bus_add_device(bus, &deviceConfig, &s_device))
	{
		ESP_LOGE(TAG, "Az I2C eszköz nem adható hozzá");
		return false;
	}

	/* A vezérlő nem mindig indul el elsőre (pl. OTA utáni újraindításkor): néhányszor újra */
	for (int attempt = 1; attempt <= 3; attempt++)
	{
		if (init_chip() && check_firmware())
		{
			ESP_LOGI(TAG, "Érintésvezérlő kész (%u firmware sor)", (unsigned)(sizeof(GSLX680_FW) / sizeof(GSLX680_FW[0])));
			return true;
		}
		ESP_LOGW(TAG, "Indítási kísérlet %d sikertelen", attempt);
		delay_ms(50);
	}
	ESP_LOGE(TAG, "Az érintésvezérlő nem indult el");
	return false;
}

static uint16_t scale(int32_t raw, uint32_t gain, uint32_t rawRange, uint16_t extent)
{
	if (raw < 0)
	{
		raw = 0;
	}
	const uint32_t corrected = ((uint32_t)raw * gain + GAIN_DIVISOR / 2) / GAIN_DIVISOR;
	uint32_t pixel = corrected * extent / rawRange;
	if (pixel >= extent)
	{
		pixel = extent - 1u;
	}
	return (uint16_t)pixel;
}

bool gsl3680_read(uint16_t *x, uint16_t *y)
{
	if (NULL == s_device)
	{
		return false;
	}
	uint8_t packet[GSL_PACKET_SIZE];
	if (!read_reg(GSL_DATA_REG, packet, sizeof(packet)) || (packet[0] > GSL_MAX_CONTACTS))
	{
		if (0 == (s_readErrors++ % 50))
		{
			ESP_LOGW(TAG, "Olvasási hiba (%u eddig)", (unsigned)s_readErrors);
		}
		*x = s_lastX;
		*y = s_lastY;
		return s_pressed;
	}
	s_pressed = false;
	for (uint8_t i = 0; i < packet[0]; i++)
	{
		const uint8_t *p = packet + 4 + 4 * i;
		if (0 != (p[1] & 0xf0))
		{
			continue; /* a felső bitek jelzők, nem koordináta */
		}
		const uint16_t rawY = (uint16_t)(p[0] | ((uint16_t)(p[1] & 0x0f) << 8));
		const uint16_t rawX = (uint16_t)(p[2] | ((uint16_t)(p[3] & 0x0f) << 8));
		s_lastX = scale((int32_t)rawY - RAW_Y_OFFSET, RAW_Y_GAIN, RAW_Y_RANGE, s_width);
		s_lastY = scale(rawX, RAW_X_GAIN, RAW_X_RANGE, s_height);
		s_pressed = true;
		break;
	}
	*x = s_lastX;
	*y = s_lastY;
	return s_pressed;
}

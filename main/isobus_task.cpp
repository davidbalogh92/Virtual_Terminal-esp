// ISOBUS indítás és feldolgozó task (lásd isobus_task.hpp)
#include "isobus_task.hpp"
#include "ui_text.hpp"

#include "vt_log.hpp"
#include "vt_server.hpp"

#include "isobus/hardware_integration/can_hardware_interface.hpp"
#include "isobus/hardware_integration/twai_plugin.hpp"
#include "isobus/isobus/can_NAME.hpp"
#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/isobus/can_stack_logger.hpp"

#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "driver/twai.h"
#include "vt_board.h"
#include <atomic>
#include "sdlog_esp.h"
#include "esp_mac.h"
#include "esp_pthread.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <cstring>
#include <memory>
#include <mutex>

namespace
{
	std::atomic<std::uint32_t> framesReceived{ 0 };
	constexpr const char *TAG = "isobus";

	// Waveshare ESP32-P4-WIFI6-Touch-LCD-7B: a lapon lévő TJA1051 CAN transceiver lábai

	// ISO 11783: a VT előnyben részesített címe 0x26 (VT1), a további VT-ké 0x27...
	constexpr std::uint8_t VT_PREFERRED_ADDRESS = 0x26;

	class EspCanLogger : public isobus::CANStackLogger
	{
	public:
		void sink_CAN_stack_log(LoggingLevel level, const std::string &text) override
		{
			switch (level)
			{
				case LoggingLevel::Debug:
					ESP_LOGD("AgIsoStack", "%s", text.c_str());
					break;
				case LoggingLevel::Info:
					ESP_LOGI("AgIsoStack", "%s", text.c_str());
					break;
				case LoggingLevel::Warning:
					ESP_LOGW("AgIsoStack", "%s", text.c_str());
					break;
				default:
					ESP_LOGE("AgIsoStack", "%s", text.c_str());
					break;
			}
		}
	};

	EspCanLogger canLogger;

	std::atomic<std::uint32_t> lastReceive_ms{ 0 };

	std::uint32_t now_ms()
	{
		return static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
	}

	/// TWAI meghajtó egy kiegészítéssel: ha senki nem nyugtázza az üzeneteinket (egyedül vagyunk a
	/// buszon), egyszeri (single shot) küldésre vált. Különben a TWAI vezérlő a nyugtázatlan keretet
	/// végtelenül, szünet nélkül újraküldi, a busz folyamatosan foglalt, és az utána bekapcsoló gyári
	/// vezérlő (Müller) nem tud elindulni: néma marad. Amint valaki megszólal, visszaáll a normál
	/// (automatikus újraküldéses) mód.
	class EspTwaiPlugin : public isobus::TWAIPlugin
	{
	public:
		using isobus::TWAIPlugin::TWAIPlugin;

		bool write_frame(const isobus::CANMessageFrame &canFrame) override
		{
			twai_message_t message = {};
			message.identifier = canFrame.identifier;
			message.extd = canFrame.isExtendedFrame;
			message.data_length_code = canFrame.dataLength;
			memcpy(message.data, canFrame.data, canFrame.dataLength);
			message.ss = alone() ? 1 : 0;
			return ESP_OK == twai_transmit(&message, 0);
		}

	private:
		bool alone()
		{
			const std::uint32_t now = now_ms();
			if ((now - lastCheck_ms) >= 200u)
			{
				lastCheck_ms = now;
				const bool silent = (now - lastReceive_ms.load()) > 2000u;
				twai_status_info_t status = {};
				if ((ESP_OK == twai_get_status_info(&status)) && (status.tx_error_counter >= 96))
				{
					noAckSeen = true; // nyugtázatlan küldések (ACK hiba) halmozódnak
				}
				if (!silent)
				{
					noAckSeen = false; // valaki megszólalt
				}
				const bool wasAlone = isAlone;
				isAlone = noAckSeen && silent;
				if (isAlone != wasAlone)
				{
					VT_LOGW(TAG, "%s", isAlone ? "CAN: senki nem nyugtáz, egyszeri küldés (a busz szabadon marad a többi eszköznek)" : "CAN: van másik eszköz, normál küldés");
				}
				if (isAlone && !wasAlone)
				{
					// A már adás alatt álló keretet a vezérlő végtelenül újraküldené: leállítás és újraindítás
					// megszakítja (a várakozó keretek is törlődnek, a gépek úgyis ismételnek)
					twai_stop();
					twai_start();
				}
			}
			return isAlone;
		}

		std::uint32_t lastCheck_ms = 0;
		bool isAlone = false;
		bool noAckSeen = false;
	};
	twai_general_config_t twaiGeneral;
	twai_timing_config_t twaiTiming;
	twai_filter_config_t twaiFilter;
	std::shared_ptr<isobus::CANHardwarePlugin> canDriver;
	std::shared_ptr<isobus::InternalControlFunction> vtControlFunction;
	EspVtServer *vtServer = nullptr;
	bool canStarted = false;

	void isobus_loop(void *)
	{
		// Az ebből a taskból indított szálak (pl. az object pool feldolgozó szál) vereme a PSRAM-ba
		// kerüljön, bőven méretezve. A belső RAM kevés (~50 KB szabad), az alap 10 KB-os pthread
		// verem pedig a pool feldolgozásnál túlcsordult (összeomlás a feltöltés végén).
		esp_pthread_cfg_t threadConfig = esp_pthread_get_default_config();
		threadConfig.stack_size = 32 * 1024;
		threadConfig.stack_alloc_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
		threadConfig.thread_name = "vt_parse";
		threadConfig.prio = 4;
		esp_pthread_set_cfg(&threadConfig);

		while (true)
		{
			{
				std::lock_guard<std::recursive_mutex> lock(vtServer->mutex());
				isobus::CANHardwareInterface::update();
				vtServer->tick();
			}
			// CAN busz diagnózis a naplóba 10 mp-enként, ha valami nincs rendben (bekötési hibák felderítéséhez)
			static std::uint32_t lastDiagnosis_ms = 0;
			const std::uint32_t loop_ms = static_cast<std::uint32_t>(esp_timer_get_time() / 1000);
			if ((loop_ms - lastDiagnosis_ms) >= 10000u)
			{
				lastDiagnosis_ms = loop_ms;
				const isobus_task::Status diagnosis = isobus_task::status();
				static std::uint32_t lastBusErrors = 0;
				static std::uint32_t lastFrames = 0;
				static std::uint32_t lastLost = 0;
				// Akkor is naplóz, ha új buszhiba jött, vagy a fogadás még alig indult el (az első percben)
				const bool newErrors = (diagnosis.busErrors != lastBusErrors) || (diagnosis.rxLost != lastLost);
				lastLost = diagnosis.rxLost;
				const bool earlyPhase = (loop_ms < 70000u) && (diagnosis.framesReceived != lastFrames || 0 == diagnosis.framesReceived);
				lastBusErrors = diagnosis.busErrors;
				lastFrames = diagnosis.framesReceived;
				if (!diagnosis.diagnosis.empty() || newErrors || earlyPhase)
				{
					VT_LOGW(TAG, "CAN: %s (fogadott %u, elveszett %u, adási hiba %u, vételi hiba %u, buszhiba %u)", diagnosis.diagnosis.empty() ? "állapot" : diagnosis.diagnosis.c_str(),
					        static_cast<unsigned>(diagnosis.framesReceived), static_cast<unsigned>(diagnosis.rxLost), static_cast<unsigned>(diagnosis.txErrors),
					        static_cast<unsigned>(diagnosis.rxErrors), static_cast<unsigned>(diagnosis.busErrors));
				}
			}
			vTaskDelay(pdMS_TO_TICKS(2));
		}
	}

	std::uint32_t identity_number()
	{
		// Egyedi 21 bites azonosító a MAC címből, hogy két kijelző ne ütközzön
		std::uint8_t mac[6] = { 0 };
		esp_read_mac(mac, ESP_MAC_BASE);
		return ((static_cast<std::uint32_t>(mac[3]) << 16) | (static_cast<std::uint32_t>(mac[4]) << 8) | mac[5]) & 0x1FFFFF;
	}

	isobus::VirtualTerminalBase::VTVersion version_from_setting(std::uint8_t version)
	{
		switch (version)
		{
			case 3:
				return isobus::VirtualTerminalBase::VTVersion::Version3;
			case 5:
				return isobus::VirtualTerminalBase::VTVersion::Version5;
			case 6:
				return isobus::VirtualTerminalBase::VTVersion::Version6;
			case 4:
			default:
				return isobus::VirtualTerminalBase::VTVersion::Version4;
		}
	}
} // namespace

namespace isobus_task
{
	EspVtServer *start(VtStorage &storage, const AppSettings &settings)
	{
		isobus::CANStackLogger::set_can_stack_logger_sink(&canLogger);
		isobus::CANStackLogger::set_log_level(isobus::CANStackLogger::LoggingLevel::Info);

		twaiGeneral = TWAI_GENERAL_CONFIG_DEFAULT(static_cast<gpio_num_t>(vt_board_can_tx_gpio()), static_cast<gpio_num_t>(vt_board_can_rx_gpio()), TWAI_MODE_NORMAL);
		twaiGeneral.rx_queue_len = 256; // a pool feltöltés (ETP) gyors csomagsorozat
		twaiGeneral.tx_queue_len = 64;
		// 250 kbit/s. ISO 11783-2: 16 időkvantum (250 ns), mintavétel 87,5%-nál, SJW 1 – így dolgozik a
		// CANable (candleLight/slcan) is. Az ESP-IDF alapértelmezése 81%-nál mintavételez; egyes gyári
		// vezérlők (Müller) ezzel nem kommunikáltak, ezért beállítható.
		twaiTiming = TWAI_TIMING_CONFIG_250KBITS();
		if (settings.canTiming <= 1)
		{
			twaiTiming.quanta_resolution_hz = 4000000;
			twaiTiming.brp = 0;
			twaiTiming.tseg_1 = 13; // terjedési + 1. fázis szegmens
			twaiTiming.tseg_2 = 2;
			twaiTiming.sjw = (1 == settings.canTiming) ? 2 : 1;
			twaiTiming.triple_sampling = false;
		}
		VT_LOGI(TAG, "CAN időzítés: %s", (0 == settings.canTiming) ? "ISOBUS 87,5%, SJW 1" : ((1 == settings.canTiming) ? "ISOBUS 87,5%, SJW 2" : "ESP-IDF alapértelmezés"));
		twaiFilter = TWAI_FILTER_CONFIG_ACCEPT_ALL();

		// Fogadás: blokkoló (a stack saját fogadó szála), küldés: nem blokkoló
		canDriver = std::make_shared<EspTwaiPlugin>(&twaiGeneral, &twaiTiming, &twaiFilter, 100, 0);
		// Nagy puffer: amíg a kijelző újrarajzol (és tartja a zárat), a beérkező keretek itt várnak
		isobus::CANHardwareInterface::set_number_of_can_channels(1, 1000);
		isobus::CANHardwareInterface::assign_can_channel_frame_handler(0, canDriver);

		// A CAN fogadó szál (AgIsoStack) magas prioritással, az 1-es magon fusson: ha a kijelző
		// rajzolása elveszi előle a processzort, a TWAI sor megtelik és keretek vesznek el
		// (ETP "bad sequence number" megszakítás a pool feltöltés közben).
		esp_pthread_cfg_t receiveConfig = esp_pthread_get_default_config();
		receiveConfig.stack_size = 6144;
		receiveConfig.prio = 18;
		receiveConfig.pin_to_core = 1;
		receiveConfig.thread_name = "can_rx";
		esp_pthread_set_cfg(&receiveConfig);

		// start(false): nincs külön frissítő szál, a frissítést a saját taskunk végzi a közös zár alatt
		canStarted = isobus::CANHardwareInterface::start(false) && canDriver->get_is_valid();
		esp_pthread_cfg_t defaultConfig = esp_pthread_get_default_config();
		esp_pthread_set_cfg(&defaultConfig);
		if (!canStarted)
		{
			VT_LOGE(TAG, "A CAN interfész nem indult el (TWAI)");
		}
		// CAN forgalom az SD-kártyára (ha a beállításokban be van kapcsolva; különben azonnal visszatér)
		isobus::CANHardwareInterface::get_can_frame_received_event_dispatcher().add_listener([](const isobus::CANMessageFrame &frame) {
			framesReceived++;
			lastReceive_ms = now_ms();
			sdlog_can_frame(false, frame.identifier, frame.isExtendedFrame, frame.data, frame.dataLength);
		});
		isobus::CANHardwareInterface::get_can_frame_transmitted_event_dispatcher().add_listener([](const isobus::CANMessageFrame &frame) {
			sdlog_can_frame(true, frame.identifier, frame.isExtendedFrame, frame.data, frame.dataLength);
		});

		isobus::NAME name(0);
		name.set_arbitrary_address_capable(true);
		name.set_industry_group(2); // mezőgazdaság
		name.set_device_class(0);
		name.set_function_code(static_cast<std::uint8_t>(isobus::NAME::Function::VirtualTerminal));
		name.set_function_instance(settings.vtFunctionInstance);
		name.set_identity_number(identity_number());
		name.set_ecu_instance(0);
		name.set_device_class_instance(0);
		name.set_manufacturer_code(1407); // Open-Agriculture (AgIsoStack++ alapértelmezés)

		const std::uint8_t preferredAddress = static_cast<std::uint8_t>(VT_PREFERRED_ADDRESS + settings.vtFunctionInstance);
		// Pool fogadás (ETP): CTS-enként 255 csomag a 16 helyett, így a feltöltés sokkal gyorsabb
		isobus::CANNetworkManager::CANNetwork.get_configuration().set_number_of_packets_per_dpo_message(255);

		vtControlFunction = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(name, 0, preferredAddress);

		EspVtServer::Config config;
		config.version = version_from_setting(settings.vtVersion);
		config.language = settings.language;
		config.country = settings.country;
		config.dumpReceivedPools = settings.dumpReceivedPools;

		vtServer = new EspVtServer(vtControlFunction, storage, config);
		vtServer->start();

		xTaskCreatePinnedToCore(isobus_loop, "isobus", 12288, nullptr, 6, nullptr, 1);
		VT_LOGI(TAG, "ISOBUS elindult, kért cím 0x%02X", preferredAddress);
		return vtServer;
	}

	Status status()
	{
		Status result;
		result.canRunning = canStarted && (nullptr != canDriver) && canDriver->get_is_valid();
		if (nullptr != vtControlFunction)
		{
			result.addressValid = vtControlFunction->get_address_valid();
			result.address = vtControlFunction->get_address();
		}
		result.busloadPercent = isobus::CANNetworkManager::CANNetwork.get_estimated_busload(0);
		result.framesReceived = framesReceived.load();
		twai_status_info_t twai = {};
		if (result.canRunning && (ESP_OK == twai_get_status_info(&twai)))
		{
			result.txErrors = twai.tx_error_counter;
			result.rxErrors = twai.rx_error_counter;
			result.busErrors = twai.bus_error_count;
			result.rxLost = twai.rx_missed_count + twai.rx_overrun_count;
			if (TWAI_STATE_BUS_OFF == twai.state)
			{
				result.diagnosis = tr("BUS OFF: túl sok adási hiba (bekötés?)", "BUS OFF: too many transmit errors (wiring?)");
			}
			else if (twai.tx_error_counter >= 128)
			{
				result.diagnosis = tr("Senki nem nyugtázza az üzeneteket: nincs más eszköz a buszon, vagy CAN_H/CAN_L felcserélve / szakadás", "Nobody acknowledges: no other device on the bus, or CAN_H/CAN_L swapped / open");
			}
			else if ((twai.bus_error_count > 10) && (0 == result.framesReceived))
			{
				result.diagnosis = tr("Buszhibák, nincs fogadott üzenet: CAN_H/CAN_L felcserélve vagy lezárás (120 ohm) hiányzik?", "Bus errors, nothing received: CAN_H/CAN_L swapped or 120 ohm termination missing?");
			}
			else if (twai.bus_error_count > 100)
			{
				result.diagnosis = tr("Sok buszhiba: lezárás (120 ohm) vagy kábelezés?", "Many bus errors: termination (120 ohm) or wiring?");
			}
		}
		if (result.canRunning && result.diagnosis.empty() && (0 == result.framesReceived) && (esp_timer_get_time() > 10000000))
		{
			result.diagnosis = tr("Nem érkezett egyetlen CAN üzenet sem", "No CAN message received at all");
		}
		return result;
	}
} // namespace isobus_task

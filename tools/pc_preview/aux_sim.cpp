// AUX-N szimuláció PC-n, virtuális CAN buszon (egy folyamatban, egy szálon):
//   0. csatorna: a mi VT szerverünk (EspVtServer)
//   1. csatorna: egy gép (AgIsoStack VT kliens AUX funkciókkal)
//   2. csatorna: egy joystick (AgIsoStack VT kliens AUX bemenetekkel)
// Ellenőrzi: a hozzárendelés eljut a géphez, és a joystick gombnyomására a gép funkció eseményt kap.
//
//   aux_sim <gep_pool.iop> <funkcio_id> <joystick_pool.iop> <bemenet_id>
#include "vt_server.hpp"
#include "vt_storage.hpp"

#include "isobus/hardware_integration/can_hardware_interface.hpp"
#include "isobus/hardware_integration/virtual_can_plugin.hpp"
#include "isobus/isobus/can_network_manager.hpp"
#include "isobus/isobus/can_partnered_control_function.hpp"
#include "isobus/isobus/isobus_virtual_terminal_client.hpp"
#include "isobus/isobus/can_stack_logger.hpp"
#include "isobus/utility/iop_file_interface.hpp"
#include "isobus/utility/system_timing.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <thread>

namespace
{
	class StdoutLogger : public isobus::CANStackLogger
	{
	public:
		void sink_CAN_stack_log(CANStackLogger::LoggingLevel level, const std::string &text) override
		{
			if (level >= CANStackLogger::LoggingLevel::Info)
			{
				std::printf("  [AgIsoStack] %s\n", text.c_str());
			}
		}
	};
	StdoutLogger logger;

	int functionEvents = 0;
	std::uint16_t lastValue = 0xFFFF;

	void on_function(const isobus::VirtualTerminalClient::AuxiliaryFunctionEvent &event)
	{
		functionEvents++;
		lastValue = event.value1;
		std::printf("  [GÉP] AUX funkció esemény: funkció %u, bemenet %u, érték %u\n", static_cast<unsigned>(event.function.functionObjectID),
		            static_cast<unsigned>(event.function.inputObjectID), static_cast<unsigned>(event.value1));
	}

	// A gép "kedvenc" hozzárendelése (mintha korábban egy másik terminálon állították volna be):
	// 10020 (analóg) <- 3000 (csúszka)
	std::vector<isobus::VirtualTerminalClient::AssignedAuxiliaryFunction> load_preferred(std::uint64_t, std::uint16_t, void *)
	{
		return { isobus::VirtualTerminalClient::AssignedAuxiliaryFunction(10020, 3000, isobus::VirtualTerminalClient::AuxiliaryTypeTwoFunctionType::AnalogueLatching) };
	}

	void store_preferred(std::uint64_t, std::uint16_t, const std::vector<isobus::VirtualTerminalClient::AssignedAuxiliaryFunction> &, void *)
	{
	}

	isobus::NAME make_name(isobus::NAME::Function function, std::uint32_t identity, std::uint8_t industryGroup)
	{
		isobus::NAME name(0);
		name.set_arbitrary_address_capable(true);
		name.set_industry_group(industryGroup);
		name.set_function_code(static_cast<std::uint8_t>(function));
		name.set_identity_number(identity);
		name.set_manufacturer_code(1407);
		return name;
	}
} // namespace

int main(int argc, char **argv)
{
	if (argc < 5)
	{
		std::printf("Használat: %s <gep_pool.iop> <funkcio_id> <joystick_pool.iop> <bemenet_id>\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	isobus::CANStackLogger::set_can_stack_logger_sink(&logger);
	isobus::CANStackLogger::set_log_level(isobus::CANStackLogger::LoggingLevel::Info);
	auto implementPool = isobus::IOPFileInterface::read_iop_file(argv[1]);
	const auto functionId = static_cast<std::uint16_t>(std::atoi(argv[2]));
	auto joystickPool = isobus::IOPFileInterface::read_iop_file(argv[3]);
	const auto inputId = static_cast<std::uint16_t>(std::atoi(argv[4]));
	if (implementPool.empty() || joystickPool.empty())
	{
		std::printf("A pool nem olvasható\n");
		return 2;
	}

	isobus::CANHardwareInterface::set_number_of_can_channels(3);
	for (std::uint8_t channel = 0; channel < 3; channel++)
	{
		isobus::CANHardwareInterface::assign_can_channel_frame_handler(channel, std::make_shared<isobus::VirtualCANPlugin>());
	}
	isobus::CANHardwareInterface::start(false);

	// VT szerver
	char directory[] = "/tmp/aux_sim_XXXXXX";
	if (nullptr == mkdtemp(directory))
	{
		return 2;
	}
	VtStorage storage(directory);
	auto vtCf = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::VirtualTerminal, 1, 2), 0, 0x26);
	EspVtServer server(vtCf, storage, EspVtServer::Config());
	server.start();

	const isobus::NAMEFilter vtFilter(isobus::NAME::NAMEParameters::FunctionCode, static_cast<std::uint8_t>(isobus::NAME::Function::VirtualTerminal));

	// Gép
	auto implementCf = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::RateControl, 2, 2), 1, 0x80);
	auto implementVt = isobus::CANNetworkManager::CANNetwork.create_partnered_control_function(1, { vtFilter });
	auto implement = std::make_shared<isobus::VirtualTerminalClient>(implementVt, implementCf);
	implement->set_object_pool(0, implementPool.data(), implementPool.size(), isobus::IOPFileInterface::hash_object_pool_to_version(implementPool));
	implement->get_auxiliary_function_event_dispatcher().add_listener(on_function);
	implement->set_auxiliary_assignment_callbacks(load_preferred, store_preferred, nullptr);
	implement->set_auxiliary_functions_enabled(true);
	implement->initialize(false);

	// Joystick
	auto joystickCf = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::SteeringControl, 3, 1), 2, 0x81);
	auto joystickVt = isobus::CANNetworkManager::CANNetwork.create_partnered_control_function(2, { vtFilter });
	auto joystick = std::make_shared<isobus::VirtualTerminalClient>(joystickVt, joystickCf);
	joystick->set_object_pool(0, joystickPool.data(), joystickPool.size(), isobus::IOPFileInterface::hash_object_pool_to_version(joystickPool));
	joystick->set_auxiliary_input_model_identification_code(1);
	joystick->add_auxiliary_input_object_id(inputId);
	joystick->add_auxiliary_input_object_id(3000);
	bool joystickStarted = false;

	auto run_for = [&](std::uint32_t milliseconds) {
		const std::uint32_t start = isobus::SystemTiming::get_timestamp_ms();
		while (!isobus::SystemTiming::time_expired_ms(start, milliseconds))
		{
			{
				std::lock_guard<std::recursive_mutex> lock(server.mutex());
				isobus::CANHardwareInterface::update();
				server.tick();
			}
			{
				// A UI task szerepe: a késleltetett pool mentés kiírása a mutex-en kívül
				VersionWriteQueue::Job job;
				bool have = false;
				{
					std::lock_guard<std::recursive_mutex> lock(server.mutex());
					have = server.take_pending_version(job);
				}
				if (have)
				{
					const bool ok = storage.save_replace(job.clientName, job.label, job.data);
					std::lock_guard<std::recursive_mutex> lock(server.mutex());
					server.finish_pending_version(job, ok);
				}
			}
			implement->update();
			if (!joystickStarted && implement->get_is_connected())
			{
				joystick->initialize(false); // egymás után kapcsolódnak, mint a valóságban is gyakran
				joystickStarted = true;
			}
			if (joystickStarted)
			{
				joystick->update();
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
		}
	};

	std::printf("1. Kapcsolódás és pool feltöltés...\n");
	std::uint32_t waited = 0;
	while (waited < 60000)
	{
		run_for(500);
		waited += 500;
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		if ((2 == server.aux_implements().size() + server.aux_input_units().size()) && implement->get_is_connected() && joystick->get_is_connected())
		{
			break;
		}
	}
	EspVtServer::WorkingSetPtr implementWs;
	EspVtServer::WorkingSetPtr joystickWs;
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		if (!server.aux_implements().empty())
		{
			implementWs = server.aux_implements().front();
		}
		if (!server.aux_input_units().empty())
		{
			joystickWs = server.aux_input_units().front();
		}
	}
	if ((nullptr == implementWs) || (nullptr == joystickWs))
	{
		std::printf("HIBA: a gép vagy a joystick nem kapcsolódott (%u ms)\n", static_cast<unsigned>(waited));
		return 1;
	}
	std::printf("   kész (%u ms)\n", static_cast<unsigned>(waited));
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		for (const auto &f : server.aux_functions(implementWs))
		{
			std::printf("   funkció %u típus %u állapot %d bemenet %u%s\n", static_cast<unsigned>(f.functionId), static_cast<unsigned>(f.type), static_cast<int>(f.state),
			            static_cast<unsigned>(f.inputId), f.fromPreferred ? " (kedvenc)" : "");
		}
		for (const auto &input : server.aux_inputs(joystickWs))
		{
			std::printf("   joystick bemenet %u típus %u\n", static_cast<unsigned>(input.first), static_cast<unsigned>(input.second));
		}
	}
	run_for(2000);

	std::printf("2. Hozzárendelés: funkció %u <- bemenet %u\n", static_cast<unsigned>(functionId), static_cast<unsigned>(inputId));
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		server.aux_assign(implementWs, functionId, joystickWs, inputId);
	}
	run_for(2000);
	{
		std::lock_guard<std::recursive_mutex> lock(server.mutex());
		for (const auto &f : server.aux_functions(implementWs))
		{
			if (f.functionId == functionId)
			{
				std::printf("   állapot: %d (3 = rendben)\n", static_cast<int>(f.state));
			}
		}
	}

	std::printf("3. Gombnyomás a joystickon\n");
	joystick->update_auxiliary_input(inputId, 1, 1);
	run_for(500);
	joystick->update_auxiliary_input(inputId, 0, 2);
	run_for(500);

	std::printf("4. Kedvenc hozzárendelés (10020 <- 3000): csúszka mozgatása\n");
	const int before = functionEvents;
	joystick->update_auxiliary_input(3000, 12345, 0xFFFF);
	run_for(500);
	const bool preferredOk = (functionEvents > before) && (12345 == lastValue);
	std::printf(preferredOk ? "   kedvenc hozzárendelés: OK\n" : "   kedvenc hozzárendelés: HIBA\n");

	const bool ok = (before > 0) && preferredOk;
	std::printf(ok ? "AUX SZIMULÁCIÓ: OK (%d esemény)\n" : "AUX SZIMULÁCIÓ: HIBA – a gép nem kapott eseményt (%d)\n", functionEvents);
	isobus::CANHardwareInterface::stop();
	return ok ? 0 : 1;
}

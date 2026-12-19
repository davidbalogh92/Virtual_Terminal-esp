// Két gép EGYSZERRE tölti fel a poolját a VT-re (virtuális CAN, egy folyamat):
//   upload_sim <pool1.iop> <pool2.iop>
// Ellenőrzi, hogy mindkét feltöltés befejeződik (a párhuzamos ETP munkamenetek nem akadnak össze).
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

	isobus::NAME make_name(isobus::NAME::Function function, std::uint32_t identity)
	{
		isobus::NAME name(0);
		name.set_arbitrary_address_capable(true);
		name.set_industry_group(2);
		name.set_function_code(static_cast<std::uint8_t>(function));
		name.set_identity_number(identity);
		name.set_manufacturer_code(1407);
		return name;
	}
} // namespace

int main(int argc, char **argv)
{
	if (argc < 3)
	{
		std::printf("Használat: %s <pool1.iop> <pool2.iop>\n", argv[0]);
		return 2;
	}
	setvbuf(stdout, nullptr, _IONBF, 0);
	isobus::CANStackLogger::set_can_stack_logger_sink(&logger);
	isobus::CANStackLogger::set_log_level(isobus::CANStackLogger::LoggingLevel::Info);
	auto pool1 = isobus::IOPFileInterface::read_iop_file(argv[1]);
	auto pool2 = isobus::IOPFileInterface::read_iop_file(argv[2]);
	if (pool1.empty() || pool2.empty())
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
	isobus::CANNetworkManager::CANNetwork.get_configuration().set_number_of_packets_per_dpo_message(255); // mint a firmware-ben

	char directory[] = "/tmp/upload_sim_XXXXXX";
	if (nullptr == mkdtemp(directory))
	{
		return 2;
	}
	VtStorage storage(directory);
	auto vtCf = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::VirtualTerminal, 1), 0, 0x26);
	EspVtServer server(vtCf, storage, EspVtServer::Config());
	server.start();

	const isobus::NAMEFilter vtFilter(isobus::NAME::NAMEParameters::FunctionCode, static_cast<std::uint8_t>(isobus::NAME::Function::VirtualTerminal));
	auto cf1 = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::RateControl, 2), 1, 0x80);
	auto vt1 = isobus::CANNetworkManager::CANNetwork.create_partnered_control_function(1, { vtFilter });
	auto client1 = std::make_shared<isobus::VirtualTerminalClient>(vt1, cf1);
	client1->set_object_pool(0, pool1.data(), pool1.size(), "GEP1");
	auto cf2 = isobus::CANNetworkManager::CANNetwork.create_internal_control_function(make_name(isobus::NAME::Function::RateControl, 3), 2, 0x81);
	auto vt2 = isobus::CANNetworkManager::CANNetwork.create_partnered_control_function(2, { vtFilter });
	auto client2 = std::make_shared<isobus::VirtualTerminalClient>(vt2, cf2);
	client2->set_object_pool(0, pool2.data(), pool2.size(), "GEP2");
	client1->initialize(false);
	client2->initialize(false);

	const std::uint32_t start = isobus::SystemTiming::get_timestamp_ms();
	while (!isobus::SystemTiming::time_expired_ms(start, 180000))
	{
		{
			std::lock_guard<std::recursive_mutex> lock(server.mutex());
			isobus::CANHardwareInterface::update();
			server.tick();
		}
		{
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
		client1->update();
		client2->update();
		if (client1->get_is_connected() && client2->get_is_connected())
		{
			std::printf("FELTÖLTÉS SZIMULÁCIÓ: OK (mindkét gép kapcsolódott, %u ms)\n",
			            static_cast<unsigned>(isobus::SystemTiming::get_time_elapsed_ms(start)));
			return 0;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
	std::printf("FELTÖLTÉS SZIMULÁCIÓ: HIBA (gép1 %s, gép2 %s)\n", client1->get_is_connected() ? "kész" : "NEM", client2->get_is_connected() ? "kész" : "NEM");
	return 1;
}

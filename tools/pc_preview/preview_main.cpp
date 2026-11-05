// PC-s előnézet: .iop pool → BMP kép, a kijelző megjelenítő kódjával.
//   vt_preview <pool.iop> <kimenet.bmp> [maszk_id] [--shell | --settings]
//   --shell:    a teljes terminál felület (oldalsáv, gépek, fényerő)
//   --settings: a beállítások oldal
#include "lvgl.h"

#include "ui_shell.hpp"
#include "vt_layout.hpp"
#include "vt_renderer.hpp"
#include "vt_server.hpp"
#include "vt_storage.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

namespace
{
	constexpr int W = vt_layout::SCREEN_W;
	constexpr int H = vt_layout::SCREEN_H;
	std::vector<std::uint8_t> frameBuffer(static_cast<std::size_t>(W) * H * 4);

	void flush(lv_display_t *display, const lv_area_t *, std::uint8_t *)
	{
		lv_display_flush_ready(display);
	}

	bool write_bmp(const char *path)
	{
		std::FILE *file = std::fopen(path, "wb");
		if (nullptr == file)
		{
			return false;
		}
		const std::uint32_t rowSize = W * 3;
		const std::uint32_t dataSize = rowSize * H;
		const std::uint32_t fileSize = 54 + dataSize;
		std::uint8_t header[54] = { 'B', 'M' };
		auto put32 = [&header](int offset, std::uint32_t value) {
			for (int i = 0; i < 4; i++)
			{
				header[offset + i] = static_cast<std::uint8_t>(value >> (8 * i));
			}
		};
		put32(2, fileSize);
		put32(10, 54);
		put32(14, 40);
		put32(18, W);
		put32(22, H);
		header[26] = 1;
		header[28] = 24;
		put32(34, dataSize);
		std::fwrite(header, 1, sizeof(header), file);
		std::vector<std::uint8_t> row(rowSize);
		for (int y = H - 1; y >= 0; y--)
		{
			for (int x = 0; x < W; x++)
			{
				const std::uint8_t *p = &frameBuffer[(static_cast<std::size_t>(y) * W + x) * 4];
				row[x * 3 + 0] = p[0];
				row[x * 3 + 1] = p[1];
				row[x * 3 + 2] = p[2];
			}
			std::fwrite(row.data(), 1, row.size(), file);
		}
		std::fclose(file);
		return true;
	}
} // namespace

int main(int argc, char **argv)
{
	if (argc < 3)
	{
		std::printf("Használat: %s <pool.iop> <kimenet.bmp> [maszk_id] [--shell|--settings]\n", argv[0]);
		return 1;
	}
	bool shellMode = false;
	bool settingsMode = false;
	const char *maskArgument = nullptr;
	for (int i = 3; i < argc; i++)
	{
		const std::string argument = argv[i];
		if ("--shell" == argument)
		{
			shellMode = true;
		}
		else if ("--settings" == argument)
		{
			shellMode = true;
			settingsMode = true;
		}
		else
		{
			maskArgument = argv[i];
		}
	}

	std::ifstream input(argv[1], std::ios::binary);
	std::vector<std::uint8_t> pool((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
	if (pool.empty())
	{
		std::printf("Nem olvasható: %s\n", argv[1]);
		return 1;
	}

	lv_init();
	lv_display_t *display = lv_display_create(W, H);
	lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
	lv_display_set_buffers(display, frameBuffer.data(), nullptr, static_cast<std::uint32_t>(frameBuffer.size()), LV_DISPLAY_RENDER_MODE_DIRECT);
	lv_display_set_flush_cb(display, flush);

	lv_obj_t *screen = lv_screen_active();
	lv_obj_set_style_bg_color(screen, lv_color_make(0x20, 0x20, 0x20), 0);

	auto make_area = [screen](int x, int w, lv_color_t c) {
		lv_obj_t *area = lv_obj_create(screen);
		lv_obj_remove_style_all(area);
		lv_obj_set_pos(area, x, 0);
		lv_obj_set_size(area, w, H);
		lv_obj_set_style_bg_color(area, c, 0);
		lv_obj_set_style_bg_opa(area, LV_OPA_COVER, 0);
		return area;
	};
	lv_obj_t *sidebar = make_area(0, vt_layout::SIDEBAR_W, lv_color_make(0x18, 0x1c, 0x22));
	lv_obj_t *mask = make_area(vt_layout::MASK_X, vt_layout::MASK_SIZE, lv_color_black());
	lv_obj_t *softKeys = make_area(vt_layout::SOFTKEY_X, vt_layout::SOFTKEY_W, lv_color_make(0x30, 0x30, 0x30));

	VtStorage storage("/tmp/vt_preview_store");
	EspVtServer::Config config;
	EspVtServer server(nullptr, storage, config);

	auto workingSet = std::make_shared<isobus::VirtualTerminalServerManagedWorkingSet>(nullptr);
	workingSet->add_iop_raw_data(pool);
	workingSet->start_parsing_thread();
	while (isobus::VirtualTerminalServerManagedWorkingSet::ObjectPoolProcessingThreadState::Running == workingSet->get_object_pool_processing_state())
	{
		std::this_thread::sleep_for(std::chrono::milliseconds(5));
	}
	const auto result = workingSet->get_object_pool_processing_state();
	workingSet->join_parsing_thread();
	if (isobus::VirtualTerminalServerManagedWorkingSet::ObjectPoolProcessingThreadState::Success != result)
	{
		std::printf("A pool feldolgozása sikertelen. Hibás objektum: %u\n", static_cast<unsigned>(workingSet->get_object_pool_faulting_object_id()));
		return 2;
	}
	std::printf("Objektumok száma: %u\n", static_cast<unsigned>(workingSet->get_object_tree().size()));

	auto workingSetObject = std::static_pointer_cast<isobus::WorkingSet>(workingSet->get_working_set_object());
	if (nullptr == workingSetObject)
	{
		std::printf("Nincs Working Set objektum a poolban\n");
		return 2;
	}
	if (nullptr != maskArgument)
	{
		workingSetObject->set_active_mask(static_cast<std::uint16_t>(std::strtoul(maskArgument, nullptr, 0)));
	}
	std::printf("Aktív maszk: %u\n", static_cast<unsigned>(workingSetObject->get_active_mask()));

	server.show_offline(workingSet);

	if (shellMode)
	{
		lv_obj_clean(screen);
		VtRenderer shellRenderer(server);
		UiShell shell(server, shellRenderer);
		shell.create();
		if (settingsMode)
		{
			shell.show_settings(true);
		}
		for (int i = 0; i < 60; i++)
		{
			lv_tick_inc(50);
			lv_timer_handler();
		}
		lv_refr_now(display);
		std::printf("Nem támogatott (helykitöltős) objektumok: %u\n", static_cast<unsigned>(shellRenderer.unsupported_count()));
		const bool ok = write_bmp(argv[2]);
		std::printf(ok ? "Kész: %s\n" : "Nem írható: %s\n", argv[2]);
		return ok ? 0 : 1;
	}

	VtRenderer renderer(server);
	renderer.set_areas(mask, softKeys);
	renderer.rebuild();

	lv_obj_t *icon = lv_obj_create(sidebar);
	lv_obj_remove_style_all(icon);
	lv_obj_set_pos(icon, 8, 80);
	lv_obj_set_size(icon, 96, 96);
	renderer.render_working_set_icon(icon, workingSet, 88);

	lv_refr_now(display);
	std::printf("Nem támogatott (helykitöltős) objektumok: %u\n", static_cast<unsigned>(renderer.unsupported_count()));

	if (!write_bmp(argv[2]))
	{
		std::printf("Nem írható: %s\n", argv[2]);
		return 1;
	}
	std::printf("Kész: %s\n", argv[2]);
	return 0;
}

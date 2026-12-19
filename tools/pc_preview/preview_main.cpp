// PC-s előnézet: .iop pool → BMP kép, a kijelző megjelenítő kódjával.
//   vt_preview <pool.iop> <kimenet.bmp> [maszk_id] [--shell | --settings]
//   --shell:    a teljes terminál felület (oldalsáv, gépek, fényerő)
//   --settings: a beállítások oldal
//   --aux:      a joystick (AUX-N) hozzárendelés képernyő
//   --incremental-test: a részleges frissítés ellenőrzése (értékek módosítása után a részleges
//                       és a teljes újraépítés képe pixelre azonos-e)
#include "lvgl.h"

#include "ui_shell.hpp"
#include "ui_text.hpp"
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
	int W = 0;
	int H = 0;
	std::vector<std::uint8_t> frameBuffer;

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
	std::uint32_t now_ms()
	{
		return static_cast<std::uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
	}

	/// Értékek módosítása a poolban (mintha a gép küldte volna)
	void mutate(const std::shared_ptr<isobus::VirtualTerminalServerManagedWorkingSet> &workingSet, int round)
	{
		int counter = 0;
		for (const auto &entry : workingSet->get_object_tree())
		{
			const auto &object = entry.second;
			counter++;
			switch (object->get_object_type())
			{
				case isobus::VirtualTerminalObjectType::NumberVariable:
				{
					auto v = std::static_pointer_cast<isobus::NumberVariable>(object);
					v->set_value(v->get_value() + 7u * static_cast<std::uint32_t>(round));
				}
				break;
				case isobus::VirtualTerminalObjectType::OutputNumber:
				case isobus::VirtualTerminalObjectType::InputNumber:
				{
					auto n = std::static_pointer_cast<isobus::NumberVTObject>(object);
					if (0 == (counter % 2))
					{
						n->set_value(n->get_value() + 3u * static_cast<std::uint32_t>(round));
					}
				}
				break;
				case isobus::VirtualTerminalObjectType::OutputLinearBarGraph:
				{
					auto b = std::static_pointer_cast<isobus::OutputLinearBarGraph>(object);
					b->set_value(static_cast<std::uint16_t>((b->get_min_value() + b->get_max_value()) / (1 + round)));
				}
				break;
				case isobus::VirtualTerminalObjectType::Container:
				{
					if (0 == (counter % 3))
					{
						auto c = std::static_pointer_cast<isobus::Container>(object);
						c->set_hidden(!c->get_hidden());
					}
				}
				break;
				case isobus::VirtualTerminalObjectType::OutputString:
				{
					if (0 == (counter % 4))
					{
						auto t = std::static_pointer_cast<isobus::StringVTObject>(object);
						t->set_value("TEST" + std::to_string(round));
					}
				}
				break;
				default:
					break;
			}
		}
	}

	bool run_incremental_test(VtRenderer &renderer, const std::shared_ptr<isobus::VirtualTerminalServerManagedWorkingSet> &workingSet, lv_display_t *display)
	{
		bool ok = true;
		lv_refr_now(display);
		std::uint32_t start = now_ms();
		renderer.rebuild();
		std::printf("Változatlan újraépítés: %u új objektum, %u ms\n", static_cast<unsigned>(renderer.last_created_count()), static_cast<unsigned>(now_ms() - start));
		if (0 != renderer.last_created_count())
		{
			ok = false;
		}
		for (int round = 1; round <= 3; round++)
		{
			mutate(workingSet, round);
			start = now_ms();
			renderer.rebuild();
			const unsigned partialMs = now_ms() - start;
			const unsigned created = renderer.last_created_count();
			lv_refr_now(display);
			const std::vector<std::uint8_t> partial = frameBuffer;

			renderer.clear();
			start = now_ms();
			renderer.rebuild();
			const unsigned fullMs = now_ms() - start;
			const unsigned fullCreated = renderer.last_created_count();
			lv_refr_now(display);
			std::size_t different = 0;
			for (std::size_t i = 0; i < frameBuffer.size(); i += 4)
			{
				if ((frameBuffer[i] != partial[i]) || (frameBuffer[i + 1] != partial[i + 1]) || (frameBuffer[i + 2] != partial[i + 2]))
				{
					different++;
				}
			}
			std::printf("%d. kör: részleges %u új objektum (%u ms), teljes %u (%u ms), eltérő pixelek: %u\n", round, created, partialMs, fullCreated, fullMs, static_cast<unsigned>(different));
			if (0 != different)
			{
				ok = false;
				write_bmp("/tmp/incremental_partial_vs_full.bmp");
			}
		}
		std::printf(ok ? "RÉSZLEGES FRISSÍTÉS: OK\n" : "RÉSZLEGES FRISSÍTÉS: HIBA\n");
		return ok;
	}
} // namespace

int main(int argc, char **argv)
{
	bool incrementalTest = false;
	if (argc < 3)
	{
		std::printf("Használat: %s <pool.iop> <kimenet.bmp> [maszk_id] [--shell|--settings] [--portrait]\n", argv[0]);
		return 1;
	}
	bool shellMode = false;
	bool settingsMode = false;
	int settingsPage = 0;
	bool auxMode = false;
	bool portraitMode = false;
	const char *secondPool = nullptr;
	const char *maskArgument = nullptr;
	for (int i = 3; i < argc; i++)
	{
		const std::string argument = argv[i];
		if (argument == "--incremental-test")
		{
			incrementalTest = true;
			continue;
		}
		if (("--second" == argument) && ((i + 1) < argc))
		{
			secondPool = argv[++i];
			continue;
		}
		if (("--page" == argument) && ((i + 1) < argc))
		{
			settingsPage = std::atoi(argv[++i]);
			continue;
		}
		if ("--english" == argument)
		{
			ui_text::english = true;
			continue;
		}
		if ("--portrait" == argument)
		{
			portraitMode = true;
			continue;
		}
		if ("--shell" == argument)
		{
			shellMode = true;
		}
		else if ("--aux" == argument)
		{
			shellMode = true;
			auxMode = true;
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

	vt_layout::configure(portraitMode);
	W = vt_layout::SCREEN_W;
	H = vt_layout::SCREEN_H;
	frameBuffer.assign(static_cast<std::size_t>(W) * H * 4, 0);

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

	if (nullptr != secondPool)
	{
		// Második gép (álló, két gépes elrendezés kipróbálásához); az első marad aktív
		std::ifstream secondInput(secondPool, std::ios::binary);
		std::vector<std::uint8_t> secondData((std::istreambuf_iterator<char>(secondInput)), std::istreambuf_iterator<char>());
		auto second = std::make_shared<isobus::VirtualTerminalServerManagedWorkingSet>(nullptr);
		second->add_iop_raw_data(secondData);
		second->start_parsing_thread();
		while (isobus::VirtualTerminalServerManagedWorkingSet::ObjectPoolProcessingThreadState::Running == second->get_object_pool_processing_state())
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
		second->join_parsing_thread();
		server.show_offline(second);
	}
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
			shell.select_page(static_cast<std::size_t>(settingsPage));
		}
		UiAux auxScreen(server, shellRenderer);
		if (auxMode)
		{
			shell.show_settings(true);
			auxScreen.open(lv_screen_active(), vt_layout::CONTENT_X, vt_layout::CONTENT_Y, vt_layout::CONTENT_W, vt_layout::CONTENT_H);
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

	if (incrementalTest)
	{
		return run_incremental_test(renderer, workingSet, display) ? 0 : 3;
	}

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

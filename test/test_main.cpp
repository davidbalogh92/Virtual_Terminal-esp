// Egyszerű, függőség nélküli tesztfuttató (CI-ben és PC-n is fut)
#include "vt_aux.hpp"
#include "vt_storage.hpp"
#include "vt_text.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <unistd.h>

namespace
{
	int failures = 0;
	int checks = 0;

	void check(bool condition, const char *expression, const char *file, int line)
	{
		checks++;
		if (!condition)
		{
			failures++;
			std::printf("HIBA %s:%d: %s\n", file, line, expression);
		}
	}

	template<typename A, typename B>
	void check_equal(const A &actual, const B &expected, const char *expression, const char *file, int line)
	{
		checks++;
		if (!(actual == expected))
		{
			failures++;
			std::printf("HIBA %s:%d: %s\n", file, line, expression);
		}
	}
} // namespace

#define CHECK(x) check((x), #x, __FILE__, __LINE__)
#define CHECK_EQ(a, b) check_equal((a), (b), #a " == " #b, __FILE__, __LINE__)

using namespace vt_text;

static void test_charset()
{
	// Latin-1: á (0xE1) és é (0xE9)
	CHECK_EQ(vt_string_to_utf8(std::string("\xE1\xE9"), 0), std::string("\xC3\xA1\xC3\xA9"));
	// Latin-2: ő (0xF5) és ű (0xFB) – Latin-1-ben ezek õ és û lennének
	CHECK_EQ(vt_string_to_utf8(std::string("\xF5\xFB"), 2), std::string("\xC5\x91\xC5\xB1"));
	CHECK_EQ(vt_string_to_utf8(std::string("\xF5"), 0), std::string("\xC3\xB5"));
	// Sortörések: CR LF, LF CR, CR, LF mind egy sortörés
	CHECK_EQ(vt_string_to_utf8("a\r\nb\n\rc\rd\ne", 0), std::string("a\nb\nc\nd\ne"));
	// Két egymás utáni LF két sortörés
	CHECK_EQ(vt_string_to_utf8("a\n\nb", 0), std::string("a\n\nb"));
	// UTF-16LE BOM-mal: "Ő" (U+0150)
	CHECK_EQ(vt_string_to_utf8(std::string("\xFF\xFE\x50\x01", 4), 0), std::string("\xC5\x90"));
	// Üres string
	CHECK_EQ(vt_string_to_utf8("", 0), std::string(""));
	// Visszaalakítás Latin-2-be
	CHECK_EQ(utf8_to_vt_string("\xC5\x91\xC5\xB1", 2), std::string("\xF5\xFB"));
	// Nem ábrázolható karakter → '?'
	CHECK_EQ(utf8_to_vt_string("\xC5\x91", 0), std::string("?"));
	CHECK_EQ(utf8_to_vt_string("abc", 2), std::string("abc"));
}

static void test_number_format()
{
	NumberFormat f;
	f.decimals = 1;
	CHECK_EQ(format_number(12.34, f), std::string("12.3"));
	CHECK_EQ(format_number(12.36, f), std::string("12.4"));
	f.truncate = true;
	CHECK_EQ(format_number(12.39, f), std::string("12.3"));
	f.truncate = false;
	f.decimalSymbol = ',';
	CHECK_EQ(format_number(1.5, f), std::string("1,5"));

	NumberFormat zero;
	zero.zeroAsBlank = true;
	CHECK_EQ(format_number(0.0, zero), std::string(""));
	CHECK_EQ(format_number(0.4, zero), std::string("")); // kerekítve 0
	CHECK_EQ(format_number(0.6, zero), std::string("1"));

	NumberFormat negativeZero;
	negativeZero.decimals = 1;
	CHECK_EQ(format_number(-0.01, negativeZero), std::string("0.0")); // nincs "-0.0"

	NumberFormat leading;
	leading.leadingZeros = true;
	leading.fieldWidthChars = 5;
	CHECK_EQ(format_number(42.0, leading), std::string("00042"));
	CHECK_EQ(format_number(-42.0, leading), std::string("-0042"));
	leading.fieldWidthChars = 2;
	CHECK_EQ(format_number(12345.0, leading), std::string("12345")); // nem vágjuk le

	// (nyers + eltolás) * skála
	CHECK(std::abs(scaled_value(1000, -500, 0.1f) - 50.0) < 1e-6);
}

static void test_displayed_to_raw()
{
	// 0.1 skála, 0 eltolás: 12.3 → 123
	CHECK_EQ(displayed_to_raw(12.3, 0, 0.1f, 0, 1000), 123u);
	// Kerekítés
	CHECK_EQ(displayed_to_raw(12.36, 0, 0.1f, 0, 1000), 124u);
	// Tartományba szorítás
	CHECK_EQ(displayed_to_raw(500.0, 0, 0.1f, 0, 1000), 1000u);
	CHECK_EQ(displayed_to_raw(-5.0, 0, 1.0f, 10, 20), 10u);
	// Eltolással: kijelzett = (nyers - 100) * 1 → nyers = kijelzett + 100
	CHECK_EQ(displayed_to_raw(-50.0, -100, 1.0f, 0, 1000), 50u);
	// Nulla skála nem oszt nullával
	CHECK_EQ(displayed_to_raw(5.0, 0, 0.0f, 7, 9), 7u);
}

static void test_font_sizes()
{
	std::uint16_t w = 0;
	std::uint16_t h = 0;
	font_size_pixels(2, w, h);
	CHECK(8 == w && 12 == h);
	font_size_pixels(14, w, h);
	CHECK(128 == w && 192 == h);
	font_size_pixels(200, w, h); // érvénytelen → 8x12
	CHECK(8 == w && 12 == h);
}

static void test_hex()
{
	const std::vector<std::uint8_t> data = { 0x00, 0x7F, 0xAB, 0xFF };
	CHECK_EQ(hex_encode(data), std::string("007fabff"));
	std::vector<std::uint8_t> decoded;
	CHECK(hex_decode("007fabff", decoded));
	CHECK(decoded == data);
	CHECK(hex_decode("007FABFF", decoded));
	CHECK(!hex_decode("abc", decoded)); // páratlan hossz
	CHECK(!hex_decode("zz", decoded));
	CHECK(decoded.empty());
}

static void test_storage()
{
	char directory[] = "/tmp/vt_test_XXXXXX";
	CHECK(nullptr != mkdtemp(directory));
	VtStorage storage(directory);
	const std::uint64_t name = 0xA00086000C2E0001ull;
	const std::vector<std::uint8_t> label = { 'V', 'E', 'R', '0', '0', '0', '1' };

	CHECK(storage.list_labels(name, 7).empty());
	CHECK(storage.save(name, label, { 1, 2, 3 }));
	CHECK(storage.save(name, label, { 4, 5 })); // hozzáfűz
	const auto loaded = storage.load(name, label);
	CHECK(loaded == std::vector<std::uint8_t>({ 1, 2, 3, 4, 5 }));
	CHECK_EQ(storage.list_labels(name, 7).size(), 1u);
	CHECK(storage.list_labels(name, 32).empty()); // más hosszú címkék külön
	CHECK_EQ(storage.list_all().size(), 1u);
	CHECK(storage.remove(name, label));
	CHECK(storage.load(name, label).empty());
	CHECK(!storage.remove(name, label));

	CHECK(storage.write_dump(name, { { 9, 9 }, { 8 } }));
	CHECK(storage.list_all().empty()); // a dump nem "mentett verzió"
	CHECK(storage.save(name, label, { 1 }));
	CHECK(storage.remove_everything());
	CHECK(storage.list_all().empty());

	// Álló elrendezés: külön pool könyvtár, a fekvő mentései nem látszanak és fordítva
	CHECK(storage.save(name, label, { 7 }));
	CHECK(storage.write_file("aux.bin", { 3 }));
	VtStorage portraitStorage(directory);
	portraitStorage.set_pool_subdirectory("allo");
	CHECK(portraitStorage.list_labels(name, 7).empty());
	CHECK(portraitStorage.list_all().empty());
	CHECK(portraitStorage.save(name, label, { 8, 8 }));
	CHECK(portraitStorage.load(name, label) == std::vector<std::uint8_t>({ 8, 8 }));
	CHECK(storage.load(name, label) == std::vector<std::uint8_t>({ 7 }));
	CHECK_EQ(storage.list_all().size(), 1u); // az "allo" könyvtár nem kliens
	CHECK(portraitStorage.read_file("aux.bin") == std::vector<std::uint8_t>({ 3 })); // AUX közös
	CHECK(portraitStorage.remove_everything());
	CHECK_EQ(storage.list_all().size(), 1u);
}

static void test_version_write_queue()
{
	VersionWriteQueue queue;
	const std::uint64_t name = 0xA00086000C2E0001ull;
	const std::vector<std::uint8_t> label = { 'V', 'E', 'R', '0', '0', '0', '1' };
	const std::vector<std::uint8_t> other = { 'V', 'E', 'R', '0', '0', '0', '2' };
	std::vector<std::uint8_t> data;

	// Store Version: törlés, majd darabok hozzáfűzése → betölthető, listázható, mielőtt kiíródna
	queue.cancel(name, label);
	queue.append(name, label, { 1, 2 });
	queue.append(name, label, { 3 });
	CHECK(queue.find(name, label, data));
	CHECK(data == std::vector<std::uint8_t>({ 1, 2, 3 }));
	CHECK_EQ(queue.labels(name, 7).size(), 1u);
	CHECK(queue.labels(name, 32).empty());
	CHECK(!queue.find(name + 1, label, data));

	// Kiírás: átvétel után is látható, a lezárás után eltűnik
	VersionWriteQueue::Job job;
	CHECK(queue.take(job));
	CHECK(job.data == std::vector<std::uint8_t>({ 1, 2, 3 }));
	CHECK(!queue.take(job)); // nincs több
	CHECK(queue.find(name, label, data));
	CHECK(!queue.finish(job.id));
	CHECK(queue.empty());

	// Kiírás közbeni újabb Store: a régi írás érvénytelen (törölni kell), az új marad
	queue.append(name, label, { 4 });
	CHECK(queue.take(job));
	queue.cancel(name, label);
	CHECK(!queue.find(name, label, data));
	queue.append(name, label, { 5, 6 });
	CHECK(queue.find(name, label, data));
	CHECK(data == std::vector<std::uint8_t>({ 5, 6 }));
	CHECK(queue.finish(job.id)); // törölték közben
	VersionWriteQueue::Job second;
	CHECK(queue.take(second));
	CHECK(second.data == std::vector<std::uint8_t>({ 5, 6 }));
	CHECK(!queue.finish(second.id));

	// Delete All: csak az adott hosszú címkéket
	queue.append(name, label, { 7 });
	queue.append(name, other, { 8 });
	queue.cancel_all(name, 7);
	CHECK(queue.empty());

	// Fájlcsere: a save_replace felülír (nem hozzáfűz), és nem hagy ideiglenes fájlt
	char directory[] = "/tmp/vt_test_XXXXXX";
	CHECK(nullptr != mkdtemp(directory));
	VtStorage storage(directory);
	CHECK(storage.save_replace(name, label, { 1, 2, 3 }));
	CHECK(storage.save_replace(name, label, { 9 }));
	CHECK(storage.load(name, label) == std::vector<std::uint8_t>({ 9 }));
	CHECK_EQ(storage.list_all().size(), 1u);
}

static void test_aux()
{
	using namespace vt_aux;
	// típusok
	CHECK(types_compatible(2, 2));
	CHECK(types_compatible(0, 2));
	CHECK(types_compatible(2, 0));
	CHECK(!types_compatible(2, 3));
	CHECK(!types_compatible(1, 4));
	CHECK(!types_compatible(31, 31));

	// hozzárendelési parancs
	const std::uint64_t name = 0xA00C80000001A5E1ull;
	auto cmd = assignment_command(name, true, 2, 0x1234, 0x5678);
	CHECK_EQ(cmd[0], 0x24);
	CHECK_EQ(cmd[1], 0xE1);
	CHECK_EQ(cmd[8], 0xA0);
	CHECK_EQ(cmd[9], 0x02); // tárolja kedvencként, nyomógomb
	CHECK_EQ(cmd[10], 0x34);
	CHECK_EQ(cmd[11], 0x12);
	CHECK_EQ(cmd[12], 0x78);
	CHECK_EQ(cmd[13], 0x56);
	CHECK_EQ(cmd[14], 0xFF);
	CHECK_EQ(cmd[15], 0xFF);
	cmd = assignment_command(name, false, 2, NULL_ID, 0x5678);
	CHECK_EQ(cmd[9], 0x9F); // törlés, ne tárolja
	CHECK_EQ(cmd[10], 0xFF);
	CHECK_EQ(cmd[11], 0xFF);

	// Preferred Assignment: 2 egység (1 + 2 pár), kitöltve 8 bájt határra
	std::vector<std::uint8_t> pref = { 0x22, 2 };
	for (int i = 0; i < 8; i++)
	{
		pref.push_back(static_cast<std::uint8_t>(name >> (8 * i)));
	}
	pref.insert(pref.end(), { 0x10, 0x00, 1, 0x01, 0x70, 0x02, 0x50 });
	for (int i = 0; i < 8; i++)
	{
		pref.push_back(static_cast<std::uint8_t>(i));
	}
	pref.insert(pref.end(), { 0x20, 0x00, 2, 0x03, 0x70, 0x04, 0x50, 0x05, 0x70, 0x06, 0x50 });
	while (0 != (pref.size() % 8))
	{
		pref.push_back(0xFF);
	}
	std::vector<PreferredDevice> devices;
	CHECK(parse_preferred_assignment(pref.data(), pref.size(), devices));
	CHECK_EQ(devices.size(), 2u);
	if (2 == devices.size())
	{
		CHECK_EQ(devices[0].name, name);
		CHECK_EQ(devices[0].modelCode, 0x0010);
		CHECK_EQ(devices[0].functionToInput.size(), 1u);
		CHECK_EQ(devices[0].functionToInput[0].first, 0x7001);
		CHECK_EQ(devices[0].functionToInput[0].second, 0x5002);
		CHECK_EQ(devices[1].functionToInput.size(), 2u);
		CHECK_EQ(devices[1].functionToInput[1].first, 0x7005);
		CHECK_EQ(devices[1].functionToInput[1].second, 0x5006);
	}
	CHECK(!parse_preferred_assignment(pref.data(), 20, devices)); // csonka
	CHECK(devices.empty());
	const std::uint8_t empty[] = { 0x22, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF };
	CHECK(parse_preferred_assignment(empty, sizeof(empty), devices));
	CHECK(devices.empty());
	CHECK(!parse_preferred_assignment(cmd.data(), cmd.size(), devices)); // nem 0x22

	// tárolás
	std::vector<Assignment> list = { { 1, 0x7001, name, 0x10, 0x5002 }, { 2, 0x7003, name, 0x10, NULL_ID } };
	std::vector<Assignment> back;
	CHECK(deserialize(serialize(list), back));
	CHECK(back == list);
	CHECK(deserialize(serialize({}), back));
	CHECK(back.empty());
	auto broken = serialize(list);
	broken.pop_back();
	CHECK(!deserialize(broken, back));
	CHECK(!deserialize({ 1, 2, 3 }, back));
}

static void test_storage_files()
{
	char directory[] = "/tmp/vt_files_XXXXXX";
	CHECK(nullptr != mkdtemp(directory));
	VtStorage storage(directory);
	CHECK(storage.read_file("aux.bin").empty());
	const std::vector<std::uint8_t> data = { 1, 2, 3, 4, 5 };
	CHECK(storage.write_file("aux.bin", data));
	CHECK(storage.read_file("aux.bin") == data);
	CHECK(storage.write_file("aux.bin", { 9 }));
	CHECK(storage.read_file("aux.bin") == std::vector<std::uint8_t>{ 9 });
	CHECK(storage.list_all().empty()); // nem pool
	unlink((std::string(directory) + "/aux.bin").c_str());
	rmdir(directory);
}

int main()
{
	test_charset();
	test_number_format();
	test_displayed_to_raw();
	test_font_sizes();
	test_hex();
	test_storage();
	test_version_write_queue();
	test_aux();
	test_storage_files();
	std::printf("%d ellenőrzés, %d hiba\n", checks, failures);
	return (0 == failures) ? EXIT_SUCCESS : EXIT_FAILURE;
}

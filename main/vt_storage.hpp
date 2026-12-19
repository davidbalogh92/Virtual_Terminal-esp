// Object pool verziók tartós tárolása (Store/Load Version parancsokhoz).
// Elrendezés: <gyökér>/<kliens NAME 16 hexa>/<címke hexa>.iop
// A save() HOZZÁFŰZ (a szerver több IOP darabot egymás után ment, előtte remove()-ot hív).
#pragma once

#include <array>
#include <cstdint>
#include <list>
#include <string>
#include <vector>

class VtStorage
{
public:
	struct StoredPool
	{
		std::string clientName; ///< 16 hexa jegy
		std::vector<std::uint8_t> label;
		std::uint32_t sizeBytes = 0;
		std::string path;
	};

	explicit VtStorage(std::string rootDirectory);

	std::vector<std::vector<std::uint8_t>> list_labels(std::uint64_t clientName, std::size_t labelLength) const;
	std::vector<std::uint8_t> load(std::uint64_t clientName, const std::vector<std::uint8_t> &label) const;
	bool save(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data);
	/// A teljes verzió cseréje: ideiglenes fájlba ír, majd átnevezi (félbeszakadt írás nem marad a címke alatt)
	bool save_replace(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data);
	bool remove(std::uint64_t clientName, const std::vector<std::uint8_t> &label);
	bool remove_all(std::uint64_t clientName, std::size_t labelLength);

	/// Minden kliens minden mentett poolja (a beállítások oldalhoz)
	std::vector<StoredPool> list_all() const;
	bool remove_path(const std::string &path);
	bool remove_everything();

	/// Hibakereső mentés: a legutóbb feltöltött pool nyersen (<gyökér>/dump/<NAME>.iop)
	/// Egyéb adatfájl a tároló gyökerében (pl. "aux.bin")
	std::vector<std::uint8_t> read_file(const std::string &name) const;
	bool write_file(const std::string &name, const std::vector<std::uint8_t> &data);

	bool write_dump(std::uint64_t clientName, const std::vector<std::vector<std::uint8_t>> &iopParts);

	const std::string &root() const
	{
		return rootDirectory;
	}

	static std::string name_to_hex(std::uint64_t clientName);

	/// A poolok alkönyvtára a gyökéren belül (üres = maga a gyökér). Más maszkméretnél (pl. álló,
	/// két gépes elrendezés) a gép a kisebb méretre méretezett poolt tölt fel ugyanazzal a verzió
	/// címkével, ezért a két méret mentett poolja nem keveredhet.
	void set_pool_subdirectory(const std::string &subdirectory)
	{
		poolSubdirectory = subdirectory;
	}

private:
	std::string client_directory(std::uint64_t clientName) const;
	std::string file_path(std::uint64_t clientName, const std::vector<std::uint8_t> &label) const;

	std::string pool_root() const;

	std::string rootDirectory;
	std::string poolSubdirectory;
};

/// Késleltetett verzió mentés. A Store Version a CAN feldolgozás közben (szerver mutex alatt) jön;
/// egy 200-300 kB-os pool flash-re írása több másodperc, ami alatt a VT nem küldene VT státuszt, és
/// a gépek (3 mp után) elvesztik a terminált, majd újrakezdik a feltöltést. Ezért a mentés csak a
/// memóriába kerül, a kiírást a UI task végzi a mutex-en kívül. Amíg nincs kint, a lista és a
/// betöltés innen szolgál ki. Minden függvény a szerver mutex alatt hívandó.
class VersionWriteQueue
{
public:
	struct Job
	{
		std::uint32_t id = 0;
		std::uint64_t clientName = 0;
		std::vector<std::uint8_t> label;
		std::vector<std::uint8_t> data;
	};

	/// Delete Version: a még ki nem írt mentés eldobva (a kiírás alattit a végén törölni kell)
	void cancel(std::uint64_t clientName, const std::vector<std::uint8_t> &label);
	/// Delete All Versions (adott címke hosszal)
	void cancel_all(std::uint64_t clientName, std::size_t labelLength);
	/// Save Version: a darab hozzáfűzése (a szerver előtte cancel()-t hív, így ez a teljes új pool)
	void append(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data);
	/// A legfrissebb, még ki nem írt (vagy éppen írás alatti) tartalom
	bool find(std::uint64_t clientName, const std::vector<std::uint8_t> &label, std::vector<std::uint8_t> &data) const;
	std::vector<std::vector<std::uint8_t>> labels(std::uint64_t clientName, std::size_t labelLength) const;

	/// A kiíró átvesz egy feladatot (másolat); a bejegyzés a finish()-ig látható marad
	bool take(Job &job);
	/// Kiírás vége; true = közben törölték, a kiírt fájlt is törölni kell
	bool finish(std::uint32_t id);
	bool empty() const
	{
		return entries.empty();
	}

private:
	struct Entry
	{
		std::uint32_t id = 0;
		std::uint64_t clientName = 0;
		std::vector<std::uint8_t> label;
		std::vector<std::uint8_t> data;
		bool inFlight = false;
		bool cancelled = false;
	};
	std::list<Entry> entries;
	std::uint32_t nextId = 1;
};

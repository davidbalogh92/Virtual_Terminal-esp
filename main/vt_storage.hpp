// Object pool verziók tartós tárolása (Store/Load Version parancsokhoz).
// Elrendezés: <gyökér>/<kliens NAME 16 hexa>/<címke hexa>.iop
// A save() HOZZÁFŰZ (a szerver több IOP darabot egymás után ment, előtte remove()-ot hív).
#pragma once

#include <array>
#include <cstdint>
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

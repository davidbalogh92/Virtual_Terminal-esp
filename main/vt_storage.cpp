// Object pool verziók tárolása FAT fájlrendszeren (lásd vt_storage.hpp)
#include <algorithm>
#include "vt_storage.hpp"

#include "vt_log.hpp"
#include "vt_text.hpp"

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

namespace
{
	constexpr const char *TAG = "vt_storage";
	constexpr const char *EXTENSION = ".iop";

	bool ensure_directory(const std::string &path)
	{
		struct stat st;
		if (0 == stat(path.c_str(), &st))
		{
			return S_ISDIR(st.st_mode);
		}
		return 0 == mkdir(path.c_str(), 0775);
	}

	bool ends_with(const std::string &text, const std::string &suffix)
	{
		return (text.size() >= suffix.size()) && (0 == text.compare(text.size() - suffix.size(), suffix.size(), suffix));
	}

	std::vector<std::string> list_directory(const std::string &path, bool directories)
	{
		std::vector<std::string> result;
		DIR *dir = opendir(path.c_str());
		if (nullptr == dir)
		{
			return result;
		}
		while (struct dirent *entry = readdir(dir))
		{
			const std::string name = entry->d_name;
			if (("." == name) || (".." == name))
			{
				continue;
			}
			struct stat st;
			const std::string full = path + "/" + name;
			if (0 == stat(full.c_str(), &st))
			{
				if (S_ISDIR(st.st_mode) == directories)
				{
					result.push_back(name);
				}
			}
		}
		closedir(dir);
		return result;
	}

	std::uint32_t file_size(const std::string &path)
	{
		struct stat st;
		return (0 == stat(path.c_str(), &st)) ? static_cast<std::uint32_t>(st.st_size) : 0;
	}
} // namespace

VtStorage::VtStorage(std::string root) :
  rootDirectory(std::move(root))
{
}

std::string VtStorage::name_to_hex(std::uint64_t clientName)
{
	char buffer[17];
	std::snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(clientName));
	return buffer;
}

std::string VtStorage::pool_root() const
{
	return poolSubdirectory.empty() ? rootDirectory : (rootDirectory + "/" + poolSubdirectory);
}

std::string VtStorage::client_directory(std::uint64_t clientName) const
{
	return pool_root() + "/" + name_to_hex(clientName);
}

std::string VtStorage::file_path(std::uint64_t clientName, const std::vector<std::uint8_t> &label) const
{
	return client_directory(clientName) + "/" + vt_text::hex_encode(label) + EXTENSION;
}

std::vector<std::vector<std::uint8_t>> VtStorage::list_labels(std::uint64_t clientName, std::size_t labelLength) const
{
	std::vector<std::vector<std::uint8_t>> labels;
	for (const auto &file : list_directory(client_directory(clientName), false))
	{
		if (!ends_with(file, EXTENSION))
		{
			continue;
		}
		const std::string hex = file.substr(0, file.size() - std::string(EXTENSION).size());
		std::vector<std::uint8_t> label;
		if (vt_text::hex_decode(hex, label) && (label.size() == labelLength))
		{
			labels.push_back(label);
		}
	}
	return labels;
}

std::vector<std::uint8_t> VtStorage::load(std::uint64_t clientName, const std::vector<std::uint8_t> &label) const
{
	std::vector<std::uint8_t> data;
	const std::string path = file_path(clientName, label);
	FILE *file = std::fopen(path.c_str(), "rb");
	if (nullptr == file)
	{
		return data;
	}
	const std::uint32_t size = file_size(path);
	data.resize(size);
	if ((size > 0) && (std::fread(data.data(), 1, size, file) != size))
	{
		VT_LOGE(TAG, "Olvasási hiba: %s", path.c_str());
		data.clear();
	}
	std::fclose(file);
	return data;
}

bool VtStorage::save(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data)
{
	if (label.empty() || !ensure_directory(rootDirectory) || !ensure_directory(pool_root()) || !ensure_directory(client_directory(clientName)))
	{
		VT_LOGE(TAG, "Nem hozható létre a könyvtár");
		return false;
	}
	const std::string path = file_path(clientName, label);
	FILE *file = std::fopen(path.c_str(), "ab");
	if (nullptr == file)
	{
		VT_LOGE(TAG, "Nem nyitható meg írásra: %s (errno %d)", path.c_str(), errno);
		return false;
	}
	const bool ok = data.empty() || (std::fwrite(data.data(), 1, data.size(), file) == data.size());
	const bool closed = (0 == std::fclose(file));
	VT_LOGI(TAG, "Pool mentve: %s (+%u bájt)", path.c_str(), static_cast<unsigned>(data.size()));
	return ok && closed;
}

bool VtStorage::save_replace(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data)
{
	if (label.empty() || !ensure_directory(rootDirectory) || !ensure_directory(pool_root()) || !ensure_directory(client_directory(clientName)))
	{
		VT_LOGE(TAG, "Nem hozható létre a könyvtár");
		return false;
	}
	const std::string path = file_path(clientName, label);
	const std::string temporary = client_directory(clientName) + "/mentes.tmp";
	FILE *file = std::fopen(temporary.c_str(), "wb");
	if (nullptr == file)
	{
		VT_LOGE(TAG, "Nem nyitható meg írásra: %s (errno %d)", temporary.c_str(), errno);
		return false;
	}
	const bool written = data.empty() || (std::fwrite(data.data(), 1, data.size(), file) == data.size());
	const bool closed = (0 == std::fclose(file));
	if (!written || !closed)
	{
		VT_LOGE(TAG, "Írási hiba (megtelt a tároló?): %s", temporary.c_str());
		unlink(temporary.c_str());
		return false;
	}
	unlink(path.c_str()); // FAT-on a rename nem ír felül
	if (0 != std::rename(temporary.c_str(), path.c_str()))
	{
		VT_LOGE(TAG, "Átnevezési hiba: %s (errno %d)", path.c_str(), errno);
		unlink(temporary.c_str());
		return false;
	}
	VT_LOGI(TAG, "Pool mentve: %s (%u bájt)", path.c_str(), static_cast<unsigned>(data.size()));
	return true;
}

bool VtStorage::remove(std::uint64_t clientName, const std::vector<std::uint8_t> &label)
{
	return 0 == unlink(file_path(clientName, label).c_str());
}

bool VtStorage::remove_all(std::uint64_t clientName, std::size_t labelLength)
{
	bool any = false;
	for (const auto &label : list_labels(clientName, labelLength))
	{
		any = remove(clientName, label) || any;
	}
	return any;
}

std::vector<VtStorage::StoredPool> VtStorage::list_all() const
{
	std::vector<StoredPool> pools;
	for (const auto &client : list_directory(pool_root(), true))
	{
		if (16 != client.size())
		{
			continue; // pl. "dump", "allo"
		}
		const std::string dir = pool_root() + "/" + client;
		for (const auto &file : list_directory(dir, false))
		{
			if (!ends_with(file, EXTENSION))
			{
				continue;
			}
			StoredPool pool;
			pool.clientName = client;
			pool.path = dir + "/" + file;
			pool.sizeBytes = file_size(pool.path);
			vt_text::hex_decode(file.substr(0, file.size() - std::string(EXTENSION).size()), pool.label);
			pools.push_back(pool);
		}
	}
	return pools;
}

bool VtStorage::remove_path(const std::string &path)
{
	return 0 == unlink(path.c_str());
}

bool VtStorage::remove_everything()
{
	bool ok = true;
	for (const auto &pool : list_all())
	{
		ok = remove_path(pool.path) && ok;
	}
	return ok;
}

bool VtStorage::write_dump(std::uint64_t clientName, const std::vector<std::vector<std::uint8_t>> &iopParts)
{
	const std::string dumpDir = rootDirectory + "/dump";
	if (!ensure_directory(rootDirectory) || !ensure_directory(dumpDir))
	{
		return false;
	}
	const std::string path = dumpDir + "/" + name_to_hex(clientName) + EXTENSION;
	FILE *file = std::fopen(path.c_str(), "wb");
	if (nullptr == file)
	{
		return false;
	}
	bool ok = true;
	std::size_t total = 0;
	for (const auto &part : iopParts)
	{
		ok = ok && (part.empty() || (std::fwrite(part.data(), 1, part.size(), file) == part.size()));
		total += part.size();
	}
	ok = (0 == std::fclose(file)) && ok;
	VT_LOGI(TAG, "Feltöltött pool elmentve hibakereséshez: %s (%u bájt)", path.c_str(), static_cast<unsigned>(total));
	return ok;
}

std::vector<std::uint8_t> VtStorage::read_file(const std::string &name) const
{
	std::vector<std::uint8_t> data;
	FILE *file = std::fopen((rootDirectory + "/" + name).c_str(), "rb");
	if (nullptr == file)
	{
		return data;
	}
	std::uint8_t buffer[512];
	std::size_t count = 0;
	while ((count = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
	{
		data.insert(data.end(), buffer, buffer + count);
	}
	std::fclose(file);
	return data;
}

bool VtStorage::write_file(const std::string &name, const std::vector<std::uint8_t> &data)
{
	// Előbb ideiglenes fájlba, utána átnevezés: áramszünetnél se sérüljön a régi
	const std::string path = rootDirectory + "/" + name;
	const std::string temporary = path + ".tmp";
	FILE *file = std::fopen(temporary.c_str(), "wb");
	if (nullptr == file)
	{
		VT_LOGE(TAG, "Nem írható: %s", temporary.c_str());
		return false;
	}
	const bool written = data.empty() || (data.size() == std::fwrite(data.data(), 1, data.size(), file));
	const bool closed = (0 == std::fclose(file));
	if (!written || !closed)
	{
		unlink(temporary.c_str());
		return false;
	}
	unlink(path.c_str());
	return 0 == std::rename(temporary.c_str(), path.c_str());
}

// ---- VersionWriteQueue ------------------------------------------------------------------

void VersionWriteQueue::cancel(std::uint64_t clientName, const std::vector<std::uint8_t> &label)
{
	for (auto it = entries.begin(); it != entries.end();)
	{
		if ((it->clientName == clientName) && (it->label == label))
		{
			if (it->inFlight)
			{
				it->cancelled = true;
			}
			else
			{
				it = entries.erase(it);
				continue;
			}
		}
		++it;
	}
}

void VersionWriteQueue::cancel_all(std::uint64_t clientName, std::size_t labelLength)
{
	std::vector<std::vector<std::uint8_t>> toCancel;
	for (const auto &entry : entries)
	{
		if ((entry.clientName == clientName) && (entry.label.size() == labelLength))
		{
			toCancel.push_back(entry.label);
		}
	}
	for (const auto &label : toCancel)
	{
		cancel(clientName, label);
	}
}

void VersionWriteQueue::append(std::uint64_t clientName, const std::vector<std::uint8_t> &label, const std::vector<std::uint8_t> &data)
{
	for (auto &entry : entries)
	{
		if ((entry.clientName == clientName) && (entry.label == label) && !entry.inFlight && !entry.cancelled)
		{
			entry.data.insert(entry.data.end(), data.begin(), data.end());
			return;
		}
	}
	Entry entry;
	entry.id = nextId++;
	entry.clientName = clientName;
	entry.label = label;
	entry.data = data;
	entries.push_back(std::move(entry));
}

bool VersionWriteQueue::find(std::uint64_t clientName, const std::vector<std::uint8_t> &label, std::vector<std::uint8_t> &data) const
{
	// A legutóbbi érvényes bejegyzés számít (a sor végén a legfrissebb)
	for (auto it = entries.rbegin(); it != entries.rend(); ++it)
	{
		if ((it->clientName == clientName) && (it->label == label) && !it->cancelled)
		{
			data = it->data;
			return true;
		}
	}
	return false;
}

std::vector<std::vector<std::uint8_t>> VersionWriteQueue::labels(std::uint64_t clientName, std::size_t labelLength) const
{
	std::vector<std::vector<std::uint8_t>> result;
	for (const auto &entry : entries)
	{
		if ((entry.clientName == clientName) && (entry.label.size() == labelLength) && !entry.cancelled &&
		    (std::find(result.begin(), result.end(), entry.label) == result.end()))
		{
			result.push_back(entry.label);
		}
	}
	return result;
}

bool VersionWriteQueue::take(Job &job)
{
	for (auto &entry : entries)
	{
		if (!entry.inFlight && !entry.cancelled)
		{
			entry.inFlight = true;
			job.id = entry.id;
			job.clientName = entry.clientName;
			job.label = entry.label;
			job.data = entry.data;
			return true;
		}
	}
	return false;
}

bool VersionWriteQueue::finish(std::uint32_t id)
{
	for (auto it = entries.begin(); it != entries.end(); ++it)
	{
		if (it->id == id)
		{
			const bool cancelled = it->cancelled;
			entries.erase(it);
			return cancelled;
		}
	}
	return false;
}

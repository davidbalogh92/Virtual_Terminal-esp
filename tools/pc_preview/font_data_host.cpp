// PC-n a fontok a main/fonts mappából töltődnek
#include "font_data.hpp"

#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
	font_data::Blob load(const char *name, std::vector<std::uint8_t> &storage)
	{
		if (storage.empty())
		{
			std::ifstream file(std::string(FONT_DIR) + "/" + name, std::ios::binary);
			storage.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
		}
		return { storage.data(), storage.size() };
	}
} // namespace

namespace font_data
{
	Blob mono()
	{
		static std::vector<std::uint8_t> data;
		return load("DejaVuSansMono.ttf", data);
	}
	Blob mono_bold()
	{
		static std::vector<std::uint8_t> data;
		return load("DejaVuSansMono-Bold.ttf", data);
	}
	Blob sans()
	{
		static std::vector<std::uint8_t> data;
		return load("DejaVuSans.ttf", data);
	}
	Blob sans_bold()
	{
		static std::vector<std::uint8_t> data;
		return load("DejaVuSans-Bold.ttf", data);
	}
} // namespace font_data

// AUX-N segédfüggvények (lásd vt_aux.hpp)
#include "vt_aux.hpp"
#include "ui_text.hpp"

namespace vt_aux
{
	namespace
	{
		constexpr std::uint8_t ASSIGNMENT_COMMAND = 0x24;
		constexpr std::uint8_t PREFERRED_ASSIGNMENT_COMMAND = 0x22;
		constexpr std::uint32_t STORAGE_MAGIC = 0x31585541u; // "AUX1"
		constexpr std::size_t RECORD_SIZE = 8 + 2 + 8 + 2 + 2;

		bool is_boolean(std::uint8_t type)
		{
			return (0 == type) || (2 == type);
		}

		void put16(std::vector<std::uint8_t> &out, std::uint16_t value)
		{
			out.push_back(static_cast<std::uint8_t>(value));
			out.push_back(static_cast<std::uint8_t>(value >> 8));
		}

		void put32(std::vector<std::uint8_t> &out, std::uint32_t value)
		{
			put16(out, static_cast<std::uint16_t>(value));
			put16(out, static_cast<std::uint16_t>(value >> 16));
		}

		void put64(std::vector<std::uint8_t> &out, std::uint64_t value)
		{
			put32(out, static_cast<std::uint32_t>(value));
			put32(out, static_cast<std::uint32_t>(value >> 32));
		}

		std::uint16_t get16(const std::uint8_t *data)
		{
			return static_cast<std::uint16_t>(data[0] | (static_cast<std::uint16_t>(data[1]) << 8));
		}

		std::uint32_t get32(const std::uint8_t *data)
		{
			return static_cast<std::uint32_t>(get16(data)) | (static_cast<std::uint32_t>(get16(data + 2)) << 16);
		}

		std::uint64_t get64(const std::uint8_t *data)
		{
			return static_cast<std::uint64_t>(get32(data)) | (static_cast<std::uint64_t>(get32(data + 4)) << 32);
		}
	} // namespace

	bool types_compatible(std::uint8_t functionType, std::uint8_t inputType)
	{
		if ((functionType > 14) || (inputType > 14))
		{
			return false;
		}
		if (functionType == inputType)
		{
			return true;
		}
		// Kétállású kapcsoló és nyomógomb felcserélhető (a gép kezeli a különbséget)
		return is_boolean(functionType) && is_boolean(inputType);
	}

	const char *type_name(std::uint8_t type)
	{
		switch (type)
		{
			case 0:
				return tr("Kapcsoló (be/ki)", "Switch (on/off)");
			case 1:
				return tr("Analóg (megmarad)", "Analog (latching)");
			case 2:
				return tr("Nyomógomb", "Push button");
			case 3:
				return tr("Analóg (középre áll)", "Analog (return to centre)");
			case 4:
				return tr("Analóg (nullára áll)", "Analog (return to zero)");
			case 5:
				return tr("Háromállású kapcsoló", "3-position switch");
			case 6:
				return tr("Háromállású nyomógomb", "3-position push button");
			case 7:
				return tr("Háromállású (fent rögzít)", "3-position (latch up)");
			case 8:
				return tr("Háromállású (lent rögzít)", "3-position (latch down)");
			case 9:
			case 10:
				return tr("Analóg + kapcsoló", "Analog + switch");
			case 11:
				return tr("Kétirányú nyomógomb (4 irány)", "Bidirectional push button (4 way)");
			case 12:
			case 13:
				return tr("Kéttengelyű analóg", "Dual-axis analog");
			case 14:
				return tr("Forgó jeladó", "Rotary encoder");
			default:
				return tr("Ismeretlen", "Unknown");
		}
	}

	std::array<std::uint8_t, 16> assignment_command(std::uint64_t inputUnitName,
	                                                bool storeAsPreferred,
	                                                std::uint8_t functionType,
	                                                std::uint16_t inputObjectId,
	                                                std::uint16_t functionObjectId)
	{
		std::array<std::uint8_t, 16> buffer;
		buffer.fill(0xFF);
		buffer[0] = ASSIGNMENT_COMMAND;
		for (unsigned i = 0; i < 8; i++)
		{
			buffer[1 + i] = static_cast<std::uint8_t>(inputUnitName >> (8 * i));
		}
		const bool remove = (NULL_ID == inputObjectId);
		// 7. bit: 0 = a gép tárolja kedvenc (preferred) hozzárendelésként, 1 = ne tárolja
		buffer[9] = static_cast<std::uint8_t>((storeAsPreferred ? 0x00 : 0x80) | ((remove ? FUNCTION_TYPE_REMOVE : functionType) & 0x1F));
		buffer[10] = static_cast<std::uint8_t>(inputObjectId);
		buffer[11] = static_cast<std::uint8_t>(inputObjectId >> 8);
		buffer[12] = static_cast<std::uint8_t>(functionObjectId);
		buffer[13] = static_cast<std::uint8_t>(functionObjectId >> 8);
		return buffer;
	}

	bool parse_preferred_assignment(const std::uint8_t *data, std::size_t length, std::vector<PreferredDevice> &devices)
	{
		devices.clear();
		if ((nullptr == data) || (length < 2) || (PREFERRED_ASSIGNMENT_COMMAND != data[0]))
		{
			return false;
		}
		const std::uint8_t deviceCount = data[1];
		std::size_t position = 2;
		for (std::uint8_t d = 0; d < deviceCount; d++)
		{
			if ((position + 11) > length)
			{
				devices.clear();
				return false;
			}
			PreferredDevice device;
			device.name = get64(data + position);
			device.modelCode = get16(data + position + 8);
			const std::uint8_t pairCount = data[position + 10];
			position += 11;
			if ((position + (4u * pairCount)) > length)
			{
				devices.clear();
				return false;
			}
			for (std::uint8_t p = 0; p < pairCount; p++)
			{
				device.functionToInput.emplace_back(get16(data + position), get16(data + position + 2));
				position += 4;
			}
			devices.push_back(device);
		}
		return true;
	}

	std::vector<std::uint8_t> serialize(const std::vector<Assignment> &assignments)
	{
		std::vector<std::uint8_t> out;
		put32(out, STORAGE_MAGIC);
		put16(out, static_cast<std::uint16_t>(assignments.size()));
		for (const auto &a : assignments)
		{
			put64(out, a.implementName);
			put16(out, a.functionObjectId);
			put64(out, a.inputUnitName);
			put16(out, a.inputModelCode);
			put16(out, a.inputObjectId);
		}
		return out;
	}

	bool deserialize(const std::vector<std::uint8_t> &data, std::vector<Assignment> &assignments)
	{
		assignments.clear();
		if ((data.size() < 6) || (STORAGE_MAGIC != get32(data.data())))
		{
			return false;
		}
		const std::uint16_t count = get16(data.data() + 4);
		if (data.size() != (6 + (static_cast<std::size_t>(count) * RECORD_SIZE)))
		{
			return false;
		}
		const std::uint8_t *p = data.data() + 6;
		for (std::uint16_t i = 0; i < count; i++)
		{
			Assignment a;
			a.implementName = get64(p);
			a.functionObjectId = get16(p + 8);
			a.inputUnitName = get64(p + 10);
			a.inputModelCode = get16(p + 18);
			a.inputObjectId = get16(p + 20);
			assignments.push_back(a);
			p += RECORD_SIZE;
		}
		return true;
	}
} // namespace vt_aux

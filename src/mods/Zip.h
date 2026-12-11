#pragma once
// Reading a .zip archive (stored and deflated entries, no ZIP64, no encryption): enough for the mods'
// downloads. Entries whose names would leave the folder they are unpacked to are refused.

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace oc4::mods
{
	struct ZipEntry
	{
		std::string name; // as the archive has it, '/' between folders; a folder ends with '/'
		uint16_t method = 0;
		uint32_t crc = 0;
		uint64_t packedSize = 0, size = 0;
		uint64_t localHeader = 0;
		bool folder() const { return !name.empty() && name.back() == '/'; }
	};

	class ZipReader
	{
	public:
		// Throws std::runtime_error if the file is not a zip this reader handles.
		explicit ZipReader(const std::filesystem::path& file);

		const std::vector<ZipEntry>& entries() const { return m_entries; }
		std::vector<uint8_t> read(const ZipEntry& entry) const;

		// Every file under `to`, without the first `strip` folders of each name (like tar's
		// --strip-components). Returns the files written. Throws on an unsafe name or bad data.
		std::vector<std::filesystem::path> extractAll(const std::filesystem::path& to, int strip = 0) const;

		// The relative path an entry unpacks to (its first `strip` folders dropped), or empty when it
		// has none left; throws if the name is absolute or climbs out with "..".
		static std::filesystem::path safeRelative(const std::string& name, int strip);

	private:
		std::filesystem::path m_file;
		std::vector<uint8_t> m_data;
		std::vector<ZipEntry> m_entries;
	};
}

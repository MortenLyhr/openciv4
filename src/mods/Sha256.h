#pragma once
// SHA-256 (FIPS 180-4), for checking a downloaded mod against the checksum its manifest gives.

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

namespace oc4::mods
{
	class Sha256
	{
	public:
		Sha256();
		void update(const void* data, size_t size);
		std::array<uint8_t, 32> finish();

		// Lower-case hex of the bytes given, or of a file's (none if it cannot be read).
		static std::string hex(const void* data, size_t size);
		static std::optional<std::string> fileHex(const std::filesystem::path& file);

	private:
		void block(const uint8_t* p);
		uint32_t m_h[8];
		uint8_t m_buffer[64];
		size_t m_used = 0;
		uint64_t m_bits = 0;
	};
}

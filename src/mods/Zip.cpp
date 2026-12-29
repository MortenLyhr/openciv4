#include "Zip.h"

#include <zlib.h>

#include <fstream>
#include <iterator>
#include <stdexcept>

namespace oc4::mods
{
	namespace fs = std::filesystem;

	namespace
	{
		uint16_t u16(const uint8_t* p) { return uint16_t(p[0] | p[1] << 8); }
		uint32_t u32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }

		// (UTF-8: path.string() throws on Windows for a name the ANSI code page does not have)
		std::string text(const fs::path& p)
		{
			const std::u8string s = p.u8string();
			return std::string(s.begin(), s.end());
		}

		[[noreturn]] void bad(const fs::path& file, const std::string& why)
		{
			throw std::runtime_error(text(file.filename()) + ": " + why);
		}
	}

	ZipReader::ZipReader(const fs::path& file) : m_file(file)
	{
		std::ifstream in(file, std::ios::binary);
		if (!in)
			bad(file, "cannot be read");
		m_data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
		const size_t n = m_data.size();
		if (n < 22)
			bad(file, "not a zip archive");

		// The end of central directory record: the last one, within its comment's 64 KB of the end.
		size_t end = std::string::npos;
		for (size_t i = n - 22 + 1; i-- > (n > 22 + 0xffff ? n - 22 - 0xffff : 0);)
			if (u32(&m_data[i]) == 0x06054b50)
			{
				end = i;
				break;
			}
		if (end == std::string::npos)
			bad(file, "not a zip archive");
		const uint8_t* e = &m_data[end];
		const uint16_t count = u16(e + 10);
		const uint32_t dirSize = u32(e + 12), dirOffset = u32(e + 16);
		if (count == 0xffff || dirOffset == 0xffffffff)
			bad(file, "ZIP64 archives are not supported");
		if (uint64_t(dirOffset) + dirSize > end)
			bad(file, "damaged (central directory)");

		size_t p = dirOffset;
		for (uint16_t i = 0; i < count; ++i)
		{
			if (p + 46 > end || u32(&m_data[p]) != 0x02014b50)
				bad(file, "damaged (central directory entry)");
			const uint8_t* c = &m_data[p];
			if (u16(c + 8) & 1)
				bad(file, "encrypted entries are not supported");
			ZipEntry z;
			z.method = u16(c + 10);
			z.crc = u32(c + 16);
			z.packedSize = u32(c + 20);
			z.size = u32(c + 24);
			const uint16_t nameLength = u16(c + 28), extraLength = u16(c + 30), commentLength = u16(c + 32);
			z.localHeader = u32(c + 42);
			if (p + 46 + nameLength > end)
				bad(file, "damaged (entry name)");
			z.name.assign(reinterpret_cast<const char*>(c + 46), nameLength);
			for (char& ch : z.name)
				if (ch == '\\')
					ch = '/';
			m_entries.push_back(std::move(z));
			p += 46 + size_t(nameLength) + extraLength + commentLength;
		}
	}

	std::vector<uint8_t> ZipReader::read(const ZipEntry& z) const
	{
		const size_t h = size_t(z.localHeader);
		if (h + 30 > m_data.size() || u32(&m_data[h]) != 0x04034b50)
			bad(m_file, "damaged (local header of " + z.name + ")");
		const size_t start = h + 30 + u16(&m_data[h + 26]) + u16(&m_data[h + 28]);
		if (start + z.packedSize > m_data.size())
			bad(m_file, "damaged (data of " + z.name + ")");
		std::vector<uint8_t> out;
		if (z.method == 0)
		{
			if (z.packedSize != z.size)
				bad(m_file, "damaged (size of " + z.name + ")");
			out.assign(m_data.begin() + start, m_data.begin() + start + size_t(z.size));
		}
		else if (z.method == 8)
		{
			out.resize(size_t(z.size));
			z_stream s{};
			if (inflateInit2(&s, -MAX_WBITS) != Z_OK)
				bad(m_file, "zlib failed");
			s.next_in = const_cast<Bytef*>(&m_data[start]);
			s.avail_in = uInt(z.packedSize);
			s.next_out = out.data();
			s.avail_out = uInt(out.size());
			const int r = inflate(&s, Z_FINISH);
			const bool whole = r == Z_STREAM_END && s.total_out == z.size;
			inflateEnd(&s);
			if (!whole)
				bad(m_file, "damaged (cannot inflate " + z.name + ")");
		}
		else
			bad(m_file, z.name + " is packed with method " + std::to_string(z.method) + ", which is not supported");
		if (crc32(0L, out.data(), uInt(out.size())) != z.crc)
			bad(m_file, "damaged (checksum of " + z.name + ")");
		return out;
	}

	fs::path ZipReader::safeRelative(const std::string& name, int strip)
	{
		if (name.empty() || name[0] == '/' || name.find(':') != std::string::npos)
			throw std::runtime_error("unsafe name in the archive: " + name);
		fs::path rel;
		size_t a = 0;
		int skipped = 0;
		while (a <= name.size())
		{
			size_t b = name.find('/', a);
			if (b == std::string::npos)
				b = name.size();
			const std::string part = name.substr(a, b - a);
			a = b + 1;
			if (part.empty() || part == ".")
				continue;
			if (part == "..")
				throw std::runtime_error("unsafe name in the archive: " + name);
			if (skipped < strip)
			{
				++skipped;
				continue;
			}
			rel /= fs::path(std::u8string(part.begin(), part.end()));
		}
		return rel;
	}

	std::vector<fs::path> ZipReader::extractAll(const fs::path& to, int strip) const
	{
		std::vector<fs::path> written;
		for (const ZipEntry& z : m_entries)
		{
			const fs::path rel = safeRelative(z.name, strip);
			if (rel.empty())
				continue;
			const fs::path target = to / rel;
			if (z.folder())
			{
				fs::create_directories(target);
				continue;
			}
			const std::vector<uint8_t> data = read(z);
			fs::create_directories(target.parent_path());
			std::ofstream out(target, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
			if (!out)
				throw std::runtime_error("cannot write " + text(target));
			written.push_back(target);
		}
		return written;
	}
}

#include "SaveFile.h"

#include "core/FileUtil.h"

#include <windows.h>

#ifdef _WIN32
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonDigest.h>
#elif defined(__EMSCRIPTEN__)
#include <md5.h> // (CPython's, built into the interpreter)
#else
#include <openssl/evp.h>
#endif
#include <zlib.h>

#include <algorithm>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace oc4::host
{
	namespace
	{
		constexpr size_t kChunk = 65536; // the original engine's compressed buffer size
		constexpr size_t kTrailerZeros = 33;

		struct Reader
		{
			const std::vector<std::byte>& d;
			size_t p = 0;

			void need(size_t n) const
			{
				if (p + n > d.size())
					throw std::runtime_error("save file truncated");
			}
			int i32()
			{
				need(4);
				int v;
				std::memcpy(&v, d.data() + p, 4);
				p += 4;
				return v;
			}
			std::vector<std::byte> bytes(size_t n)
			{
				need(n);
				std::vector<std::byte> out(d.begin() + std::ptrdiff_t(p), d.begin() + std::ptrdiff_t(p + n));
				p += n;
				return out;
			}
			std::string str()
			{
				const int n = i32();
				if (n < 0)
					throw std::runtime_error("bad string length in save");
				const auto b = bytes(size_t(n));
				return std::string(reinterpret_cast<const char*>(b.data()), b.size());
			}
		};

		struct Writer
		{
			std::vector<std::byte> d;
			void raw(const void* p, size_t n)
			{
				const auto* b = static_cast<const std::byte*>(p);
				d.insert(d.end(), b, b + n);
			}
			void i32(int v) { raw(&v, 4); }
			void str(const std::string& s)
			{
				i32(int(s.size()));
				raw(s.data(), s.size());
			}
		};

		std::vector<std::byte> inflateStream(const std::vector<std::byte>& in)
		{
			z_stream z{};
			if (inflateInit(&z) != Z_OK)
				throw std::runtime_error("inflateInit failed");
			std::vector<std::byte> out;
			std::vector<std::byte> buf(1 << 20);
			z.next_in = reinterpret_cast<Bytef*>(const_cast<std::byte*>(in.data()));
			z.avail_in = uInt(in.size());
			int rc = Z_OK;
			for (bool more = true; more && rc == Z_OK;)
			{
				z.next_out = reinterpret_cast<Bytef*>(buf.data());
				z.avail_out = uInt(buf.size());
				rc = inflate(&z, Z_SYNC_FLUSH); // the stream ends with a sync flush, not Z_FINISH
				out.insert(out.end(), buf.begin(), buf.begin() + std::ptrdiff_t(buf.size() - z.avail_out));
				// (a few kilobytes can unpack to any size: no game is near this one)
				if (out.size() > SaveFile::gameDataMost)
				{
					inflateEnd(&z);
					throw std::runtime_error("the save's game data is too large");
				}
				more = z.avail_in > 0 || z.avail_out == 0;
			}
			inflateEnd(&z);
			if (rc != Z_OK && rc != Z_STREAM_END && !(rc == Z_BUF_ERROR && z.avail_in == 0))
				throw std::runtime_error("corrupt compressed data in save");
			return out;
		}

		// One zlib stream cut into 64 KB chunks, ended with a sync flush like the original.
		void deflateChunks(const std::vector<std::byte>& in, Writer& w)
		{
			z_stream z{};
			if (deflateInit(&z, Z_DEFAULT_COMPRESSION) != Z_OK)
				throw std::runtime_error("deflateInit failed");
			std::vector<std::byte> buf(kChunk);
			z.next_in = reinterpret_cast<Bytef*>(const_cast<std::byte*>(in.data()));
			z.avail_in = uInt(in.size());
			for (;;)
			{
				z.next_out = reinterpret_cast<Bytef*>(buf.data());
				z.avail_out = uInt(buf.size());
				deflate(&z, Z_SYNC_FLUSH);
				const size_t n = buf.size() - z.avail_out;
				if (n > 0)
				{
					w.i32(int(n));
					w.raw(buf.data(), n);
				}
				if (z.avail_in == 0 && z.avail_out != 0)
					break;
			}
			deflateEnd(&z);
			w.i32(0);
		}

		// The first MD5 string at or after `from`: int 32 and 32 hex digits. The engine's section before
		// it can't hold one: its sign texts are UTF-16 and its numbers are ints and floats.
		size_t findMd5(const std::vector<std::byte>& d, size_t from)
		{
			const auto isHex = [](std::byte b) {
				const char c = char(b);
				return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
			};
			for (size_t q = from; q + 36 <= d.size(); ++q)
			{
				int n;
				std::memcpy(&n, d.data() + q, 4);
				if (n == 32 && std::all_of(d.begin() + std::ptrdiff_t(q + 4), d.begin() + std::ptrdiff_t(q + 36), isHex))
					return q;
			}
			return std::string::npos;
		}

		std::string md5Hex(const std::vector<std::byte>& data)
		{
			unsigned char hash[16] = {};
#ifdef _WIN32
			BCryptHash(BCRYPT_MD5_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<std::byte*>(data.data())), ULONG(data.size()), hash,
				sizeof hash);
#elif defined(__APPLE__)
			CC_MD5(data.data(), CC_LONG(data.size()), hash);
#elif defined(__EMSCRIPTEN__)
			md5_state_t state;
			md5_init(&state);
			md5_append(&state, reinterpret_cast<const md5_byte_t*>(data.data()), int(data.size()));
			md5_finish(&state, hash);
#else
			unsigned int length = sizeof hash;
			EVP_Digest(data.data(), data.size(), hash, &length, EVP_md5(), nullptr);
#endif
			static constexpr char hex[] = "0123456789abcdef";
			std::string s;
			for (const unsigned char c : hash)
			{
				s.push_back(hex[c >> 4]);
				s.push_back(hex[c & 15]);
			}
			return s;
		}
	}

	SaveFile SaveFile::read(const std::filesystem::path& path) { return parse(readWholeFile(path)); }

	SaveFile SaveFile::parse(const std::vector<std::byte>& file)
	{
		Reader r{ file };
		SaveFile s;
		s.version = r.i32();
		if (s.version != kVersion)
			throw std::runtime_error("unsupported save version " + std::to_string(s.version));
		s.modFolder = r.str();
		for (int i = 0; i < 7; ++i)
			r.i32();
		const int initSize = r.i32();
		if (initSize < 0)
			throw std::runtime_error("bad init block size in save");
		s.initCore = r.bytes(size_t(initSize));
		r.i32();
		std::vector<std::byte> compressed;
		for (int n; (n = r.i32()) != 0;)
		{
			if (n < 0)
				throw std::runtime_error("bad chunk size in save");
			const auto chunk = r.bytes(size_t(n));
			compressed.insert(compressed.end(), chunk.begin(), chunk.end());
		}
		s.gameData = inflateStream(compressed);
		s.pythonData = r.str();
		// The engine's own section runs up to the MD5 string (int 32, then 32 hex digits), the save's
		// last field. Its size isn't stored, so the reader finds the string by its form.
		const size_t md5At = findMd5(file, r.p);
		if (md5At == std::string::npos)
			throw std::runtime_error("save file truncated");
		s.engineData = r.bytes(md5At - r.p);
		s.md5 = r.str();
		return s;
	}

	std::vector<std::byte> SaveFile::bytes() const
	{
		Writer w;
		w.i32(version);
		w.str(modFolder);
		for (int i = 0; i < 7; ++i)
			w.i32(0);
		w.i32(int(initCore.size()));
		w.raw(initCore.data(), initCore.size());
		w.i32(0);
		deflateChunks(gameData, w);
		w.str(pythonData);
		if (engineData.empty())
		{
			const std::byte zeros[kTrailerZeros] = {};
			w.raw(zeros, sizeof zeros);
		}
		else
			w.raw(engineData.data(), engineData.size());
		w.str(md5Hex(gameData));
		return std::move(w.d);
	}

	void SaveFile::write(const std::filesystem::path& path) const
	{
		const std::vector<std::byte> file = bytes();
		const auto tmp = std::filesystem::path(path).concat(".tmp");
		{
			std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
			out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
			if (!out)
				throw std::runtime_error("cannot write " + tmp.string());
		}
		std::filesystem::rename(tmp, path);
	}

	std::string md5Hex(const void* data, size_t size)
	{
		const std::byte* const bytes = static_cast<const std::byte*>(data);
		return md5Hex(std::vector<std::byte>(bytes, bytes + size));
	}
}

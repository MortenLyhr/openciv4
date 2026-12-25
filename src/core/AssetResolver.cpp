#include "core/AssetResolver.h"

#include "core/FileUtil.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <system_error>

namespace fs = std::filesystem;

namespace oc4
{
	struct AssetResolver::Found
	{
		std::mutex lock;
		std::unordered_map<std::string, std::optional<AssetLocation>> byKey;
	};

	struct AssetResolver::ArtPack
	{
		struct File
		{
			fs::path path;
			uint32_t part = 0; // its bit
		};
		std::vector<ArtPart> parts;
		std::unordered_map<std::string, File> files; // by key; not changed once read
		uint32_t there = 0;
		std::atomic<uint32_t> on{ 0 };
	};

	namespace
	{
		bool isFile(const fs::path& p)
		{
			std::error_code ec;
			return fs::is_regular_file(p, ec);
		}

		std::string withExtension(std::string_view key, std::string_view ext)
		{
			const size_t slash = key.rfind('/');
			const size_t dot = key.rfind('.');
			const size_t base = (dot != std::string_view::npos && (slash == std::string_view::npos || dot > slash)) ? dot : key.size();
			return std::string(key.substr(0, base)) + std::string(ext);
		}

		std::string parentKey(std::string_view key)
		{
			const size_t slash = key.rfind('/');
			return slash == std::string_view::npos ? std::string() : std::string(key.substr(0, slash + 1));
		}

		std::string fileNameKey(std::string_view key)
		{
			const size_t slash = key.rfind('/');
			return std::string(slash == std::string_view::npos ? key : key.substr(slash + 1));
		}
	}

	AssetResolver::AssetResolver() : m_found(std::make_unique<Found>()), m_art(std::make_unique<ArtPack>()) {}
	AssetResolver::~AssetResolver() = default;
	AssetResolver::AssetResolver(AssetResolver&&) noexcept = default;
	AssetResolver& AssetResolver::operator=(AssetResolver&&) noexcept = default;

	std::string AssetLocation::display() const
	{
		if (archive)
			return archive->path().filename().string() + ":" + key;
		return file.string();
	}

	AssetResolver AssetResolver::forInstall(const fs::path& civ4Root, const std::optional<fs::path>& modAssets)
	{
		AssetResolver r;
		if (modAssets)
			r.addLayer(*modAssets);
		for (const char* layer : { "Beyond the Sword/Assets", "Warlords/Assets", "Assets" })
			if (fs::is_directory(civ4Root / layer))
				r.addLayer(civ4Root / layer);
		return r;
	}

	void AssetResolver::addLayer(const fs::path& assetsDir)
	{
		Layer layer{ assetsDir, {} };
		std::vector<fs::path> packs;
		std::error_code ec;
		for (const auto& e : fs::directory_iterator(assetsDir, ec))
			if (e.is_regular_file() && toLowerAscii(utf8Path(e.path().extension())) == ".fpk")
				packs.push_back(e.path());
		std::ranges::sort(packs);
		for (const auto& p : packs)
			layer.archives.push_back(std::make_unique<FpkArchive>(p));
#if !defined(_WIN32) && !defined(__APPLE__)
		for (auto it = fs::recursive_directory_iterator(assetsDir, fs::directory_options::skip_permission_denied, ec);
			it != fs::recursive_directory_iterator(); it.increment(ec))
			if (!ec && it->is_regular_file())
				layer.files.try_emplace(makeAssetKey(utf8GenericPath(it->path().lexically_relative(assetsDir))), it->path());
#endif
		m_layers.push_back(std::move(layer));
		m_found->byKey.clear();
	}

	void AssetResolver::addArtPack(const fs::path& folder, std::vector<ArtPart> parts)
	{
		auto pack = std::make_unique<ArtPack>();
		pack->parts = std::move(parts);
		std::error_code ec;
		for (auto it = fs::recursive_directory_iterator(folder, fs::directory_options::skip_permission_denied, ec);
			!ec && it != fs::recursive_directory_iterator(); it.increment(ec))
		{
			std::error_code no;
			if (!it->is_regular_file(no))
				continue;
			const std::string ext = toLowerAscii(utf8Path(it->path().extension()));
			std::string key = makeAssetKey(utf8GenericPath(it->path().lexically_relative(folder)));
			constexpr std::string_view assets = "customassets/";
			if (key.starts_with(assets))
			{
				key.erase(0, assets.size());
				if (!(key.starts_with("art/") && (ext == ".dds" || ext == ".tga" || ext == ".nif")) &&
					!(key.starts_with("res/cursors/") && (ext == ".ani" || ext == ".cur")))
					continue;
			}
			else if (key != kArtTheme)
				continue;
			for (size_t i = 0; i < pack->parts.size() && i < 32; ++i)
				if (std::ranges::any_of(pack->parts[i].under, [&](const std::string& u) { return key.starts_with(u); }))
				{
					pack->there |= 1u << i;
					pack->files.try_emplace(std::move(key), ArtPack::File{ it->path(), 1u << i });
					break;
				}
		}
		m_art = std::move(pack);
	}

	uint32_t AssetResolver::artPartsThere() const { return m_art->there; }
	uint32_t AssetResolver::artParts() const { return m_art->on; }
	fs::path AssetResolver::artTheme() const
	{
		const auto f = m_art->files.find(std::string(kArtTheme));
		return f != m_art->files.end() && (f->second.part & m_art->on) ? f->second.path : fs::path();
	}
	const std::vector<ArtPart>& AssetResolver::artPackParts() const { return m_art->parts; }

	std::vector<std::string> AssetResolver::setArtParts(uint32_t parts) const
	{
		parts &= m_art->there;
		const uint32_t changed = m_art->on.exchange(parts) ^ parts;
		std::vector<std::string> keys;
		if (changed)
			for (const auto& [key, file] : m_art->files)
				if (file.part & changed)
					keys.push_back(key);
		return keys;
	}

	std::optional<AssetLocation> AssetResolver::locateKey(const std::string& key) const
	{
		if (key.empty())
			return std::nullopt;
		if (const uint32_t on = m_art->on; on && key != kArtTheme) // (that one is no asset: artTheme)
			if (const auto f = m_art->files.find(key); f != m_art->files.end() && (f->second.part & on))
				return AssetLocation{ key, 0, f->second.path, nullptr, nullptr };
		{
			std::lock_guard hold(m_found->lock);
			if (const auto f = m_found->byKey.find(key); f != m_found->byKey.end())
				return f->second;
		}
		std::optional<AssetLocation> found;
		for (size_t i = 0; i < m_layers.size() && !found; ++i)
		{
			const Layer& layer = m_layers[i];
#if !defined(_WIN32) && !defined(__APPLE__)
			if (const auto f = layer.files.find(key); f != layer.files.end())
				found = AssetLocation{ key, i, f->second, nullptr, nullptr };
#else
			if (const fs::path p = layer.root / fs::path(key); isFile(p))
				found = AssetLocation{ key, i, p, nullptr, nullptr };
#endif
			for (size_t a = 0; a < layer.archives.size() && !found; ++a)
				if (const auto* entry = layer.archives[a]->find(key))
					found = AssetLocation{ key, i, {}, layer.archives[a].get(), entry };
		}
		std::lock_guard hold(m_found->lock);
		return m_found->byKey.emplace(key, std::move(found)).first->second;
	}

	std::optional<AssetLocation> AssetResolver::locate(std::string_view relativePath) const
	{
		return locateKey(makeAssetKey(relativePath));
	}

	std::optional<AssetLocation> AssetResolver::locateFile(const fs::path& absolute) const
	{
		const fs::path abs = fs::absolute(absolute).lexically_normal();
		for (size_t i = 0; i < m_layers.size(); ++i)
		{
			const fs::path rel = abs.lexically_relative(fs::absolute(m_layers[i].root).lexically_normal());
			if (!rel.empty() && *rel.begin() != "..")
				return AssetLocation{ makeAssetKey(rel.generic_string()), i, abs, nullptr, nullptr };
		}
		return std::nullopt;
	}

	std::optional<AssetLocation> AssetResolver::locateTexture(const AssetLocation& model, std::string_view textureName) const
	{
		const std::string key = makeAssetKey(textureName);
		if (key.empty())
			return std::nullopt;

		std::vector<std::string> names{ key };
		if (!key.ends_with(".dds"))
			names.push_back(withExtension(key, ".dds"));

		// Shared texture folders found by nifscan's unresolved-texture analysis.
		static constexpr std::string_view kSearchDirs[] = { "art/shared/", "art/interface/teamcolor/", "art/terrain/plottextures/" };

		const std::string dir = parentKey(model.key);
		for (const auto& n : names)
			if (auto loc = locateKey(dir + fileNameKey(n)))
				return loc;
		for (const auto& n : names)
			if (auto loc = locateKey(n))
				return loc;
		for (const auto searchDir : kSearchDirs)
			for (const auto& n : names)
				if (auto loc = locateKey(std::string(searchDir) + fileNameKey(n)))
					return loc;
		return std::nullopt;
	}

	std::vector<std::byte> AssetResolver::read(const AssetLocation& loc) const
	{
		if (loc.archive)
			return loc.archive->read(*loc.entry);
		return readWholeFile(loc.file);
	}

	std::vector<AssetLocation> AssetResolver::list(std::string_view extension) const
	{
		const std::string ext = toLowerAscii(std::string(extension));
		std::map<std::string, AssetLocation> found;
		for (size_t i = 0; i < m_layers.size(); ++i)
		{
			const Layer& layer = m_layers[i];
			std::error_code ec;
			for (auto it = fs::recursive_directory_iterator(layer.root, fs::directory_options::skip_permission_denied, ec);
				it != fs::recursive_directory_iterator(); it.increment(ec))
			{
				if (ec || !it->is_regular_file() || toLowerAscii(utf8Path(it->path().extension())) != ext)
					continue;
				std::string key = makeAssetKey(utf8GenericPath(it->path().lexically_relative(layer.root)));
				found.try_emplace(key, AssetLocation{ key, i, it->path(), nullptr, nullptr });
			}
			for (const auto& archive : layer.archives)
				for (const auto& e : archive->entries())
				{
					std::string key = makeAssetKey(e.name);
					if (key.ends_with(ext))
						found.try_emplace(key, AssetLocation{ key, i, {}, archive.get(), &e });
				}
		}
		std::vector<AssetLocation> out;
		out.reserve(found.size());
		for (auto& [k, v] : found)
			out.push_back(std::move(v));
		return out;
	}

	std::vector<AssetLocation> AssetResolver::listByLayer(std::string_view extension) const
	{
		std::vector<AssetLocation> out = list(extension);
		std::ranges::stable_sort(out, [](const AssetLocation& a, const AssetLocation& b) { return a.layer > b.layer; });
		return out;
	}
}

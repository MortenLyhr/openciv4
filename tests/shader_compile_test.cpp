// Compiles every embedded HLSL shader entry point through FXC (D3DCompile) with the same
// shader models, macros, and optimization flags as Renderer::compile(), catching Windows
// DXBC-only compile errors (such as FXC loop-variable scoping) in CI.

#include <d3dcompiler.h>
#include <wrl/client.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>

using Microsoft::WRL::ComPtr;

namespace
{
	std::string readLiteral(const std::filesystem::path& root, const char* relPath, std::string_view name)
	{
		std::ifstream file(root / relPath, std::ios::binary);
		if (!file)
		{
			std::printf("FAILED: could not open %s\n", relPath);
			return {};
		}
		std::ostringstream ss;
		ss << file.rdbuf();
		const std::string text = ss.str();
		const std::string marker = std::string(name) + "[] = R\"hlsl(";
		constexpr std::string_view kClose = ")hlsl\"";
		const size_t start = text.find(marker);
		if (start == std::string::npos)
		{
			std::printf("FAILED: %s not found in %s\n", marker.c_str(), relPath);
			return {};
		}
		const size_t bodyStart = start + marker.size();
		const size_t end = text.find(kClose, bodyStart);
		if (end == std::string::npos)
		{
			std::printf("FAILED: )hlsl\" not found for %.*s in %s\n", int(name.size()), name.data(), relPath);
			return {};
		}
		return text.substr(bodyStart, end - bodyStart);
	}

	bool compileShader(const std::string& source, const char* name, const char* entry, bool vertex)
	{
		if (source.empty())
		{
			std::printf("FAILED: %s %s: empty shader source\n", name, entry);
			return false;
		}
		const D3D_SHADER_MACRO defines[] = { { "UNIFORMS", vertex ? "space1" : "space3" }, { nullptr, nullptr } };
		ComPtr<ID3DBlob> blob, errors;
		const HRESULT hr = D3DCompile(source.data(), source.size(), name, defines, nullptr, entry,
			vertex ? "vs_5_1" : "ps_5_1", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &blob, &errors);
		if (FAILED(hr))
		{
			const char* msg = errors ? static_cast<const char*>(errors->GetBufferPointer()) : "compile failed";
			std::printf("FAILED: %s %s: %s\n", name, entry, msg);
			return false;
		}
		return true;
	}
}

int main()
{
	const std::filesystem::path root(OC4_SOURCE_DIR);
	const std::string frame = readLiteral(root, "src/render/Renderer.h", "kFrameConstantsHlsl");
	const std::string modelBody = readLiteral(root, "src/render/Renderer.cpp", "kShaderBody");
	const std::string overlay = readLiteral(root, "src/render/Renderer.cpp", "kOverlayHlsl");
	const std::string terrainBody = readLiteral(root, "src/render/MapView.cpp", "kTerrainHlsl");
	const std::string waterBody = readLiteral(root, "src/render/MapView.cpp", "kWaterHlsl");
	if (frame.empty() || modelBody.empty() || overlay.empty() || terrainBody.empty() || waterBody.empty())
		return 1;

	const std::string model = frame + modelBody;
	const std::string terrain = frame + terrainBody;
	const std::string water = frame + waterBody;

	// Keep in sync with SOURCES / ENTRIES in tools/shaders/gen_msl.py.
	struct Entry
	{
		const std::string* source;
		const char* file;
		const char* entry;
		bool vertex;
	};
	const Entry entries[] = {
		{ &model, "model.hlsl", "VSMain", true },
		{ &model, "model.hlsl", "PSMain", false },
		{ &overlay, "overlay.hlsl", "VSOverlay", true },
		{ &overlay, "overlay.hlsl", "PSOverlay", false },
		{ &terrain, "terrain.hlsl", "VSTerrain", true },
		{ &terrain, "terrain.hlsl", "PSTerrain", false },
		{ &terrain, "terrain.hlsl", "VSBorder", true },
		{ &terrain, "terrain.hlsl", "PSBorder", false },
		{ &water, "water.hlsl", "VSWater", true },
		{ &water, "water.hlsl", "PSWater", false },
	};

	int failures = 0;
	for (const Entry& e : entries)
		if (!compileShader(*e.source, e.file, e.entry, e.vertex))
			++failures;

	if (failures == 0)
		std::printf("shader_compile: all %zu shaders compiled\n", std::size(entries));
	return failures == 0 ? 0 : 1;
}

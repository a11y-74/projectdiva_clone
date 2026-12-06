#pragma once
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Comfy::PortableDsc
{
	using AssetReadCallback = std::function<bool(std::string_view path, std::vector<uint8_t>& outBytes)>;

	enum class AssetLanguage : unsigned char
	{
		English = 0,
		Japanese = 1,
	};

	void SetDevRomRoot(std::string rootDirectory);
	const std::string& GetDevRomRoot();

	void SetAssetLanguage(AssetLanguage language);
	AssetLanguage GetAssetLanguage();

	void SetExternal2DRoots(std::string jpDirectory, std::string enDirectory);
	void SetAssetReader(AssetReadCallback callback);
	std::string ResolveAssetPath(std::string_view filePath);
}

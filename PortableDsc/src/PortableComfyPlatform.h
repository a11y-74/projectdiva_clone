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

	// General DivaModLoader / Mega Mix+ / Future Tone UI mod discovery helpers.
	bool IsModDisabledByConfig(std::string_view modRoot);
	bool IsBaseGameRomRoot(std::string_view modRoot);
	std::vector<std::string> CollectMod2DSearchDirs(std::string_view modRoot, AssetLanguage language);
	std::string FindMod2DFile(std::string_view modRoot, std::string_view relName, AssetLanguage language);
	std::string FindModRomFile(std::string_view modRoot, std::string_view relPath, AssetLanguage language);
}

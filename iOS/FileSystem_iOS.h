#pragma once
#include <string>
namespace Comfy::IOS {
std::string DocumentsPath();
std::string BundledPath(const char* relative);
bool PrepareDocuments();
// Resolves the user-supplied SEGA assets root inside Files -> Project Diva FT
// (Documents/Assets or Documents/). If a ZIP archive such as ProjectDivaFT_Assets.zip
// is found in Documents/Assets/ or Documents/ while assets are not yet extracted,
// automatically extracts it into Documents/Assets/.
std::string ResolveAssetsRoot();
bool HasRequiredAssets(const std::string& assetsRoot);
std::string MissingAssetsMessage();
}

#pragma once
#include <string>
namespace Comfy::IOS {
std::string DocumentsPath();
std::string BundledPath(const char* relative);
bool PrepareDocuments();
}

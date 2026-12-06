#include "UsmVideo.h"
#include <array>
#include <cassert>
#include <filesystem>
#include <fstream>
#include <vector>
int main() {
    namespace fs = std::filesystem;
    const auto src = fs::temp_directory_path() / "projectdiva-usm-test.usm";
    const auto out = fs::temp_directory_path() / "projectdiva-usm-test.ivf";
    fs::remove(src); fs::remove(out);
    const std::array<unsigned char, 45> ivf = {
        'D','K','I','F', 0,0, 32,0, 'V','P','9','0',
        128,2, 104,1, 30,0,0,0, 1,0,0,0, 1,0,0,0, 0,0,0,0,
        1,0,0,0, 0,0,0,0,0,0,0,0, 0
    };
    std::ofstream file(src, std::ios::binary);
    std::array<unsigned char, 32> crid {};
    crid[0]='C'; crid[1]='R'; crid[2]='I'; crid[3]='D';
    crid[7]=24; crid[9]=24;
    file.write(reinterpret_cast<const char*>(crid.data()), crid.size());
    std::array<unsigned char, 32> sfv {};
    sfv[0]='@'; sfv[1]='S'; sfv[2]='F'; sfv[3]='V';
    sfv[7]=24 + ivf.size(); sfv[9]=24;
    file.write(reinterpret_cast<const char*>(sfv.data()), sfv.size());
    file.write(reinterpret_cast<const char*>(ivf.data()), ivf.size());
    file.close();
    Comfy::IOS::IvfIndex index;
    std::string error;
    assert(Comfy::IOS::ExtractUsmIvf(src.string(), out.string(), index, error));
    assert(index.width == 640 && index.height == 360);
    assert(index.frames.size() == 1 && index.frames[0].keyframe);
    assert(index.frames[0].size == 1 && index.frames[0].seconds == 0);
    fs::remove(src); fs::remove(out);
}

#include "DivaA3DC.h"
#include "MobileTextureCache.h"
#include <cassert>

using namespace Comfy::Diva3D;

int main()
{
    // Equal alpha and different colour blocks formerly sampled the same bytes.
    std::vector<uint8_t> pixels(256 * 512, 0);
    auto key = [&]() { return HashTextureMipBytes(1, 256, 512, pixels.data(), pixels.size()); };
    const auto night = key();
    for (size_t i = 8; i < pixels.size(); i += 16)
        pixels[i] = 255;
    assert(key() != night);

    // Explicit zero must not inherit the stage's 220-unit depth range.
    const char track[] = "#A3DA__________\n"
        "fog.length=1\nfog.0.id=0\n"
        "fog.0.start=true\nfog.0.start.type=1\nfog.0.start.value=-1\n"
        "fog.0.end=true\nfog.0.end.type=0\n";
    A3DCFile anim;
    assert(anim.Parse(reinterpret_cast<const uint8_t*>(track), sizeof(track)-1));
    assert(anim.depthFog.start.Sample(0, 10) == -1);
    assert(anim.depthFog.end.Sample(0, 220) == 0);
    assert(anim.depthFog.density.Sample(0, 1) == 1);
}

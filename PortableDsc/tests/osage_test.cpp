#include "DivaMotion.h"
#include <cassert>

using namespace Comfy;
using namespace Comfy::Diva3D;

int main()
{
    DivaHumanoidRig::OsageChain lock;
    lock.isHair = true;
    lock.param.colis.resize(3);
    lock.ConfigureBodyContacts("j_tail_l");
    assert(lock.bodyContacts && lock.param.colis.size() == 3);
    lock.ConfigureBodyContacts("j_hair_f01");
    assert(lock.bodyContacts);
    DivaHumanoidRig::OsageChain cloth;
    cloth.skirt = true;
    cloth.param.colis.resize(3);
    cloth.ConfigureBodyContacts("j_skirt");
    assert(cloth.bodyContacts && cloth.param.colis.size() == 3);

    // Four frames, one node. Each axis skips directly to frame three.
    std::vector<u8> data(20);
    data[12] = 4;
    data[16] = 1;
    for (int axis = 0; axis < 3; ++axis)
        data.insert(data.end(), {3, 0, 4, 0, 0xf0, 0xff, 7, 0, 32, 0});
    OsagePlayback clip;
    assert(clip.Read(data.data(), data.size(), 1));
    for (const auto& axis : clip.nodes.front()) {
        assert(axis.Sample(-1) == -1);
        assert(std::abs(axis.Sample(1)) < 1e-6f);
        assert(axis.Sample(1.5f) == 0.5f);
        assert(axis.Sample(4) == 2);
    }
    assert(!OsagePlayback{}.Read(data.data(), data.size(), 2));
    for (size_t size = 0; size < data.size(); ++size)
        assert(!OsagePlayback{}.Read(data.data(), size, 1));
    data[26] = 9;
    assert(!OsagePlayback{}.Read(data.data(), data.size(), 1));
    data[26] = 1;
    assert(!OsagePlayback{}.Read(data.data(), data.size(), 1));

    OsageParent helper;
    helper.rotation.x = 0.25f;
    helper.AddDriver("= 5 n 0 v 5.n_momo_a_l_wj_cd_ex n 0.4 g * g min");
    helper.AddDriver("= 4 v 3.n_momo_a_r_wj_cd_ex n 0 g max");
    helper.AddDriver("= 3 v 5.unrecognized");
    helper.AddDriver("= 3 n 2 g +");
    assert(helper.drivers.size() == 2);
    vec3 thigh[] = {{0, 0, -0.5f}, {0.3f, 0, 0}};
    const auto angles = helper.Rotation(thigh);
    assert(angles.x == 0.25f && angles.y == 0.3f && angles.z == -0.2f);
    thigh[0].z = 0.5f;
    assert(helper.Rotation(thigh).z == 0);
}

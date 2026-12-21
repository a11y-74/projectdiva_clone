#include "OptionMenu.h"
#include "SettingsStore.h"
#include <cassert>

using namespace Comfy::PortableDsc;

int main() {
    using Menu = OptionMenu;
    PersistedSettings saved;
    auto& settings = saved.pause;
    int cursor = Menu::Sound;
    assert(!settings.megaMix && !settings.soundTheme && !settings.fpsLimit);
    assert(Menu::Move(cursor, -1) == 1);
    assert(Menu::Move(1, -1) == Menu::Visual && !Menu::Back(cursor));
    for (int group : {Menu::Sound, Menu::Display, Menu::Graphics}) {
        cursor = group;
        assert(Menu::Adjust(cursor, 1, settings));
        const int first = cursor;
        const auto page = Menu::For(cursor);
        assert(page.parent == group);
        for (int row = 0; row < page.count; ++row) {
            assert(cursor == page.ids[row]);
            assert(Menu::Move(Menu::Move(cursor, -1), 1) == cursor);
            cursor = Menu::Move(cursor, 1);
        }
        assert(cursor == first && Menu::Back(cursor) && cursor == group);
        assert(!Menu::Back(cursor));
    }
    cursor = Menu::Visual;
    Menu::Adjust(cursor, 1, settings);
    cursor = Menu::SoundTheme;
    Menu::Adjust(cursor, -1, settings);
    cursor = Menu::FrameRate;
    for (int limit : {30,60,90,120,144,0,30,60}) {
        Menu::Adjust(cursor, 1, settings);
        assert(settings.fpsLimit == limit);
    }
    auto path = std::filesystem::temp_directory_path() / "dsc-option-menu-test.ini";
    SettingsStore store(PathToUtf8(path));
    store.Save(saved);
    PersistedSettings restored;
    assert(store.Load(restored));
    assert(restored.pause.soundTheme == 2 && restored.pause.megaMix && restored.pause.fpsLimit == 60);
    std::filesystem::remove(path);
}

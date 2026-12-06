#pragma once
#include <memory>
#include <string>
#include <vector>
namespace Comfy::IOS {
struct SongChoice {
    std::string title, chart, audio, video;
    int difficulty = 3;
    int pvId = -1;
    std::string artworkRoot;
    float rating = -1.0f;
    // Optional guide vocal variants from the mod pack. audio above always
    // holds the original track; SelectedSong() swaps in the active variant.
    std::vector<std::string> alternateAudio;
    std::vector<std::string> alternateNames;
};
struct GameOffsets { double song = 0, movie = 0, duration = 0; };
struct RuntimeCommand { int type = 0; bool flag = false; double time = 0; };
struct RuntimeSound { std::string name; float volume = 1; };
class GameRuntime {
public:
    GameRuntime();
    ~GameRuntime();
    bool Initialize(const std::string& bundle, const std::string& documents, std::string& error);
    void Resize(int width, int height, float safeLeft = 0, float safeRight = 0,
                float safeTop = 0, float safeBottom = 0);
    std::vector<SongChoice> Songs() const;
    SongChoice SelectedSong() const;
    void MenuAction(int action);
    // Mirrors the Android port's menu touch result codes:
    // 1 = start, 2 = song selected, 3 = difficulty, 4 = menu action,
    // 5 = back, 6 = alternate vocal, 7 = title accepted, 9 = game files.
    int MenuTouch(float virtualX, float virtualY);
    void MenuScroll(int steps);
    void MenuBack();
    // Presents the AET loading screen for the current selection.
    void SetLoading();
    // Leaves the loading screen and starts rendering/judging the chart.
    void EndLoading();
    bool LoadingScreen() const;
    // True once after the PlayStation Store entry in the main menu was used.
    bool TakeOpenDocumentsRequest();
    bool Start(const SongChoice& song, GameOffsets& offsets, std::string& error);
    void Update(double chartTime, double dt);
    void Draw(bool drawBackground);
    void Pause();
    void Resume();
    void Retry();
    void Stop();
    void Press(int id, int flags, double chartTime);
    void Release(int id, double chartTime);
    void Touch(float virtualX, float virtualY, int id, bool began, double chartTime);
    void Slide(int id, bool right, double chartTime);
    std::vector<RuntimeCommand> Commands();
    std::vector<RuntimeSound> Sounds();
    int ExitRequest();
    bool Playing() const;
    bool Paused() const;
    bool Finished() const;
    // False after a Bad/Awful hit so the guide vocal mutes like the arcade.
    bool VocalsActive() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}

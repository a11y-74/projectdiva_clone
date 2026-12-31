#pragma once
#include "PlaySession.h"
#include <array>
#include <memory>
#include <string>
#include <vector>
namespace Comfy::IOS {
struct SongChoice {
    std::string title, chart, basePvScript, audio, video;
    int difficulty = 3;
    int playStyle = 0; // 0=Arcade, 1=Console, 2=Mixed
    int pvId = -1;
    std::string artworkRoot;
    float rating = -1.0f;
    int performerCount = 1;
    std::array<std::string, 3> performerChara { "MIK", "", "" };
    std::array<int, 3> performerCostume { 1, 1, 1 };
    // Optional guide vocal variants from the mod pack. audio above always
    // holds the original track; SelectedSong() swaps in the active variant.
    std::vector<std::string> alternateAudio;
    std::vector<std::string> alternateNames;
    bool movieOnly = false;
};
struct GameOffsets { double song = 0, movie = 0, duration = 0; };
struct RuntimeCommand { int type = 0; bool flag = false; double time = 0; };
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
    // Same directional, confirm and back actions for the pause and result screens.
    void PlayMenuAction(int action);
    // Mirrors the Android port's menu touch result codes:
    // 1 = start, 2 = song selected, 3 = difficulty, 4 = menu action,
    // 5 = back, 6 = alternate vocal, 7 = title accepted, 9 = game files.
    int MenuTouch(float virtualX, float virtualY);
    bool MenuPointerDown(float virtualX, float virtualY);
    void MenuPointerMove(float virtualX, float virtualY);
    bool MenuPointerUp();
    bool IsModDragging() const;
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
    void Press(int id, int flags, double chartTime, uint16_t classicMask = 0);
    void Release(int id, double chartTime);
    // Returns 1 if a button/pause/menu was hit, 2 if slide-eligible touch, 0 otherwise.
    int Touch(float virtualX, float virtualY, int id, bool began, double chartTime);
    void Slide(int id, bool right, double chartTime);
    bool ClassicControlsEnabled() const;
    void SetStandardModeForGamepad();
    void TriggerBindInput(int triggerIndex, bool pressed, double chartTime);
    std::vector<RuntimeCommand> Commands();
    // Raw engine sound events; the host mixes them through ButtonAudio so
    // volumes, slide/chain sound selection and fades match the arcade.
    std::vector<PortableDsc::SoundEvent> TakeSoundEvents();
    int ExitRequest();
    bool Playing() const;
    bool Paused() const;
    bool Finished() const;
    bool ResultFailed() const;
    // False after a Bad/Awful hit so the guide vocal mutes like the arcade.
    bool VocalsActive() const;
    // 0 = title, 1 = main menu, 2 = song select, 3 = options, 4 = loading.
    int Screen() const;
    // OGG path of the highlighted song; empty when nothing is highlighted.
    std::string PreviewAudio() const;
    // Current button / SE volumes as 0..1, from the in-game settings.
    float ButtonVolume() const;
    float SeVolume() const;
    double TimingOffsetSeconds() const;
    void SetHitSoundNames(std::vector<std::string> names);
    int HitSoundIndex() const;
    void SetSlideNames(std::vector<std::string> slides,std::vector<std::string> chains);
    int SlideIndex() const;
    int ChainIndex() const;
    bool TakePreview(PortableDsc::SoundEvent& event);
    int VideoScaling() const;
    int SoundTheme() const;
    int FpsLimit() const;
    bool Using3DPv() const;
    bool WillPlay3DPv(const SongChoice& song, bool allowCrossRootFallback = false) const;
    void SetExternalVideoActive(bool active);
    bool TakeRefreshModsRequest();
    bool TakeOpenStoreRequest();
    void SetSongAudioDuration(double endChartTimeSeconds);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}

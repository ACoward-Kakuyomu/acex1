#pragma once

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <filesystem>
#include <cstdint>
#include "localization.h"
#include "model.h"

struct SDL_Window;

namespace acex1::frontend {

enum MenuCommand : unsigned {
    NoCommand = 0,
    MountA = 1000, EjectA, SaveA, MountB, EjectB, SaveB,
    MountTape, EjectTape, StopTape, PlayTape, ForwardTape, RewindTape,
    ModelX1, ModelTurbo, ModelTurboZ, Reset, FullSpeed, Fullscreen, ExitFullscreen, IntegerScale, FitToScreen, About
};

enum class MediaDialog { OpenDisk, SaveDisk, OpenTape };

class WindowsMenu {
public:
    WindowsMenu(SDL_Window* window, Language language);
    ~WindowsMenu();
    WindowsMenu(const WindowsMenu&) = delete;
    WindowsMenu& operator=(const WindowsMenu&) = delete;
    MenuCommand takeCommand();
    std::uint64_t takeResumeTime();
    void selectModel(Model model);
    void setFullSpeed(bool enabled);
    void setFullscreen(SDL_Window* window, bool enabled);
    MenuCommand showFullscreenMenu(bool fit);
    void showAbout() const;
    std::filesystem::path chooseFile(MediaDialog dialog) const;
    void reportError(const std::runtime_error& error) const;

private:
    std::wstring label(Message message) const;
    static LRESULT CALLBACK message(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
    HWND window_;
    Language language_;
    HMENU bar_ = nullptr;
    unsigned pending_ = 0;
    std::uint64_t resumedAt_ = 0;
};

} // namespace acex1::frontend

#endif

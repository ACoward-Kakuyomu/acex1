#include "windows_menu.h"
#include "windows_resources.h"

#include <SDL3/SDL.h>
#include <commctrl.h>
#include <commdlg.h>

#include <array>
#include <format>
#include <memory>
#include <string_view>
#include <utility>

namespace acex1::frontend {
namespace {

std::wstring utf16(std::string_view value)
{
    if (value.empty()) return {};
    const auto size = static_cast<int>(value.size());
    const auto length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, nullptr, 0);
    if (length == 0) throw UiError(Message::InvalidUiText);
    std::wstring wide(length, L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), size, wide.data(), length);
    return wide;
}

struct AboutText {
    std::wstring title;
    std::wstring description;
    std::wstring version;
};

} // namespace

std::wstring WindowsMenu::label(Message message) const
{
    return utf16(text(language_, message));
}

LRESULT CALLBACK WindowsMenu::message(HWND window, UINT kind, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR, DWORD_PTR context)
{
    auto& menu = *reinterpret_cast<WindowsMenu*>(context);
    if (kind == WM_COMMAND && !HIWORD(wParam) && !lParam && LOWORD(wParam) >= MountA && LOWORD(wParam) <= About) {
        menu.pending_ = LOWORD(wParam);
        return 0;
    }
    if (kind == WM_EXITMENULOOP && !wParam) menu.resumedAt_ = SDL_GetTicksNS();
    return DefSubclassProc(window, kind, wParam, lParam);
}

WindowsMenu::WindowsMenu(SDL_Window* window, Language language)
    : window_(static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(window),
                                                     SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr))),
      language_(language)
{
    if (!window_) return; // SDL dummy driver
    using Menu = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;
    Menu bar(CreateMenu(), DestroyMenu);
    if (!bar) throw UiError(Message::MenuError);
    const auto add = [&](Message title, unsigned first, std::initializer_list<Message> labels) {
        Menu popup(CreatePopupMenu(), DestroyMenu);
        if (!popup) throw UiError(Message::MenuError);
        for (const auto item : labels) {
            if (!AppendMenuW(popup.get(), MF_STRING, first++, label(item).c_str())) {
                throw UiError(Message::MenuError);
            }
        }
        if (!AppendMenuW(bar.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(popup.get()), label(title).c_str())) {
            throw UiError(Message::MenuError);
        }
        popup.release();
    };
    add(Message::Drive0, MountA, {Message::MountDisk, Message::Eject, Message::SaveDisk});
    add(Message::Drive1, MountB, {Message::MountDisk, Message::Eject, Message::SaveDisk});
    add(Message::Tape, MountTape, {Message::MountTape, Message::Eject, Message::Stop, Message::Play,
                                  Message::Forward, Message::Rewind});
    add(Message::System, ModelX1, {Message::ModelX1, Message::ModelTurbo, Message::ModelTurboZ, Message::Reset,
                                  Message::FullSpeed});
    add(Message::View, Fullscreen, {Message::Fullscreen});
    add(Message::Help, About, {Message::AboutMenu});
    if (!SetMenu(window_, bar.get())) throw UiError(Message::MenuError);
    if (!SetWindowSubclass(window_, message, 1, reinterpret_cast<DWORD_PTR>(this))) {
        SetMenu(window_, nullptr);
        throw UiError(Message::MenuError);
    }
    bar_ = bar.release();
}

WindowsMenu::~WindowsMenu()
{
    if (bar_) {
        RemoveWindowSubclass(window_, message, 1);
        SetMenu(window_, nullptr);
        DestroyMenu(bar_);
    }
}

MenuCommand WindowsMenu::takeCommand()
{
    return static_cast<MenuCommand>(std::exchange(pending_, 0));
}

std::uint64_t WindowsMenu::takeResumeTime()
{
    return std::exchange(resumedAt_, 0);
}

void WindowsMenu::selectModel(Model model)
{
    if (bar_) CheckMenuRadioItem(GetSubMenu(bar_, 3), ModelX1, ModelTurboZ,
                                 ModelX1 + static_cast<unsigned>(model), MF_BYCOMMAND);
}

void WindowsMenu::setFullSpeed(bool enabled)
{
    if (bar_) CheckMenuItem(GetSubMenu(bar_, 3), FullSpeed, MF_BYCOMMAND | (enabled ? MF_CHECKED : MF_UNCHECKED));
}

void WindowsMenu::setFullscreen(SDL_Window* window, bool enabled)
{
    if (window_ && !enabled && !SetMenu(window_, bar_)) throw UiError(Message::MenuError);
    if (!SDL_SetWindowFullscreen(window, enabled)) {
        if (window_ && !enabled) SetMenu(window_, nullptr);
        throw UiError(Message::DisplayModeError, SDL_GetError());
    }
    if (window_ && enabled && !SetMenu(window_, nullptr)) {
        SDL_SetWindowFullscreen(window, false);
        throw UiError(Message::MenuError);
    }
    if (!SDL_SyncWindow(window)) throw UiError(Message::DisplayModeError, SDL_GetError());
}

MenuCommand WindowsMenu::showFullscreenMenu(bool fit)
{
    if (!bar_) return NoCommand;
    using Menu = std::unique_ptr<std::remove_pointer_t<HMENU>, decltype(&DestroyMenu)>;
    Menu popup(CreatePopupMenu(), DestroyMenu);
    POINT cursor{};
    if (!popup || !GetCursorPos(&cursor) ||
        !AppendMenuW(popup.get(), MF_STRING, ExitFullscreen, label(Message::ExitFullscreen).c_str()) ||
        !AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr) ||
        !AppendMenuW(popup.get(), MF_STRING, IntegerScale, label(Message::IntegerScale).c_str()) ||
        !AppendMenuW(popup.get(), MF_STRING, FitToScreen, label(Message::FitToScreen).c_str()) ||
        !CheckMenuRadioItem(popup.get(), IntegerScale, FitToScreen, fit ? FitToScreen : IntegerScale, MF_BYCOMMAND) ||
        !AppendMenuW(popup.get(), MF_STRING, About, label(Message::AboutPopup).c_str()) ||
        !AppendMenuW(popup.get(), MF_SEPARATOR, 0, nullptr)) {
        throw UiError(Message::FullscreenMenuError);
    }
    const std::array labels{label(Message::PopupDrive0), label(Message::PopupDrive1),
                            label(Message::PopupTape), label(Message::PopupSystem)};
    const auto first = GetMenuItemCount(popup.get());
    int attached = 0;
    for (const auto& item : labels) {
        const auto submenu = GetSubMenu(bar_, attached);
        if (!AppendMenuW(popup.get(), MF_POPUP, reinterpret_cast<UINT_PTR>(submenu), item.c_str())) break;
        ++attached;
    }
    const bool complete = attached == static_cast<int>(labels.size());
    const auto selected = complete ? TrackPopupMenuEx(popup.get(), TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                                                       cursor.x, cursor.y, window_, nullptr) : 0;
    // The shared submenus stay owned by the windowed menu bar.
    while (attached > 0) RemoveMenu(popup.get(), first + --attached, MF_BYPOSITION);
    if (!complete) throw UiError(Message::FullscreenMenuError);
    return static_cast<MenuCommand>(selected);
}

void WindowsMenu::showAbout() const
{
    const std::string_view version = ACEX1_VERSION;
    const AboutText strings{label(Message::AboutTitle), label(Message::ProductDescription),
                            utf16(std::vformat(text(language_, Message::Version), std::make_format_args(version)))};
    const auto dialog = [](HWND window, UINT message, WPARAM command, LPARAM data) -> INT_PTR {
        if (message == WM_INITDIALOG) {
            const auto& about = *reinterpret_cast<const AboutText*>(data);
            SetWindowTextW(window, about.title.c_str());
            SetDlgItemTextW(window, ACEX1_ABOUT_DESCRIPTION_ID, about.description.c_str());
            SetDlgItemTextW(window, ACEX1_ABOUT_VERSION_ID, about.version.c_str());
            return TRUE;
        }
        if (message == WM_CLOSE ||
            (message == WM_COMMAND && (LOWORD(command) == IDOK || LOWORD(command) == IDCANCEL))) {
            EndDialog(window, 0);
            return TRUE;
        }
        return FALSE;
    };
    if (DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(ACEX1_ABOUT_ID), window_, dialog,
                        reinterpret_cast<LPARAM>(&strings)) == -1) {
        throw UiError(Message::AboutError);
    }
}

std::filesystem::path WindowsMenu::chooseFile(MediaDialog dialog) const
{
    struct Filter {
        Message label;
        const wchar_t* pattern;
        const wchar_t* extension;
    };
    constexpr Filter filters[]{
        {Message::DiskFiles, L"*.d88;*.d77;*.2d", L"d88"},
        {Message::D88Files, L"*.d88", L"d88"},
        {Message::TapeFiles, L"*.tap", L"tap"},
    };
    const auto& selection = filters[static_cast<unsigned>(dialog)];
    auto filter = label(selection.label);
    filter.append(1, L'\0').append(selection.pattern).append(1, L'\0');
    filter.append(label(Message::AllFiles)).append(L"\0*.*\0", 5);
    const bool save = dialog == MediaDialog::SaveDisk;
    std::array<wchar_t, 32768> name{};
    OPENFILENAMEW options{};
    options.lStructSize = sizeof(options);
    options.hwndOwner = window_;
    options.lpstrFilter = filter.c_str();
    options.lpstrFile = name.data();
    options.nMaxFile = static_cast<DWORD>(name.size());
    options.lpstrDefExt = selection.extension;
    options.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | (save ? 0 : OFN_FILEMUSTEXIST);
    if (save ? GetSaveFileNameW(&options) : GetOpenFileNameW(&options)) return name.data();
    if (CommDlgExtendedError()) throw UiError(Message::FileDialogError);
    return {};
}

void WindowsMenu::reportError(const std::runtime_error& error) const
{
    MessageBoxW(window_, utf16(errorText(language_, error)).c_str(), L"acex1", MB_OK | MB_ICONERROR);
}

} // namespace acex1::frontend

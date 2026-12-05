#include "disk_files.h"
#include "host_clock.h"
#include "localization.h"
#include "rom_files.h"
#include "sdl_input.h"
#include "settings.h"
#include "windows_menu.h"

#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <format>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>

#ifdef _WIN32
#include "windows_resources.h"
#include <shellapi.h>
#endif

namespace {

using namespace acex1;
using namespace acex1::frontend;

Language selectLanguage()
{
    int count = 0;
    auto** locales = SDL_GetPreferredLocales(&count);
    auto selected = Language::English;
    for (int i = 0; locales && i < count; ++i) {
        const std::string_view language = locales[i]->language;
        if (language == "ja" || language == "en") {
            selected = language == "ja" ? Language::Japanese : Language::English;
            break;
        }
    }
    SDL_free(locales);
    return selected;
}

void requireSdl(bool success, Message message, const char* action)
{
    if (!success) {
        throw UiError(message, std::string(action) + ": " + SDL_GetError());
    }
}

void reportDiagnostic(const char* title, const char* message, Uint32 flags, SDL_Window* owner = nullptr)
{
#ifdef _WIN32
    const auto output = GetStdHandle(STD_ERROR_HANDLE);
    const std::string line = std::string(message) + '\n';
    DWORD written = 0;
    if (output && output != INVALID_HANDLE_VALUE &&
        WriteFile(output, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
        written == line.size()) {
        return;
    }
    SDL_ShowSimpleMessageBox(flags, title, message, owner);
#else
    std::cerr << message << '\n';
#endif
}

void runWindow(const Settings& settings, Language language)
{
    const auto rom = loadIpl(settings.ipl);
    if (settings.font.empty()) throw UiError(Message::ExpectedDefaultFont);
    const auto font = loadFont(settings.font);
    const auto tallFont = settings.font16.empty() ? std::optional<FontRom16>{} :
        std::optional(loadFont16(settings.font16));
    const auto kanji = loadKanji(settings.kanjiDirectory, settings.font1616);
    auto model = settings.model;
    auto machine = std::make_unique<Machine>(rom, font, model, tallFont, kanji);
    for (unsigned drive = 0; drive < settings.disks.size(); ++drive) {
        if (!settings.disks[drive].empty()) {
            mountDiskFile(*machine, settings.disks[drive], 1, drive);
        }
    }
    if (!settings.tape.empty()) mountTapeFile(*machine, settings.tape);

#ifdef _WIN32
    const auto icon = std::to_string(ACEX1_ICON_ID);
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, icon.c_str());
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, icon.c_str());
#endif
    requireSdl(SDL_Init(SDL_INIT_VIDEO), Message::VideoError, "Cannot initialize SDL video");
    struct Session {
        ~Session() { SDL_Quit(); }
    } session;
    requireSdl(SDL_InitSubSystem(SDL_INIT_GAMEPAD), Message::GamepadError, "Cannot initialize SDL gamepads");
    Gamepads gamepads;
    gamepads.refresh();
    const std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
        SDL_CreateWindow("acex1", 960, 600, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY),
        SDL_DestroyWindow);
    requireSdl(bool(window), Message::WindowError, "Cannot create window");
#ifdef _WIN32
    WindowsMenu menu(window.get(), language);
    menu.selectModel(model);
#endif
    const std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
        SDL_CreateRenderer(window.get(), nullptr), SDL_DestroyRenderer);
    requireSdl(bool(renderer), Message::VideoError, "Cannot create renderer");
    requireSdl(SDL_SetRenderLogicalPresentation(renderer.get(), VideoFrame::width, VideoFrame::highResolutionHeight,
                                                SDL_LOGICAL_PRESENTATION_LETTERBOX),
               Message::VideoError, "Cannot set logical display size");
    requireSdl(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255), Message::VideoError, "Cannot set background");
    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> texture(nullptr, SDL_DestroyTexture);
    int textureHeight = 0;

    const SDL_AudioSpec pcmSpec{SDL_AUDIO_S16, 2, Sound::sampleRate};
    const std::unique_ptr<SDL_AudioStream, decltype(&SDL_DestroyAudioStream)> audio(
        SDL_InitSubSystem(SDL_INIT_AUDIO)
            ? SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &pcmSpec, nullptr, nullptr)
            : nullptr,
        SDL_DestroyAudioStream);
    if (!audio) {
        const auto message = UiError(Message::AudioUnavailable, SDL_GetError()).localized(language);
        reportDiagnostic(text(language, Message::AudioTitle), message.c_str(), SDL_MESSAGEBOX_WARNING, window.get());
    }
    std::vector<PcmFrame> pcm;
    const auto runTo = [&](Tick tick) { machine->runUntil(tick, {}, audio ? &pcm : nullptr); };
    constexpr int frameBytes = sizeof(PcmFrame);
    static_assert(frameBytes == 4);
    constexpr int maxAudioBytes = Sound::sampleRate * frameBytes * 120 / 1000;
    int fastAudioBytes = frameBytes;
    constexpr Tick fastChunk = Machine::clockHz / 250;
    constexpr std::uint64_t frameInterval = 1'000'000'000 / 60;
    bool playing = false;
    bool fullSpeed = false;
#ifdef _WIN32
    bool fitFullscreen = false;
#endif
    std::uint64_t nextFrame = 0;
    std::uint64_t speedSampleTime = 0;
    Tick speedSampleTick = 0;
    std::uint64_t discardInputBefore = 0;

    HostClock clock(SDL_GetTicksNS());
    VideoFrame frame;
    Keyboard keyboard;
    const auto releaseInput = [&] {
        keyboard = {};
        machine->setKey({});
        gamepads.sample(*machine, false);
    };
    const auto restart = [&](Model selected) {
        auto replacement = std::make_unique<Machine>(rom, font, selected, tallFont, kanji);
        if (!machine->moveMediaTo(*replacement)) {
            throw UiError(Message::Eject2HD);
        }
        machine = std::move(replacement);
        model = selected;
        nextFrame = 0;
        releaseInput();
    };
    const auto resetAudio = [&] {
        pcm.clear();
        if (audio && playing) requireSdl(SDL_PauseAudioStreamDevice(audio.get()), Message::AudioError, "Cannot pause playback");
        if (audio) requireSdl(SDL_ClearAudioStream(audio.get()), Message::AudioError, "Cannot clear playback queue");
        playing = false;
    };
    const auto rebaseClock = [&](std::uint64_t time) {
        clock = HostClock(time, machine->now());
        speedSampleTime = time;
        speedSampleTick = machine->now();
    };
    for (;;) {
        SDL_PumpEvents();
#ifdef _WIN32
        if (const auto resumedAt = menu.takeResumeTime()) {
            rebaseClock(resumedAt);
            discardInputBefore = resumedAt;
            releaseInput();
            resetAudio();
        }
        bool popup = false;
#endif
        if (!fullSpeed) clock.advance(SDL_GetTicksNS());
        bool toggleSpeed = false;
        bool hardReset = false;
        bool gamepadsChanged = false;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                return;
            }
            if (event.type == SDL_EVENT_RENDER_DEVICE_RESET) {
                texture.reset();
                nextFrame = 0;
            }
            if (event.type == SDL_EVENT_GAMEPAD_ADDED || event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                gamepadsChanged = true;
            }
#ifdef _WIN32
            if (event.type == SDL_EVENT_MOUSE_BUTTON_UP && event.button.button == SDL_BUTTON_RIGHT &&
                (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_FULLSCREEN)) {
                popup = true;
                continue;
            }
#endif
            if (event.common.timestamp < discardInputBefore) continue;
            if (event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                if (!fullSpeed) runTo(clock.tickAt(event.common.timestamp));
                releaseInput();
            } else if ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
                       !event.key.repeat) {
                if (!fullSpeed) runTo(clock.tickAt(event.key.timestamp));
                if (event.key.scancode == SDL_SCANCODE_F12) {
                    if (event.key.down) toggleSpeed = !toggleSpeed;
                    continue;
                }
                if (event.key.scancode == SDL_SCANCODE_END) {
                    if (event.key.down) hardReset = true;
                    continue;
                }
                machine->setKey(keyboard.update(event.key));
            }
        }
        if (!fullSpeed) {
            runTo(clock.endTick());
            clock.finish();
        }
#ifdef _WIN32
        auto command = menu.takeCommand();
        if (command || popup) {
            resetAudio();
            releaseInput();
            requireSdl(SDL_ShowCursor(), Message::WindowError, "Cannot show cursor for menus");
            try {
                if (popup) command = menu.showFullscreenMenu(fitFullscreen);
                const unsigned drive = command >= MountB && command <= SaveB ? 1 : 0;
                switch (command) {
                case NoCommand:
                    break;
                case MountA:
                case MountB:
                    if (const auto file = menu.chooseFile(MediaDialog::OpenDisk); !file.empty()) {
                        mountDiskFile(*machine, file, 1, drive);
                    }
                    break;
                case EjectA:
                case EjectB:
                    machine->ejectDisk(drive);
                    break;
                case SaveA:
                case SaveB:
                    if (const auto file = menu.chooseFile(MediaDialog::SaveDisk); !file.empty()) {
                        saveDiskCopy(*machine, file, drive);
                    }
                    break;
                case MountTape:
                    if (const auto file = menu.chooseFile(MediaDialog::OpenTape); !file.empty()) {
                        mountTapeFile(*machine, file);
                    }
                    break;
                case EjectTape:
                case StopTape:
                case PlayTape:
                case ForwardTape:
                case RewindTape:
                    machine->tapeCommand(static_cast<std::uint8_t>(command - EjectTape));
                    break;
                case ModelX1:
                case ModelTurbo:
                case ModelTurboZ: {
                    const auto selected = static_cast<Model>(command - ModelX1);
                    if (selected == model) break;
                    restart(selected);
                    menu.selectModel(model);
                    break;
                }
                case Reset:
                    hardReset = true;
                    break;
                case FullSpeed:
                    toggleSpeed = !toggleSpeed;
                    break;
                case About:
                    menu.showAbout();
                    break;
                case Fullscreen:
                case ExitFullscreen:
                case IntegerScale:
                case FitToScreen: {
                    if (command == Fullscreen || command == ExitFullscreen) {
                        menu.setFullscreen(window.get(), command == Fullscreen);
                    } else {
                        fitFullscreen = command == FitToScreen;
                    }
                    const bool fullscreen = SDL_GetWindowFlags(window.get()) & SDL_WINDOW_FULLSCREEN;
                    requireSdl(SDL_SetRenderLogicalPresentation(renderer.get(), VideoFrame::width,
                        VideoFrame::highResolutionHeight, fullscreen && !fitFullscreen ?
                        SDL_LOGICAL_PRESENTATION_INTEGER_SCALE : SDL_LOGICAL_PRESENTATION_LETTERBOX),
                        Message::VideoError, "Cannot set fullscreen scaling");
                    texture.reset();
                    nextFrame = 0;
                    break;
                }
                }
            } catch (const std::runtime_error& error) {
                menu.reportError(error);
            }
            discardInputBefore = SDL_GetTicksNS();
            rebaseClock(discardInputBefore);
        }
        constexpr auto cursorHidden = SDL_WINDOW_FULLSCREEN | SDL_WINDOW_INPUT_FOCUS | SDL_WINDOW_MOUSE_FOCUS;
        const bool showCursor = (SDL_GetWindowFlags(window.get()) & cursorHidden) != cursorHidden;
        if (SDL_CursorVisible() != showCursor) {
            requireSdl(showCursor ? SDL_ShowCursor() : SDL_HideCursor(), Message::WindowError, "Cannot change cursor visibility");
        }
#endif
        if (hardReset) {
            restart(model);
            resetAudio();
            rebaseClock(SDL_GetTicksNS());
        }
        if (toggleSpeed) {
            fullSpeed = !fullSpeed;
            if (audio && fullSpeed) {
                SDL_AudioSpec playback{};
                int periodFrames = 0;
                requireSdl(SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(audio.get()), &playback, &periodFrames),
                           Message::AudioError, "Cannot query playback period");
                if (periodFrames <= 0 || playback.freq <= 0) {
                    throw UiError(Message::AudioError, "Invalid playback period");
                }
                const auto inputFrames = std::int64_t(periodFrames) * Sound::sampleRate / playback.freq;
                fastAudioBytes = static_cast<int>(std::clamp<std::int64_t>(inputFrames, 1, maxAudioBytes / frameBytes)) *
                    frameBytes;
            }
#ifdef _WIN32
            menu.setFullSpeed(fullSpeed);
#endif
            resetAudio();
            rebaseClock(SDL_GetTicksNS());
            requireSdl(SDL_SetWindowTitle(window.get(), fullSpeed ? text(language, Message::FullSpeedTitle) : "acex1"),
                       Message::WindowError, "Cannot set window title");
        }
        if (gamepadsChanged) gamepads.refresh();
        gamepads.sample(*machine, SDL_GetWindowFlags(window.get()) & SDL_WINDOW_INPUT_FOCUS);
        if (fullSpeed && !hardReset && !toggleSpeed) runTo(machine->now() + fastChunk);
        const auto now = SDL_GetTicksNS();
        if (fullSpeed && now - speedSampleTime >= 500'000'000) {
            const auto ratio = static_cast<double>(machine->now() - speedSampleTick) * 1'000'000'000 /
                (static_cast<double>(now - speedSampleTime) * Machine::clockHz);
            const auto title = std::vformat(text(language, Message::FullSpeedRatio), std::make_format_args(ratio));
            requireSdl(SDL_SetWindowTitle(window.get(), title.c_str()),
                       Message::WindowError, "Cannot set full speed ratio");
            speedSampleTime = now;
            speedSampleTick = machine->now();
        }
        if (audio) {
            const auto queued = SDL_GetAudioStreamQueued(audio.get());
            requireSdl(queued >= 0, Message::AudioError, "Cannot query playback queue");
            const auto limit = fullSpeed ? fastAudioBytes : maxAudioBytes;
            const auto frames = std::min<int>(static_cast<int>(pcm.size()), std::max(0, limit - queued) / frameBytes);
            if (frames > 0) {
                requireSdl(SDL_PutAudioStreamData(audio.get(), pcm.data(), frames * frameBytes),
                           Message::AudioError, "Cannot queue PCM");
            }
            const auto threshold = fullSpeed ? fastAudioBytes : Sound::sampleRate * frameBytes / 20;
            if (!playing && queued + frames * frameBytes >= threshold) {
                requireSdl(SDL_ResumeAudioStreamDevice(audio.get()), Message::AudioError, "Cannot start playback");
                playing = true;
            }
            pcm.clear();
        }
        if (now < nextFrame) {
            if (!fullSpeed) SDL_Delay(1);
            continue;
        }
        nextFrame = now + frameInterval;
        machine->renderFrame(frame);
        if (!texture || textureHeight != frame.height) {
            texture.reset(SDL_CreateTexture(renderer.get(), SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING,
                                            VideoFrame::width, frame.height));
            requireSdl(bool(texture), Message::VideoError, "Cannot create frame texture");
            auto scale = SDL_SCALEMODE_NEAREST;
#ifdef _WIN32
            if (fitFullscreen && (SDL_GetWindowFlags(window.get()) & SDL_WINDOW_FULLSCREEN)) {
                scale = SDL_SCALEMODE_PIXELART;
            }
#endif
            requireSdl(SDL_SetTextureScaleMode(texture.get(), scale), Message::VideoError, "Cannot set frame scaling");
            textureHeight = frame.height;
        }
        requireSdl(SDL_UpdateTexture(texture.get(), nullptr, frame.pixels.data(),
                                    VideoFrame::width * sizeof(frame.pixels[0])), Message::VideoError, "Cannot upload frame");
        requireSdl(SDL_RenderClear(renderer.get()), Message::VideoError, "Cannot clear frame");
        requireSdl(SDL_RenderTexture(renderer.get(), texture.get(), nullptr, nullptr), Message::VideoError, "Cannot draw frame");
        requireSdl(SDL_RenderPresent(renderer.get()), Message::VideoError, "Cannot present frame");
    }
}

#ifdef _WIN32
int appMain(int argc, wchar_t* argv[])
#else
int appMain(int argc, char* argv[])
#endif
{
    const auto automaticLanguage = selectLanguage();
    auto language = automaticLanguage;
    const auto usage = [&] {
        const auto message = std::string(text(language, Message::Usage)) +
            " [--lang auto|ja|en] [--ipl <IPL image>] [--font0808 <8x8 font image>] "
            "[--drive <image.d88|image.2d>] [--drive1 <image.d88|image.2d>] "
            "[--x1|--turbo|--turbo-z] [--font16 <8x16 font image>] [--tape <image.tap>] "
            "[--kanji-dir <ROM directory>] [--font1616 <16x16 font image>]";
        reportDiagnostic(text(language, Message::CommandLineTitle), message.c_str(), SDL_MESSAGEBOX_ERROR);
        return 2;
    };
    try {
        const auto base = executableDirectory(argv[0]);
        Settings settings;
        int firstOption = 1;
        if (argc > 1 && argv[1][0] != '-') {
            if (argc < 3) return usage();
            settings.ipl = argv[1];
            settings.font = argv[2];
            firstOption = 3;
        }
        bool modelSelected = false;
        for (int i = firstOption; i < argc; ++i) {
            const std::filesystem::path option(argv[i]);
            if (const auto model = modelSwitch(option); model && !modelSelected) {
                settings.model = *model;
                modelSelected = true;
            } else if (option == "--lang") {
                const auto requested = i + 1 < argc ? std::filesystem::path(argv[++i]) : std::filesystem::path{};
                if (requested == "auto") language = automaticLanguage;
                else if (requested == "ja") language = Language::Japanese;
                else if (requested == "en") language = Language::English;
                else {
                    reportDiagnostic(text(language, Message::CommandLineTitle), text(language, Message::InvalidLanguage),
                                     SDL_MESSAGEBOX_ERROR);
                    return 2;
                }
            } else if (option == "--ipl" && i + 1 < argc) settings.ipl = argv[++i];
            else if (option == "--font0808" && i + 1 < argc) settings.font = argv[++i];
            else if (option == "--drive" && settings.disks[0].empty() && i + 1 < argc) settings.disks[0] = argv[++i];
            else if (option == "--drive1" && settings.disks[1].empty() && i + 1 < argc) settings.disks[1] = argv[++i];
            else if (option == "--font16" && settings.font16.empty() && i + 1 < argc) settings.font16 = argv[++i];
            else if (option == "--kanji-dir" && settings.kanjiDirectory.empty() && i + 1 < argc) settings.kanjiDirectory = argv[++i];
            else if (option == "--font1616" && settings.font1616.empty() && i + 1 < argc) settings.font1616 = argv[++i];
            else if (option == "--tape" && settings.tape.empty() && i + 1 < argc) settings.tape = argv[++i];
            else return usage();
        }
        applyRomDefaults(settings, base / "roms");
        runWindow(settings, language);
        return 0;
    } catch (const std::runtime_error& error) {
        const auto message = errorText(language, error);
        reportDiagnostic(text(language, Message::StartupError), message.c_str(), SDL_MESSAGEBOX_ERROR);
        return 1;
    }
}

} // namespace

#ifdef _WIN32
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    SDL_SetMainReady();
    int argc = 0;
    const std::unique_ptr<wchar_t*, decltype(&LocalFree)> argv(
        CommandLineToArgvW(GetCommandLineW(), &argc), LocalFree);
    if (!argv) {
        const auto language = selectLanguage();
        reportDiagnostic(text(language, Message::CommandLineTitle), text(language, Message::ReadCommandLine),
                         SDL_MESSAGEBOX_ERROR);
        return 2;
    }
    return appMain(argc, argv.get());
}
#else
int main(int argc, char* argv[])
{
    SDL_SetMainReady();
    return appMain(argc, argv);
}
#endif

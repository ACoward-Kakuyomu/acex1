#include "disk_files.h"
#include "rom_files.h"
#include "settings.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {

template<typename Char, typename Number>
bool parsePositive(std::basic_string_view<Char> text, Number& result)
{
    for (const auto digit : text) {
        if (digit < '0' || digit > '9') {
            return false;
        }
        const auto value = static_cast<unsigned>(digit - '0');
        if (result > (std::numeric_limits<Number>::max() - value) / 10) {
            return false;
        }
        result = result * 10 + value;
    }
    return result != 0;
}

void printBusEvent(acex1::BusEvent event)
{
    constexpr std::string_view cycles[]{
        "fetch", "read", "write", "in", "out", "irq", "dma-read", "dma-write", "dma-in", "dma-out",
    };
    std::cout << std::format("{} {} {:04x} {:02x}\n", event.tick,
                             cycles[static_cast<unsigned>(event.cycle)], event.address, event.data);
}

int usage()
{
    std::cerr << "Usage: acex1-headless [IPL image] <T-states> [--trace] "
                 "[--x1|--turbo|--turbo-z] [--ipl <IPL image>] [--font0808 <8x8 font image>] "
                 "[--font16 <8x16 font image>] "
                 "[--kanji-dir <ROM directory>] [--font1616 <16x16 font image>] "
                 "[--frame <output.ppm>] "
                 "[--drive <image.d88|image.2d> [--disk-image <member>] [--disk-out <new.d88>]] "
                 "[--drive1 <image.d88|image.2d>] "
                 "[--tape <image.tap>] "
                 "[--audio <output.wav>]\n";
    return 2;
}

void writeFrame(const std::filesystem::path& path, const acex1::VideoFrame& frame)
{
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Cannot open frame output");
    }
    file << "P6\n" << frame.width << ' ' << frame.height << "\n255\n";
    for (const auto pixel : frame.pixels) {
        const char rgb[]{static_cast<char>(pixel >> 16),
                         static_cast<char>(pixel >> 8), static_cast<char>(pixel)};
        file.write(rgb, sizeof(rgb));
    }
    file.close();
    if (!file) {
        throw std::runtime_error("Cannot write frame output");
    }
}

void runWithAudio(acex1::Machine& machine, acex1::Tick ticks, const acex1::BusTrace& trace,
                  const std::filesystem::path& path)
{
    constexpr auto rate = acex1::Sound::sampleRate;
    constexpr auto ticksPerFrame = acex1::Machine::clockHz / rate;
    constexpr auto frameSize = 4u;
    const auto frames = ticks / ticksPerFrame;
    if (frames > (std::numeric_limits<std::uint32_t>::max() - 36u) / frameSize) {
        throw std::runtime_error("Audio duration exceeds the WAV size limit");
    }
    const auto bytes = static_cast<std::uint32_t>(frames) * frameSize;
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("Cannot open WAV output");
    }
    const auto writeLittleEndian = [&](std::uint32_t value, unsigned size) {
        for (unsigned byte = 0; byte < size; ++byte) {
            file.put(static_cast<char>(value >> (8 * byte)));
        }
    };
    file.write("RIFF", 4);
    writeLittleEndian(36 + bytes, 4);
    file.write("WAVEfmt ", 8);
    writeLittleEndian(16, 4); // PCM format chunk size
    writeLittleEndian(1, 2); // Linear PCM
    writeLittleEndian(2, 2); // Channels
    writeLittleEndian(rate, 4);
    writeLittleEndian(rate * frameSize, 4);
    writeLittleEndian(frameSize, 2);
    writeLittleEndian(16, 2); // Bits per sample
    file.write("data", 4);
    writeLittleEndian(bytes, 4);

    constexpr acex1::Tick chunkTicks = acex1::Machine::clockHz / 10;
    std::vector<acex1::PcmFrame> pcm;
    pcm.reserve(chunkTicks / ticksPerFrame);
    while (machine.now() < ticks && file) {
        machine.runUntil(machine.now() + std::min(ticks - machine.now(), chunkTicks), trace, &pcm);
        for (const auto& frame : pcm) {
            for (const auto sample : frame) {
                writeLittleEndian(static_cast<std::uint16_t>(sample), 2);
            }
        }
        pcm.clear();
    }
    file.close();
    if (!file) {
        throw std::runtime_error("Cannot write WAV output");
    }
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[])
#else
int main(int argc, char* argv[])
#endif
{
    acex1::Tick ticks = 0;
    acex1::frontend::Settings settings;
    if (argc < 2) return usage();
    int firstOption = 2;
    if (!parsePositive(std::basic_string_view(argv[1]), ticks)) {
        if (argc < 3 || !parsePositive(std::basic_string_view(argv[2]), ticks)) return usage();
        settings.ipl = argv[1];
        firstOption = 3;
    }

    bool trace = false;
    bool modelSelected = false;
    std::filesystem::path framePath;
    std::filesystem::path drive0Path;
    std::filesystem::path drive1Path;
    std::filesystem::path diskOutput;
    std::filesystem::path audioOutput;
    std::filesystem::path tapePath;
    unsigned diskMember = 0;
    for (int index = firstOption; index < argc; ++index) {
        const std::filesystem::path option(argv[index]);
        if (option == "--trace") {
            trace = true;
        } else if (const auto model = acex1::frontend::modelSwitch(option); model && !modelSelected) {
            settings.model = *model;
            modelSelected = true;
        } else if (option == "--ipl" && index + 1 < argc && settings.ipl.empty()) {
            settings.ipl = argv[++index];
        } else if (option == "--font16" && index + 1 < argc && settings.font16.empty()) {
            settings.font16 = argv[++index];
        } else if (option == "--kanji-dir" && index + 1 < argc && settings.kanjiDirectory.empty()) {
            settings.kanjiDirectory = argv[++index];
        } else if (option == "--font1616" && index + 1 < argc && settings.font1616.empty()) {
            settings.font1616 = argv[++index];
        } else if ((option == "--font" || option == "--font0808") && index + 1 < argc && settings.font.empty()) {
            settings.font = argv[++index];
        } else if (option == "--frame" && index + 1 < argc && framePath.empty()) {
            framePath = argv[++index];
        } else if (option == "--drive" && index + 1 < argc && drive0Path.empty()) {
            drive0Path = argv[++index];
        } else if (option == "--drive1" && index + 1 < argc && drive1Path.empty()) {
            drive1Path = argv[++index];
        } else if (option == "--disk-image" && index + 1 < argc && diskMember == 0) {
            if (!parsePositive(std::basic_string_view(argv[++index]), diskMember)) return usage();
        } else if (option == "--disk-out" && index + 1 < argc && diskOutput.empty()) {
            diskOutput = argv[++index];
        } else if (option == "--audio" && index + 1 < argc && audioOutput.empty()) {
            audioOutput = argv[++index];
        } else if (option == "--tape" && index + 1 < argc && tapePath.empty()) {
            tapePath = argv[++index];
        } else {
            return usage();
        }
    }
    if ((diskMember || !diskOutput.empty()) && drive0Path.empty()) return usage();

    try {
        acex1::frontend::applyRomDefaults(settings, acex1::frontend::executableDirectory(argv[0]) / "roms");
        if (!framePath.empty() && settings.font.empty() && settings.font16.empty() &&
            settings.kanjiDirectory.empty() && settings.font1616.empty()) return usage();
        const auto rom = acex1::frontend::loadIpl(settings.ipl);
        const auto font = settings.font.empty() ? acex1::FontRom{} : acex1::frontend::loadFont(settings.font);
        const auto tallFont = settings.font16.empty() ? std::optional<acex1::FontRom16>{} :
            std::optional(acex1::frontend::loadFont16(settings.font16));
        const auto kanji = acex1::frontend::loadKanji(settings.kanjiDirectory, settings.font1616);
        acex1::Machine machine(rom, font, settings.model, tallFont, kanji);
        if (!drive0Path.empty()) {
            acex1::frontend::mountDiskFile(machine, drive0Path, diskMember ? diskMember : 1);
        }
        if (!drive1Path.empty()) {
            acex1::frontend::mountDiskFile(machine, drive1Path, 1, 1);
        }
        if (!tapePath.empty()) acex1::frontend::mountTapeFile(machine, tapePath);
        const auto tracer = trace ? acex1::BusTrace(printBusEvent) : acex1::BusTrace{};
        if (audioOutput.empty()) {
            machine.runUntil(ticks, tracer);
        } else {
            runWithAudio(machine, ticks, tracer, audioOutput);
        }
        if (!framePath.empty()) {
            acex1::VideoFrame frame;
            machine.renderFrame(frame);
            writeFrame(framePath, frame);
        }
        if (!diskOutput.empty()) {
            acex1::frontend::saveDiskCopy(machine, diskOutput);
        }
        std::cout << "ticks=" << machine.now() << " halted=" << (machine.halted() ? "yes" : "no") << '\n';
        return std::cout ? 0 : 1;
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#include "rom_files.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace acex1;

namespace {

void writeFile(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    std::ofstream file(path, std::ios::binary);
    if (!file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size())) {
        throw std::runtime_error("Cannot write synthetic ROM");
    }
}

bool checkBus(const std::shared_ptr<const KanjiRom>& kanji)
{
    IplRom rom{};
    auto pos = rom.begin();
    const auto emit = [&](std::initializer_list<std::uint8_t> bytes) { pos = std::ranges::copy(bytes, pos).out; };
    const auto output = [&](std::uint8_t port, std::uint8_t data) {
        emit({0x01, port, 0x0e, 0x3e, data, 0xed, 0x79});
    };
    const auto input = [&](std::uint8_t port, std::uint8_t address) {
        emit({0x01, port, 0x0e, 0xed, 0x78, 0x32, address, 0x90});
    };
    output(0x80, 0x46);
    input(0x80, 0); // JIS row 46h begins at C400h.
    output(0x80, 0xc0);
    output(0x81, 0xc9);
    output(0x82, 0);
    input(0x81, 1);
    input(0x81, 2); // Repeated same half does not consume the row.
    input(0x80, 3);
    input(0x80, 4);
    input(0x81, 5);
    emit({0x76});
    Machine live(rom, {}, Model::X1turbo, {}, kanji);
    Machine noRom(rom, {}, Model::X1turbo);
    live.runUntil(500);
    noRom.runUntil(500);
    const std::array<std::uint8_t, 6> expected{0xc4, 1, 1, 0x80, 0x20, 4};
    for (unsigned i = 0; i < expected.size(); ++i) {
        if (live.peek(0x9000 + i) != expected[i] || noRom.peek(0x9000 + i) != 0xff) return false;
    }
    return true;
}

bool checkDisplay(const std::shared_ptr<const KanjiRom>& kanji)
{
    Video video({}, Model::X1turboZ, {}, kanji);
    const auto out = [&](std::uint16_t port, std::uint8_t data) { video.write(port, data, 0); };
    for (const auto [reg, data] : {std::pair{1, 4}, {6, 1}, {9, 15}, {10, 0x20}}) {
        out(0x1800, reg);
        out(0x1801, data);
    }
    out(0x1fd0, 1);
    out(0x3000, 0xdc);
    out(0x3001, 0xdc);
    out(0x3800, 0x8e);
    out(0x3801, 0xce);
    out(0x2000, 2);
    out(0x2001, 1);
    out(0x37ff, 0xdc);
    out(0x3fff, 0xce);
    out(0x1fd0, 0x21);
    if (video.read(0x1401, 0) != 4) return false;
    VideoFrame frame;
    video.render(0, frame);
    if (frame.height != 400 || frame.pixels[0] != 0xff0000 || frame.pixels[15] != 0x0000ff ||
        frame.pixels[640 + 2] != 0xff0000 || frame.pixels[640 + 13] != 0x0000ff) return false;
    out(0x1fd0, 0);
    out(0x1800, 9);
    out(0x1801, 7);
    video.render(0, frame);
    return frame.height == 200 && frame.pixels[640 + 4] == 0xff0000;
}

} // namespace

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const std::filesystem::path root(argv[1]);
    std::filesystem::create_directories(root);
    std::vector<std::uint8_t> font(306176);
    constexpr auto japaneseSun = 0x7000 + (0x93fa - 0x8890) * 32;
    font[japaneseSun] = 0x11;
    font[japaneseSun + 1] = 0x22;
    constexpr auto levelTwo = 0x7000 + (0x989f - 0x8890) * 32;
    font[levelTwo] = 0x33;
    constexpr auto lateLevelTwo = 0x35e00 + (0xe89f - 0xe040) * 32;
    font[lateLevelTwo] = 0x44;
    writeFile(root / "FONT1616.x1", font);
    const auto compatible = frontend::loadKanji({}, root / "FONT1616.x1");
    if (compatible->glyphs[0xedc][0] != KanjiRom::Row{0x11, 0x22} ||
        compatible->glyphs[0x1001][0][0] != 0x33 || compatible->glyphs[0x1c01][0][0] != 0x44) return 1;

    std::vector<std::uint8_t> chip(32768);
    constexpr auto offset = (0xedc - 2048) * 16;
    chip[offset] = 1;
    chip[offset + 1] = 4;
    writeFile(root / "kanji1.rom", chip);
    chip.assign(chip.size(), 0x12);
    writeFile(root / "kanji2.rom", chip);
    chip.assign(chip.size(), 0);
    chip[offset] = 0x80;
    chip[offset + 1] = 0x20;
    chip[offset + 2] = 0x08;
    writeFile(root / "kanji3.rom", chip);
    chip.assign(chip.size(), 0x34);
    writeFile(root / "kanji4.rom", chip);
    const auto combined = frontend::loadKanji(root, root / "FONT1616.x1");
    if (combined->glyphs[0][0] != KanjiRom::Row{0x34, 0x12} ||
        combined->glyphs[0x1001][0][0] != 0x33 || !checkBus(combined) || !checkDisplay(combined)) {
        std::cerr << "Kanji ROM layout, guest I/O or text pixels differ\n";
        return 1;
    }
    writeFile(root / "bad.x1", std::span(font).first(2048));
    try {
        (void)frontend::loadKanji({}, root / "bad.x1");
        return 1;
    } catch (const std::runtime_error&) {
    }
    writeFile(root / "kanji4.rom", std::span(chip).first(2048));
    try {
        (void)frontend::loadKanji(root, {});
        return 1;
    } catch (const std::runtime_error&) {
    }
}

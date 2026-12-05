#include "machine.h"

#include <algorithm>
#include <array>
#include <iostream>

namespace {

using namespace acex1;

void out(Video& v, std::uint16_t port, std::uint8_t value) { v.write(port, value, 0); }
unsigned in(const Video& v, std::uint16_t port) { return v.read(port, 0); }

void configure(Video& v, bool narrow, bool high)
{
    v.setNarrow(narrow);
    for (const auto& [index, value] : {std::pair{1, narrow ? 40 : 80}, std::pair{6, 25},
                                      std::pair{9, high ? 15 : 7}, std::pair{10, 0x20}}) {
        out(v, 0x1800, index);
        out(v, 0x1801, value);
    }
    out(v, 0x1fd0, high);
}

void paletteEntry(Video& v, unsigned index, unsigned blue, unsigned red, unsigned green)
{
    const auto offset = index >> 4;
    const auto selector = (index & 15) << 4;
    out(v, 0x1000 + offset, selector | blue);
    out(v, 0x1100 + offset, selector | red);
    out(v, 0x1200 + offset, selector | green);
}

bool fullColor()
{
    Video v({}, Model::X1turboZ);
    configure(v, true, false);
    for (unsigned page = 0; page < 2; ++page) {
        out(v, 0x1fd0, page * 16);
        for (unsigned y = 0; y < 13; ++y) {
            for (unsigned col = 0; col < 40; ++col) {
                const auto offset = (y % 8) * 0x800 + y / 8 * 40 + col;
                for (unsigned half = 0; half < 2; ++half) {
                    for (unsigned channel = 0; channel < 3; ++channel) {
                        const auto bit = 3 - (page * 2 + half) + channel * 4;
                        unsigned byte = 0;
                        for (unsigned dot = 0; dot < 8; ++dot) {
                            byte = (byte << 1) | (((y * 320 + col * 8 + dot) >> bit) & 1);
                        }
                        out(v, (channel + 1) * 0x4000 + half * 0x400 + offset, byte);
                    }
                }
            }
        }
    }
    out(v, 0x1fb0, 0x80);
    paletteEntry(v, 0xabc, 1, 3, 9); // APEN is still clear.
    VideoFrame frame;
    v.render(0, frame);
    for (unsigned i = 0; i < 4096; ++i) {
        const auto expected = (((i >> 4) & 15) * 17 << 16) | (((i >> 8) & 15) * 17 << 8) | ((i & 15) * 17);
        if (frame.pixels[i * 2] != expected || frame.pixels[i * 2 + 1] != expected) return false;
    }
    out(v, 0x1fc5, 0x80);
    paletteEntry(v, 0xabc, 1, 3, 9);
    if (in(v, 0x10ab) != 0xff) return false;
    out(v, 0x1fc5, 0x88);
    out(v, 0x10ab, 0xce); // Latch C, leave blue level unchanged.
    if (in(v, 0x10ab) != 0xc1 || in(v, 0x11ab) != 0xc3 || in(v, 0x12ab) != 0xc9) return false;
    v.render(0, frame);
    return frame.height == 200 && frame.pixels[0xabc * 2] == 0x339911 &&
           frame.pixels[0xabc * 2 + 1] == 0x339911;
}

bool layeredColor()
{
    FontRom font{};
    font['A' * 8] = 0x20;
    Video v(font, Model::X1turboZ);
    configure(v, true, false);
    out(v, 0x3000, 'A');
    out(v, 0x2000, 1);
    out(v, 0x4000, 0xa0); // Page 0 blue, dots 0 and 2.
    out(v, 0x1fd0, 0x10);
    out(v, 0x8000, 0xc0); // Page 1 red, dots 0 and 1.
    out(v, 0x1fb0, 0x90);
    out(v, 0x1fc5, 0x80);
    paletteEntry(v, 0x080, 1, 4, 6);
    out(v, 0x1fd0, 0);
    paletteEntry(v, 8, 6, 5, 2);
    out(v, 0x1fb9, 0x15);
    out(v, 0x1fc0, 0x10);
    VideoFrame frame;
    v.render(0, frame);
    if (frame.pixels[0] != 0x552266 || frame.pixels[2] != 0x446611 ||
        frame.pixels[4] != 0x555555 || in(v, 0x1fb9) != 0x15) return false;
    out(v, 0x1fc0, 0x19);
    v.render(0, frame);
    if (frame.pixels[0] != 0x446611 || frame.pixels[4] != 0x552266) return false;
    out(v, 0x1fc0, 0);
    v.render(0, frame);
    if (frame.pixels[2] != 0) return false;
    out(v, 0x1fd0, 8);
    v.render(0, frame);
    return frame.pixels[0] == 0x446611 && frame.pixels[2] == 0x446611;
}

bool otherModesAndLegacy()
{
    Video turbo({}, Model::X1turbo);
    Video z({}, Model::X1turboZ);
    for (auto* v : {&turbo, &z}) {
        configure(*v, false, true);
        out(*v, 0x4000, 0x80);
        out(*v, 0x1fd0, 0x11);
        out(*v, 0x8000, 0x80);
    }
    VideoFrame legacy1, legacy2, analog;
    turbo.render(0, legacy1);
    z.render(0, legacy2);
    if (legacy1.pixels != legacy2.pixels || in(turbo, 0x1fb0) != 0xff) return false;
    out(z, 0x1fc5, 0x80); // Ignored in compatibility mode.
    out(z, 0x1fb0, 0x80);
    if (in(z, 0x1fc5) != 0 || in(z, 0x1fdf) != 0x11) return false;
    out(z, 0x1fc5, 0x80);
    paletteEntry(z, 0x008, 5, 8, 4);
    z.render(0, analog);
    if (analog.height != 400 || analog.pixels[0] != 0x884455 || analog.pixels[640] != 0xff0000) return false;
    configure(z, false, false);
    paletteEntry(z, 0x048, 7, 3, 12);
    z.render(0, analog);
    if (analog.pixels[0] != 0x33cc77) return false;
    configure(z, true, true);
    out(z, 0x8400, 0x80);
    z.render(0, analog);
    if (analog.pixels[0] != 0x33cc77) return false;

    out(z, 0x8400, 0); // Undo the 320-dot second-group fixture before comparing legacy frames.
    configure(z, false, true);
    out(z, 0x1fb0, 0);
    z.render(0, legacy2);
    if (legacy1.pixels != legacy2.pixels || in(z, 0x1fc5) != 0xff) return false;
    z.reset();
    configure(z, false, true);
    out(z, 0x4000, 0x80);
    out(z, 0x1fb0, 0x80);
    z.render(0, analog);
    return analog.pixels[0] == 0x0000ff;
}

bool guestIo()
{
    IplRom rom{};
    constexpr std::array<std::uint8_t, 13> program{
        0x01, 0xb0, 0x1f, 0x3e, 0x90, 0xed, 0x79, 0xed, 0x78, 0x32, 0, 0x90, 0x76,
    };
    std::ranges::copy(program, rom.begin());
    Machine m(rom, {}, Model::X1turboZ);
    m.runUntil(150);
    return m.halted() && m.peek(0x9000) == 0x90;
}

} // namespace

int main()
{
    const bool full = fullColor();
    const bool layers = layeredColor();
    const bool legacy = otherModesAndLegacy();
    const bool guest = guestIo();
    if (!full) std::cerr << "12-bit colors or palette I/O differ\n";
    if (!layers) std::cerr << "64-color pages or text priority differ\n";
    if (!legacy) std::cerr << "Other analog modes or compatibility differ\n";
    if (!guest) std::cerr << "Turbo Z ports are not mapped to the CPU\n";
    return full && layers && legacy && guest ? 0 : 1;
}

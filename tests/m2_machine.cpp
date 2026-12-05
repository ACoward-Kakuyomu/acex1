#include "machine.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iostream>
#include <ranges>

namespace {

using namespace acex1;

struct Program {
    void emit(std::initializer_list<std::uint8_t> bytes)
    {
        cursor = std::ranges::copy(bytes, cursor).out;
    }

    void out(std::uint16_t port, std::uint8_t data)
    {
        emit({0x01, static_cast<std::uint8_t>(port), static_cast<std::uint8_t>(port >> 8),
              0x3e, data, 0xed, 0x79}); // LD BC,port; LD A,data; OUT (C),A
    }

    void sample(std::uint16_t port, std::uint8_t offset)
    {
        emit({0x01, static_cast<std::uint8_t>(port), static_cast<std::uint8_t>(port >> 8),
              0xed, 0x78, 0x32, offset, 0x90}); // IN A,(C); LD (9000h+offset),A
    }

    void crtc(std::uint8_t reg, std::uint8_t value)
    {
        out(0x1800, reg);
        out(0x1801, value);
    }

    IplRom rom{};
    IplRom::iterator cursor = rom.begin();
};

bool checkDisplay()
{
    Program p;
    p.crtc(12, 7);
    p.crtc(13, 0xff);
    p.out(0x3fff, 'B');
    p.out(0x17ab, 0x20);
    p.out(0x16cd, 0x40);
    p.out(0x15ef, 0x80);
    p.out(0x1400, 0xff); // ANK is read-only.
    p.sample(0x14ff, 0);
    p.sample(0x37ff, 1);
    p.sample(0x1500, 2);
    p.out(0x2fff, 0x27); // PCG, all planes
    p.out(0x3000, 'A');
    p.out(0x2800, 0x0a); // Red, reversed
    p.sample(0x2000, 3);
    p.out(0x3001, 'A');
    p.out(0x2001, 0x94); // Green, blinking, double width
    p.out(0x3003, ' ');
    p.out(0x2003, 0x1f); // A software caret using a blinking, reversed space.
    p.crtc(0, 55);
    p.crtc(1, 5);
    p.crtc(4, 31);
    p.crtc(5, 2);
    p.crtc(6, 1);
    p.crtc(7, 28);
    p.crtc(9, 7);
    p.crtc(10, 0x20); // Cursor disabled
    p.out(0x1a03, 0x82);
    p.out(0x1afe, 0x40); // 40-column clock and pixel width.
    p.emit({0x76});

    FontRom font{};
    font['A' * 8] = 0x80;
    font['B' * 8] = 0x12;
    Machine machine(p.rom, font);
    machine.runUntil(6000);
    VideoFrame frame;
    machine.renderFrame(frame);
    constexpr std::array<std::uint32_t, 6> expected{
        0x0000ff, 0x0000ff, 0xff0000, 0xff0000, 0x00ff00, 0x00ff00,
    };
    if (!machine.halted() || machine.peek(0x9000) != 0x12 ||
        machine.peek(0x9001) != 'B' || machine.peek(0x9002) != 0x80 ||
        machine.peek(0x9003) != 0x0a ||
        frame.height != VideoFrame::standardHeight ||
        frame.pixels.size() != VideoFrame::width * VideoFrame::standardHeight ||
        !std::ranges::equal(expected, frame.pixels | std::views::take(expected.size())) ||
        frame.pixels[16] != 0 || frame.pixels[18] != 0xff0000 ||
        frame.pixels[32] != 0x00ff00 || frame.pixels[35] != 0x00ff00 ||
        frame.pixels[36] != 0 || frame.pixels[64] != 0xffffff ||
        frame.pixels[VideoFrame::width * 8 + 18] != 0) {
        std::cerr << "Text/PCG pixels or mirrored I/O differ\n";
        return false;
    }
    machine.runUntil(1'200'000); // 18 frames of 258 raster lines at the 40-column clock.
    machine.renderFrame(frame);
    if (frame.pixels[32] != 0 || frame.pixels[36] != 0x00ff00 || frame.pixels[64] != 0) {
        std::cerr << "Blink did not toggle glyph and software caret polarity\n";
        return false;
    }
    machine.runUntil(2'400'000); // The second phase has completed.
    machine.renderFrame(frame);
    if (frame.pixels[32] != 0x00ff00 || frame.pixels[36] != 0 || frame.pixels[64] != 0xffffff) {
        std::cerr << "Blink did not return to the original polarity\n";
        return false;
    }
    return true;
}

bool checkRaster()
{
    FontRom font{};
    font['A' * 8] = 0x80;
    font['A' * 8 + 1] = 0x08;
    font['B' * 8] = 0x40;
    font['B' * 8 + 1] = 0x01;
    Video video(font);
    const auto crtc = [&video](std::uint8_t reg, std::uint8_t value) {
        video.write(0x1800, reg, 0);
        video.write(0x1801, value, 0);
    };
    crtc(0, 3); // Four character clocks per line.
    crtc(1, 2);
    crtc(4, 1);
    crtc(6, 1);
    crtc(7, 1);
    crtc(9, 1); // Two raster lines per row.
    crtc(10, 0x61);
    crtc(11, 1);
    crtc(15, 1); // Program the CRTC cursor on the second character's second line.
    video.write(0x3000, 'A', 0);
    video.write(0x3001, 'B', 0);
    video.write(0x2000, 7, 0);
    video.write(0x2001, 7, 0);
    if (video.read(0x1400, 0) != 0x80 || video.read(0x1400, 3) != 0x40 ||
        video.read(0x1400, 9) != 0x08 || video.status(0) != 0x80 || video.status(18) != 0x04) {
        std::cerr << "PCG address or vertical status did not follow the raster\n";
        return false;
    }
    VideoFrame frame;
    video.render(0, frame);
    constexpr auto white = 0xffffffu;
    if (frame.pixels[0] != white || frame.pixels[1] != 0 ||
        frame.pixels[8] != 0 || frame.pixels[9] != white ||
        frame.pixels[VideoFrame::width + 8] != 0 || frame.pixels[VideoFrame::width + 15] != white) {
        std::cerr << "80-column text differs with the CRTC cursor enabled\n";
        return false;
    }
    video.write(0x2001, 0x0f, 0);
    video.render(0, frame);
    if (frame.pixels[VideoFrame::width + 8] != white || frame.pixels[VideoFrame::width + 15] != 0) {
        std::cerr << "Software cursor reverse attribute differs\n";
        return false;
    }
    return true;
}

bool checkPpiPortA()
{
    Program p;
    p.sample(0x1a00, 0);
    p.out(0x1a03, 0x82); // Mode 0, A output and B input.
    p.sample(0x1a00, 1);
    p.out(0x1a00, 0xf5);
    p.out(0x1a03, 0x01); // Set C bit 0 without affecting A.
    p.sample(0x1afc, 2);
    p.out(0x1afc, 0x0a);
    p.sample(0x1a00, 3);
    p.out(0x1aff, 0x82);
    p.sample(0x1a00, 4);
    p.out(0x1a03, 0x92); // Mode 0, A input.
    p.out(0x1a00, 0x00);
    p.sample(0x1a00, 5);
    p.emit({0x76});

    Machine machine(p.rom);
    machine.runUntil(1000);
    constexpr std::array<std::uint8_t, 6> expected{0xff, 0x00, 0xf5, 0x0a, 0x00, 0xff};
    for (std::uint16_t i = 0; i < expected.size(); ++i) {
        if (machine.peek(0x9000 + i) != expected[i]) {
            std::cerr << "PPI port A readback differs at sample " << i << '\n';
            return false;
        }
    }
    return true;
}

bool checkInput()
{
    Program p;
    p.out(0x1a03, 0x82);
    p.sample(0x1afd, 0);
    p.out(0x19aa, 0xe6);
    p.sample(0x1a01, 1);
    p.sample(0x19ff, 2);
    p.sample(0x1a01, 3);
    p.sample(0x1900, 4);
    p.sample(0x1a01, 5);
    p.out(0x1900, 0xe4);
    p.out(0x1900, 0xe8); // This is a vector parameter, not a TV-read command.
    p.sample(0x1a01, 6);
    p.sample(0x1900, 7);
    p.sample(0x1a01, 8);
    p.out(0x1900, 0xe7);
    p.out(0x1900, 0x17);
    p.out(0x1900, 0xe8);
    p.sample(0x1a01, 9);
    p.sample(0x1900, 10);
    p.out(0x1900, 0xeb);
    p.sample(0x1a01, 11);
    p.sample(0x1900, 12);
    p.emit({0x18, 0xfe}); // Stop writing results.

    Machine machine(p.rom);
    machine.runUntil(30);
    machine.setKey({'M', true, false});
    machine.runUntil(145);
    machine.setKey({}); // Change the live key while the response is in progress.
    machine.runUntil(1000);
    if ((machine.peek(0x9000) & 0x60) != 0x20 ||
        (machine.peek(0x9001) & 0x60) != 0 ||
        machine.peek(0x9002) != 0xbd ||
        (machine.peek(0x9003) & 0x20) != 0 ||
        machine.peek(0x9004) != 'M' ||
        (machine.peek(0x9005) & 0x20) != 0x20) {
        std::cerr << "Keyboard response or PPI handshake differs\n";
        return false;
    }
    if ((machine.peek(0x9006) & 0x20) != 0x20 || (machine.peek(0x9008) & 0x20) != 0x20 ||
        (machine.peek(0x9009) & 0x20) != 0 || machine.peek(0x900a) != 0x17) {
        std::cerr << "Sub-CPU startup handshake or control value differs\n";
        return false;
    }
    if ((machine.peek(0x900b) & 0x20) != 0 || (machine.peek(0x900c) & 0x02) != 0) {
        std::cerr << "IPL cassette query did not report an empty drive\n";
        return false;
    }
    machine.reset();
    machine.runUntil(1000);
    if (machine.peek(0x9002) != 0xff || machine.peek(0x9004) != 0) {
        std::cerr << "No-key response differs\n";
        return false;
    }
    return true;
}

bool checkGameKeys()
{
    Program p;
    p.out(0x1900, 0xe3);
    p.sample(0x1a01, 0);
    p.sample(0x1900, 1);
    p.sample(0x1900, 2);
    p.sample(0x1a01, 3);
    p.sample(0x1900, 4);
    p.sample(0x1a01, 5);
    p.sample(0x1900, 6);
    p.out(0x1900, 0xe6);
    p.sample(0x1900, 7);
    p.sample(0x1900, 8);
    p.emit({0x76});

    struct Case {
        KeyState key;
        std::uint8_t letters;
        std::uint8_t controls;
        std::uint8_t polled = 0;
    };
    constexpr Case cases[]{
        {{'\r'}, 0, 0x01},
        {{' '}, 0, 0x02},
        {{'\t'}, 0, 0x04},
        {{'W', true}, 0x40, 0},
        {{3, false, true}, 0x01, 0},
        {{'1'}, 0, 0x40},
        {{0, false, false, 0x02}, 0, 0, '6'},
        {{0, false, false, 0x20}, 0, 0, '1'},
        {{' ', false, false, 0x12}, 0, 0x02, ' '},
        {{0x1e}, 0, 0},
        {{'q', false, false, 0, KeyState::Kind::Function}, 0, 0},
        {{'-', false, false, 0, KeyState::Kind::Keypad}, 0, 0x20},
        {{'+', false, false, 0, KeyState::Kind::Keypad}, 0, 0x10},
        {{'*', false, false, 0, KeyState::Kind::Keypad}, 0, 0x08},
        {{'-'}, 0, 0},
        {{}, 0, 0},
    };
    for (const auto model : {Model::X1, Model::X1turbo, Model::X1turboZ}) {
        const bool turbo = model != Model::X1;
        for (const auto& [key, letters, controls, polled] : cases) {
            Machine machine(p.rom, {}, model);
            machine.setKey(key);
            unsigned reads = 0;
            machine.runUntil(1000, [&](BusEvent event) {
                if (event.cycle != BusCycle::In || event.address != 0x1900) return;
                if (++reads == 1) {
                    machine.setKey({}); // Keep the bytes already sampled by E3.
                } else if (reads == 4) {
                    machine.setKey(key); // Restore the key before E6.
                }
            });
            if ((machine.peek(0x9000) & 0x20) != (turbo ? 0 : 0x20) ||
                machine.peek(0x9001) != (turbo ? letters : 0xff) ||
                machine.peek(0x9002) != (turbo ? key.keypad : 0xff) ||
                (machine.peek(0x9003) & 0x20) != (turbo ? 0 : 0x20) ||
                machine.peek(0x9004) != (turbo ? controls : 0xff) ||
                (machine.peek(0x9005) & 0x20) != 0x20 || machine.peek(0x9006) != 0xff) {
                std::cerr << "Game key response or PPI handshake differs\n";
                return false;
            }
            const bool function = key.kind == KeyState::Kind::Function;
            if (machine.peek(0x9008) != (polled ? polled : key.code) ||
                ((machine.peek(0x9007) & 0x80) == 0) != function) {
                std::cerr << "Polled keyboard or keypad code differs\n";
                return false;
            }
        }
    }
    return true;
}

bool checkCrtcBlankAndSync()
{
    FontRom font{};
    font['A' * 8] = 0x80;
    Video video(font, Model::X1turboZ);
    auto crtc = [&](std::uint8_t reg, std::uint8_t value) {
        video.write(0x1800, reg, 0);
        video.write(0x1801, value, 0);
    };
    crtc(0, 111);
    crtc(1, 80);
    crtc(3, 0x82);
    crtc(4, 31);
    crtc(6, 25);
    crtc(7, 28);
    crtc(9, 7);
    video.write(0x3000, 'A', 0);
    video.write(0x2000, 7, 0);
    video.write(0x8001, 0x80, 0);
    VideoFrame frame;
    auto visible = [&] {
        video.render(0, frame);
        return frame.pixels[0] == 0xffffff && frame.pixels[8] == 0xff0000;
    };
    const bool before = visible();
    crtc(8, 0x30);
    video.render(0, frame);
    const bool blank = frame.height == VideoFrame::standardHeight &&
        std::ranges::all_of(frame.pixels, [](auto pixel) { return pixel == 0; });
    crtc(8, 0);
    const bool after = visible();

    auto atLine = [&](unsigned line) { return video.status(line * 250 + 100) & 0x04; };
    const bool eight = !atLine(223) && atLine(224) && atLine(231) && !atLine(232);
    crtc(3, 0x02);
    const bool sixteen = atLine(232) && atLine(239) && !atLine(240);
    if (!before || !blank || !after) std::cerr << "CRTC display disable did not mask both layers\n";
    if (!eight || !sixteen) std::cerr << "CRTC vertical sync width differs\n";
    return before && blank && after && eight && sixteen;
}

bool checkClockResponse()
{
    SubCpu sub;
    Tape tape;
    const auto checkResponse = [&](std::uint8_t command, Tick seconds,
                                   std::array<std::uint8_t, 3> expected) {
        sub.write(command, tape, seconds * Machine::clockHz);
        for (const auto value : expected) {
            if (!sub.hasResponse() || sub.read() != value) return false;
        }
        return !sub.hasResponse() && sub.read() == 0xff;
    };
    constexpr Tick day = 24 * 3600;
    if (!checkResponse(0xef, 12 * 3600 + 34 * 60 + 56, {0x12, 0x34, 0x56}) ||
        !checkResponse(0xef, day, {0, 0, 0}) ||
        !checkResponse(0xed, day - 1, {0x84, 0x10, 0x01}) ||
        !checkResponse(0xed, day, {0x84, 0x11, 0x02}) ||
        !checkResponse(0xed, 59 * day, {0x84, 0x23, 0x29}) ||
        !checkResponse(0xed, 319 * day, {0x84, 0xb4, 0x15}) ||
        !checkResponse(0xed, 366 * day, {0x85, 0x12, 0x01})) {
        std::cerr << "Sub CPU clock response or byte order differs\n";
        return false;
    }

    for (const auto command : {0xed, 0xef}) {
        Program p;
        p.out(0x1900, command);
        for (std::uint8_t offset = 0; offset < 6; offset += 2) {
            p.sample(0x1a01, offset);
            p.sample(0x1900, offset + 1);
        }
        p.sample(0x1a01, 6);
        p.emit({0x76}); // HALT.
        Machine machine(p.rom);
        machine.runUntil(2000);
        const auto expected = command == 0xed ? std::array{0x84, 0x10, 0x01} : std::array{0, 0, 0};
        for (std::uint16_t i = 0; i < expected.size(); ++i) {
            if ((machine.peek(0x9000 + 2 * i) & 0x20) != 0 ||
                machine.peek(0x9001 + 2 * i) != expected[i]) {
                std::cerr << "PPI did not signal a clock response byte\n";
                return false;
            }
        }
        if ((machine.peek(0x9006) & 0x20) == 0) {
            std::cerr << "PPI still signals a response after all clock bytes were read\n";
            return false;
        }
    }
    return true;
}

bool checkClockSetting()
{
    constexpr Tick second = Machine::clockHz;
    constexpr Tick setAt = 12 * second + second / 2;
    SubCpu sub;
    Tape tape;
    const auto writeClock = [&](std::uint8_t command, std::array<std::uint8_t, 3> bytes, Tick tick) {
        auto byteTick = tick - bytes.size();
        sub.write(command, tape, byteTick);
        if (sub.hasResponse() || sub.read() != 0xff) return false;
        for (const auto byte : bytes) {
            sub.write(byte, tape, ++byteTick);
            if (sub.hasResponse() || sub.read() != 0xff) return false;
        }
        return true;
    };
    const auto readClock = [&](std::uint8_t command, std::array<std::uint8_t, 3> expected, Tick tick) {
        sub.write(command, tape, tick);
        for (const auto byte : expected) {
            if (!sub.hasResponse() || sub.read() != byte) return false;
        }
        return !sub.hasResponse();
    };
    if (!writeClock(0xec, {0x00, 0x24, 0x28}, setAt) ||
        !readClock(0xed, {0x00, 0x24, 0x28}, setAt) ||
        !readClock(0xef, {0x00, 0x00, 0x13}, 13 * second)) {
        std::cerr << "Date setting did not preserve the supplied weekday or clock phase\n";
        return false;
    }

    constexpr Tick timeSet = setAt + second;
    if (!writeClock(0xee, {0x23, 0x59, 0x58}, timeSet) ||
        !readClock(0xef, {0x23, 0x59, 0x58}, timeSet) ||
        !readClock(0xed, {0x00, 0x24, 0x28}, timeSet) ||
        !readClock(0xef, {0x23, 0x59, 0x58}, timeSet + second - 1) ||
        !readClock(0xef, {0x23, 0x59, 0x59}, timeSet + second) ||
        !readClock(0xef, {0x00, 0x00, 0x00}, timeSet + 2 * second) ||
        !readClock(0xed, {0x00, 0x25, 0x29}, timeSet + 2 * second) ||
        !readClock(0xed, {0x00, 0x36, 0x01}, timeSet + (86'400 + 2) * second)) {
        std::cerr << "Set clock did not advance through midnight, leap day and weekday rollover\n";
        return false;
    }

    constexpr Tick march = timeSet + (86'400 + 2) * second;
    if (!writeClock(0xec, {0x99, 0x21, 0x29}, march + 4) ||
        !writeClock(0xee, {0x00, 0x00, 0x1a}, march + 8) ||
        !readClock(0xed, {0x00, 0x36, 0x01}, march + 8) ||
        !readClock(0xef, {0x00, 0x00, 0x01}, march + second)) {
        std::cerr << "Invalid date or time disrupted the clock\n";
        return false;
    }
    return true;
}

bool checkTimerReadback()
{
    SubCpu sub;
    Tape tape;
    for (unsigned slot = 0; slot < 8; ++slot) {
        sub.write(static_cast<std::uint8_t>(0xd0 + slot), tape, 0);
        for (const auto byte : {0x80, 0x41, 0x59, 0x23, 0x24, 0xd0 + static_cast<int>(slot)}) {
            sub.write(static_cast<std::uint8_t>(byte), tape, 0);
            if (sub.hasResponse()) {
                std::cerr << "Timer settings unexpectedly produced a response\n";
                return false;
            }
        }
    }
    for (unsigned slot = 0; slot < 8; ++slot) {
        sub.write(static_cast<std::uint8_t>(0xd8 + slot), tape, 0);
        for (const auto byte : {0x80, 0x41, 0x59, 0x23, 0x24, 0xd0 + static_cast<int>(slot)}) {
            if (!sub.hasResponse() || sub.read() != byte) {
                std::cerr << "Timer slot, byte order or readback value differs\n";
                return false;
            }
        }
        if (sub.hasResponse() || sub.read() != 0xff) {
            std::cerr << "Timer readback did not end after six bytes\n";
            return false;
        }
    }
    return true;
}

bool checkTimerInterrupt()
{
    Program p;
    p.emit({0xf3, 0x31, 0x00, 0xff, 0x3e, 0x80, 0xed, 0x47}); // DI; LD SP,FF00h; LD I,80h.
    p.emit({0x21, 0x00, 0x01, 0x22, 0x54, 0x80, 0xed, 0x5e}); // IM 2 vector 8054h -> 0100h.
    for (const auto byte : {0xee, 0x23, 0x59, 0x59, 0xd7, 0x80, 0x54, 0x00, 0x00, 0x11, 0x02}) {
        p.out(0x1900, static_cast<std::uint8_t>(byte));
    }
    p.emit({0xfb, 0x76, 0x18, 0xfd}); // EI; HALT; JR back to HALT.
    p.cursor = p.rom.begin() + 0x100;
    p.emit({0x3e, 0xa5, 0x32, 0x00, 0x90, 0xfb, 0xed, 0x4d}); // Record handler entry; EI; RETI.

    Machine machine(p.rom);
    Tick setAt = 0;
    unsigned clockWrites = 0;
    machine.runUntil(1000, [&](BusEvent event) {
        if (event.cycle == BusCycle::Out && event.address == 0x1900 && ++clockWrites == 4) {
            setAt = event.tick;
        }
    });
    const auto due = setAt + Machine::clockHz;
    unsigned acknowledgements = 0;
    std::uint8_t vector = 0;
    Tick acknowledgedAt = 0;
    const auto trace = [&](BusEvent event) {
        if (event.cycle == BusCycle::InterruptAck) {
            ++acknowledgements;
            vector = event.data;
            acknowledgedAt = event.tick;
        }
    };
    machine.runUntil(due - 1, trace);
    if (setAt == 0 || acknowledgements != 0 || machine.peek(0x9000) != 0 || !machine.halted()) {
        std::cerr << "Timer interrupted before the scheduled minute\n";
        return false;
    }
    machine.runUntil(due + 1000, trace);
    if (acknowledgements != 1 || vector != 0x54 || machine.peek(0x9000) != 0xa5 ||
        acknowledgedAt < due || acknowledgedAt >= due + 32) {
        std::cerr << "Timer did not request the configured IM 2 interrupt at midnight\n";
        return false;
    }
    return true;
}

bool checkTimerInterval()
{
    constexpr Tick minute = 60ull * Machine::clockHz;
    SubCpu sub;
    Tape tape;
    const auto setTimer = [&](std::uint8_t command, std::array<std::uint8_t, 6> bytes, Tick tick) {
        sub.write(command, tape, tick);
        for (const auto byte : bytes) sub.write(byte, tape, tick);
    };
    setTimer(0xd0, {0x82, 0x40, 0x01, 0xff, 0x0f, 0x00}, 0);
    setTimer(0xd1, {0x80, 0x42, 0x01, 0x00, 0x10, 0x01}, 0);
    setTimer(0xd2, {0x80, 0x44, 0x01, 0x00, 0x11, 0x01}, 0); // Monday only.
    sub.advanceTimers(minute - 1);
    if (sub.interruptPending()) {
        std::cerr << "Timer fired before the first minute boundary\n";
        return false;
    }
    sub.advanceTimers(minute);
    if (!sub.interruptPending() || sub.acknowledgeInterrupt() != 0x40 ||
        !sub.interruptPending() || sub.acknowledgeInterrupt() != 0x42 ||
        sub.interruptPending() || sub.hasResponse()) {
        std::cerr << "Simultaneous timers lost an IRQ or ignored the weekday\n";
        return false;
    }
    sub.advanceTimers(3 * minute - 1);
    if (sub.interruptPending()) {
        std::cerr << "Repeating timer fired before its interval elapsed\n";
        return false;
    }
    sub.advanceTimers(3 * minute);
    if (!sub.interruptPending() || sub.acknowledgeInterrupt() != 0x40 || sub.interruptPending()) {
        std::cerr << "Repeating timer did not fire at the interval\n";
        return false;
    }
    sub.advanceTimers(5 * minute);
    if (!sub.interruptPending()) {
        std::cerr << "Repeating timer did not remain armed\n";
        return false;
    }
    setTimer(0xd0, {}, 5 * minute);
    sub.advanceTimers(7 * minute);
    if (sub.interruptPending()) {
        std::cerr << "Disabling a timer left an IRQ pending or the interval armed\n";
        return false;
    }
    return true;
}

bool checkKeyInterruptDuringResponse()
{
    SubCpu sub(true);
    Tape tape;
    sub.write(0xe4, tape, 0);
    sub.write(0xe0, tape, 0);
    sub.setKey({'M'});
    if (sub.acknowledgeInterrupt() != 0xe0) return false;
    sub.write(0xe6, tape, 0);
    const auto status = sub.read();
    sub.setKey({'N'});
    const bool premature = sub.interruptPending();
    const auto code = sub.read();
    if (status != 0xbf || premature || code != 'M' || !sub.interruptPending() ||
        sub.acknowledgeInterrupt() != 0xe0 || sub.read() != 0xbf || sub.read() != 'N' ||
        sub.hasResponse()) {
        std::cerr << "Key interrupt disturbed an in-flight polling response\n";
        return false;
    }

    sub.setKey({'Q', false, false, KeyState::keypadBit('8')});
    sub.acknowledgeInterrupt();
    sub.write(0xe3, tape, 0);
    const auto letters = sub.read();
    sub.setKey({' '});
    if (letters != 0x80 || sub.interruptPending() || sub.read() != KeyState::keypadBit('8') ||
        sub.read() != 0 || !sub.interruptPending() || sub.read() != 0xbf || sub.read() != ' ') {
        std::cerr << "Key interrupt disturbed an in-flight game-key response\n";
        return false;
    }
    return true;
}

} // namespace

int main()
{
    const bool display = checkDisplay();
    const bool raster = checkRaster();
    const bool ppiPortA = checkPpiPortA();
    const bool input = checkInput();
    const bool gameKeys = checkGameKeys();
    const bool clockRead = checkClockResponse();
    const bool clockSet = checkClockSetting();
    const bool timerReadback = checkTimerReadback();
    const bool timerInterrupt = checkTimerInterrupt();
    const bool timerInterval = checkTimerInterval();
    const bool keyInterrupt = checkKeyInterruptDuringResponse();
    const bool crtc = checkCrtcBlankAndSync();
    return display && raster && ppiPortA && input && gameKeys && clockRead && clockSet && timerReadback &&
        timerInterrupt && timerInterval && keyInterrupt && crtc ? 0 : 1;
}

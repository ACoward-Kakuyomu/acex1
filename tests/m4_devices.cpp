#include "machine.h"

#include <algorithm>
#include <array>
#include <cstdlib>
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

    void port(std::uint16_t address)
    {
        emit({0x01, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    }

    void out(std::uint16_t address, std::uint8_t data)
    {
        port(address);
        emit({0x3e, data, 0xed, 0x79});
    }

    void sample(std::uint16_t address, std::uint8_t offset)
    {
        port(address);
        emit({0xed, 0x78, 0x32, offset, 0x90});
    }

    void crtc(std::uint8_t index, std::uint8_t data)
    {
        out(0x1800, index);
        out(0x1801, data);
    }

    void psg(std::uint8_t index, std::uint8_t data)
    {
        out(0x1c9a, index);
        out(0x1b78, data);
    }

    void opm(std::uint8_t index, std::uint8_t data)
    {
        out(0x0700, index);
        out(0x0701, data);
        for (int wait = 0; wait < 32; ++wait) emit({0x00});
    }

    IplRom rom{};
    IplRom::iterator cursor = rom.begin();
};

bool graphics()
{
    Program p;
    p.crtc(1, 2);
    p.crtc(6, 2);
    p.crtc(9, 7);
    p.crtc(10, 0x20);
    p.crtc(12, 4);
    p.out(0x2400, 4);
    p.out(0x3400, 'A');
    p.out(0x4400, 0xc0);
    p.out(0x8400, 0x40);
    p.out(0x4c00, 0x20);
    p.out(0x4402, 0x10);
    p.out(0x10dc, 0xaa);
    p.out(0x11dc, 0xcc);
    p.out(0x12dc, 0xf2); // Index 1 is cyan, even when it covers green text.
    p.out(0x13dc, 2);
    p.out(0x1a02, 0x20);
    p.out(0x1a03, 10); // PC5 reset.
    p.out(0x0001, 0xaa);
    p.out(0x4002, 0xbb);
    p.out(0x8003, 0xcc);
    p.out(0xc004, 0xdd);
    p.sample(0x4001, 0); // This IN exits simultaneous-write mode.
    p.sample(0x8001, 1);
    p.sample(0xc001, 2);
    for (unsigned offset = 2; offset < 5; ++offset) {
        for (unsigned plane = 1; plane <= 3; ++plane) {
            p.sample(plane * 0x4000 + offset, 3 * (offset - 1) + plane - 1);
        }
    }
    p.out(0x4401, 0x01);
    p.sample(0x8401, 12);
    p.out(0x1a02, 0x40);
    p.emit({0x76});

    FontRom font{};
    font['A' * 8] = 0xe0;
    Machine machine(p.rom, font);
    machine.runUntil(8000);
    VideoFrame frame;
    machine.renderFrame(frame);
    constexpr std::array<std::uint8_t, 13> expected{
        0xaa, 0xaa, 0xaa, 0, 0xbb, 0xbb, 0xcc, 0, 0xcc, 0xdd, 0xdd, 0, 0,
    };
    for (unsigned i = 0; i < expected.size(); ++i) {
        if (machine.peek(0x9000 + i) != expected[i]) return false;
    }
    constexpr auto cyan = 0x00ffffu;
    return frame.pixels[0] == cyan && frame.pixels[1] == cyan &&
           frame.pixels[2] == 0x00ff00 && frame.pixels[4] == 0x00ff00 &&
           frame.pixels[30] == cyan && frame.pixels[VideoFrame::width + 4] == cyan &&
           frame.pixels[8 * VideoFrame::width + 6] == cyan;
}

bool gpioAndStatus()
{
    Program p;
    p.psg(7, 0x80); // A input, B output.
    p.psg(14, 0x12);
    p.sample(0x1b42, 0);
    p.psg(15, 0x37);
    p.sample(0x1bff, 1);
    p.psg(7, 0x40); // A output, B input.
    p.out(0x1c00, 14);
    p.sample(0x1b00, 2);
    p.out(0x1c00, 15);
    p.sample(0x1b00, 3);
    p.opm(0x10, 0xff);
    p.opm(0x11, 3);
    p.out(0x0700, 0x14);
    p.out(0x0701, 5);
    p.sample(0x0701, 4);
    for (int wait = 0; wait < 32; ++wait) p.emit({0x00});
    p.sample(0x0701, 5);
    p.opm(0x14, 0x10);
    p.sample(0x0701, 6);
    p.opm(0x12, 0xff);
    p.opm(0x14, 0x0a);
    p.emit({0x06, 120, 0x10, 0xfe}); // DJNZ to wait for timer B.
    p.sample(0x0701, 7);
    p.opm(0x14, 0x20);
    p.sample(0x0701, 8);
    p.opm(0x1b, 0x80);
    p.out(0x1c00, 0x1e);
    p.sample(0x1b00, 9);
    p.sample(0x0702, 10);
    p.emit({0x76});
    Machine machine(p.rom);
    machine.setJoystick(0, 0x21);
    machine.setJoystick(1, 0x48);
    std::vector<bool> pinStates;
    machine.runUntil(8000, [&](BusEvent event) {
        if (event.cycle == BusCycle::In && event.address == 0x0701) {
            pinStates.push_back(machine.opmIrq());
        }
    });
    constexpr std::array<std::uint8_t, 11> expected{0xde, 0x37, 0x12, 0xb7, 0x80, 1, 0, 2, 0, 0xff, 0xff};
    for (unsigned i = 0; i < expected.size(); ++i) {
        if (machine.peek(0x9000 + i) != expected[i]) return false;
    }
    return pinStates == std::vector<bool>{false, true, false, true, false} &&
           machine.opmGpio() == 2;
}

bool ctcInterrupt()
{
    Program p;
    p.emit({0x31, 0x00, 0xef, 0x3e, 2, 0xed, 0x47, 0xed, 0x5e}); // SP, I, IM 2
    p.out(0x0704, 0xc0); // Vector base
    p.out(0x0707, 0xd7); // Counter 3, rising edge, IRQ enabled
    p.out(0x0707, 2);
    p.out(0x0704, 7); // Timer 0, prescaler 16, IRQ disabled
    p.out(0x0704, 20);
    p.sample(0x0707, 1);
    p.emit({0xfb, 0x76, 0x18, 0xfd}); // EI; HALT; JR to HALT
    p.rom[0x02c6] = 0x00;
    p.rom[0x02c7] = 0x03;
    p.cursor = p.rom.begin() + 0x0300;
    p.emit({0x21, 0x00, 0x90, 0x34, 0xfb, 0xed, 0x4d}); // INC (9000h); EI; RETI
    Machine machine(p.rom);
    std::vector<Tick> interrupts;
    machine.runUntil(3900, [&](BusEvent event) {
        if (event.cycle == BusCycle::InterruptAck && event.data == 0xc6) {
            interrupts.push_back(event.tick);
        }
    });
    return machine.peek(0x9001) == 2 && interrupts.size() == 5 &&
           machine.peek(0x9000) == interrupts.size() &&
           interrupts.back() - interrupts.front() == 4 * 640;
}

std::vector<PcmFrame> play(bool psg, bool opm, bool noise, bool split)
{
    Program p;
    p.psg(0, 0x1c);
    p.psg(1, 1);
    p.psg(6, 7);
    p.psg(7, noise ? 0x37 : 0x3e);
    p.psg(8, psg ? 15 : 0);
    p.opm(0x20, 0x47); // Algorithm 7, first stereo output only.
    p.opm(0x28, 0x4a);
    p.opm(0x40, 1);
    p.opm(0x60, 8);
    p.opm(0x80, 0x1f);
    p.opm(0xa0, 0);
    p.opm(0xc0, 0);
    p.opm(0xe0, 0x0f);
    p.opm(0x08, opm ? 0x08 : 0);
    p.emit({0x76});

    Machine machine(p.rom);
    std::vector<PcmFrame> pcm;
    if (split) {
        machine.runUntil(37, {}, &pcm);
        machine.runUntil(2163, {}, &pcm);
    }
    machine.runUntil(400'000, {}, &pcm);
    machine.reset();
    machine.runUntil(50'000); // Discard PCM and continue from the same virtual time.
    std::vector<PcmFrame> afterDiscard;
    machine.runUntil(400'000, {}, &afterDiscard);
    if (!std::ranges::equal(afterDiscard, pcm | std::views::drop(50'000 / 64))) return {};
    return pcm;
}

bool audio()
{
    const auto quiet = play(false, false, false, false);
    const auto psg = play(true, false, false, false);
    const auto fm = play(false, true, false, false);
    const auto mixed = play(true, true, false, true);
    const auto noise = play(true, false, true, false);
    if (quiet.size() != Sound::sampleRate / 10 || psg.size() != quiet.size() ||
        fm.size() != quiet.size() || noise.size() != quiet.size() ||
        mixed.size() != quiet.size() || mixed != play(true, true, false, false)) return false;
    unsigned toneEdges = 0;
    unsigned noiseEdges = 0;
    bool stereo = false;
    for (unsigned i = 1; i < quiet.size(); ++i) {
        if (quiet[i] != PcmFrame{} || psg[i][0] != psg[i][1] || fm[i][1] != 0 ||
            mixed[i][0] != psg[i][0] + fm[i][0] || mixed[i][1] != psg[i][1]) return false;
        toneEdges += psg[i - 1][0] <= 0 && psg[i][0] > 0;
        noiseEdges += noise[i - 1][0] <= 0 && noise[i][0] > 0;
        stereo |= std::abs(fm[i][0]) > 1000;
    }
    return toneEdges >= 43 && toneEdges <= 45 && noiseEdges > toneEdges && stereo;
}

} // namespace

int main()
{
    const bool displayOk = graphics();
    const bool soundIoOk = gpioAndStatus();
    const bool irqOk = ctcInterrupt();
    const bool audioOk = audio();
    if (!displayOk) std::cerr << "X1 bitmap, composition or parallel write differs\n";
    if (!soundIoOk) std::cerr << "PSG GPIO or OPM status differs\n";
    if (!irqOk) std::cerr << "FM board CTC did not deliver periodic IM 2 IRQs\n";
    if (!audioOk) std::cerr << "PSG/OPM PCM, panning, pitch or timing differs\n";
    return displayOk && soundIoOk && irqOk && audioOk ? 0 : 1;
}

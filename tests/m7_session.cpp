#include "machine.h"

#include <algorithm>
#include <iostream>

using namespace acex1;

namespace {

bool checkDeck()
{
    Tape tape;
    SubCpu sub;
    const auto command = [&](std::uint8_t value, std::uint64_t tick) {
        sub.write(0xe9, tape, tick);
        sub.write(value, tape, tick);
    };
    const auto read = [&](std::uint8_t value, std::uint64_t tick) {
        sub.write(value, tape, tick);
        return sub.read();
    };
    std::array<std::uint8_t, 41> tap{'T', 'A', 'P', 'E'};
    tap[0x1b] = 1;
    tap[0x1c] = 0x40;
    tap[0x1d] = 0x1f;
    tap[0x20] = 3;
    tap.back() = 0xbf; // Only the first three bits are samples.
    if (read(0xeb, 0) != 5 || !tape.mount(tap, 0) || read(0xeb, 0) != 3) return false;
    tap[0x20] = 9;
    if (tape.mount(tap, 0) || read(0xea, 0) != 1) return false;
    command(2, 10);
    if (tape.portBits(509) != 3 || tape.portBits(510) != 1 || read(0xea, 510) != 2) return false;
    command(1, 760);
    if (tape.portBits(760) != 0 || tape.portBits(761) != 1) return false;
    command(2, 2000);
    if (tape.portBits(2249) != 1 || tape.portBits(2250) != 3) return false;
    command(3, 2250);
    if (read(0xeb, 2281) != 3 || read(0xeb, 2282) != 2 || read(0xea, 2282) != 1) return false;
    command(4, 2300);
    if (read(0xea, 2393) != 4 || read(0xea, 2394) != 1) return false;
    command(2, 2394);
    if (tape.portBits(2394) != 3) return false;
    command(0, 2400);
    return read(0xeb, 2400) == 5 && tape.portBits(2400) == 1;
}

bool checkDisk()
{
    auto disk = ace88::D88Image::parse(ace88::D88Image::blank(), 1);
    constexpr std::array ids{ace88::SectorId{0, 0, 1, 0}};
    if (!disk || !disk->formatTrack(0, 0, ids, 0xa5)) return false;
    Fdc fdc;
    if (!fdc.mount(0, disk->bytes(), 0) || !fdc.mount(1, disk->bytes(), 0)) return false;
    fdc.write(0xffc, 0x80, 0);
    fdc.write(0xff8, 0xa0, 0);
    constexpr Tick writeFirst = 34 * 128;
    if (!fdc.dmaRequest(writeFirst)) return false;
    fdc.write(0xffb, 0x27, writeFirst);
    if (!fdc.eject(0, writeFirst) || !fdc.interruptPending(writeFirst) || fdc.read(0xff8, writeFirst) != 0x80 ||
        !fdc.image(0).empty() || !std::ranges::equal(fdc.image(1), disk->bytes())) return false;

    const IplRom rom{
        0x01, 0xfc, 0x0f, 0x3e, 0x80, 0xed, 0x79, // Select drive A
        0x0e, 0xf8, 0x3e, 0xa0, 0xed, 0x79, 0x16, 128, // Write sector 1
        0xed, 0x78, 0xe6, 2, 0x28, 0xfa, // Wait for DRQ
        0x0e, 0xfb, 0x3e, 0x5a, 0xed, 0x79, 0x0e, 0xf8, 0x15, 0x20, 0xef, 0x76,
    };
    Machine live(rom, {}, Model::X1turbo);
    if (!live.mountDisk(0, disk->bytes()) || !live.mountDisk(1, disk->bytes()) || !live.ejectDisk(1)) return false;
    live.runUntil(900);
    if (live.halted() || !live.diskImage(1).empty()) return false;
    live.runUntil(24'000);
    const auto written = ace88::D88Image::parse(live.diskImage(0), 1);
    if (!live.halted() || !written ||
        !std::ranges::all_of(written->payload(written->track(0, 0).front()), [](auto byte) { return byte == 0x5a; })) {
        return false;
    }
    live.reset();
    Machine base(rom);
    if (!live.mountDisk(1, ace88::D88Image::blank(true)) || live.moveMediaTo(base) ||
        !base.diskImage(0).empty() || !std::ranges::equal(live.diskImage(0), written->bytes())) return false;
    if (!live.ejectDisk(1) || !live.moveMediaTo(base)) return false;
    return base.now() == 0 && live.diskImage(0).empty() &&
           std::ranges::equal(base.diskImage(0), written->bytes());
}

bool checkTapeSignal()
{
    IplRom rom{
        0x01, 0, 0x1c, 0x3e, 7, 0xed, 0x79, // Set PSG mixer and channel A volume.
        0x06, 0x1b, 0x3e, 0x3f, 0xed, 0x79,
        0x06, 0x1c, 0x3e, 8, 0xed, 0x79,
        0x06, 0x1b, 0x3e, 15, 0xed, 0x79,
        0x01, 1, 0x1a, 0x21, 0, 0x90,
        0xed, 0x78, 0x77, 0x23, 0xc3, 0x1f, 0, // Store each PPI B read in RAM.
    };
    Machine live(rom);
    constexpr std::array<std::uint8_t, 5> tap{0x40, 0x1f, 0, 0, 0xa0};
    if (!live.mountTape(tap) || live.mountTape(std::span(tap).first(4))) return false;
    live.tapeCommand(2);
    live.runUntil(765);
    if ((live.peek(0x9001) & 2) != 2 || (live.peek(0x900d) & 2) != 0) return false;
    live.tapeCommand(1);
    live.runUntil(1251);
    live.tapeCommand(2);
    Machine turbo(rom, {}, Model::X1turbo);
    if (!live.moveMediaTo(turbo)) return false;
    turbo.tapeCommand(2);
    std::vector<PcmFrame> pcm;
    turbo.runUntil(8000, {}, &pcm);
    return (turbo.peek(0x9001) & 2) == 0 &&
           std::ranges::any_of(pcm, [](auto frame) { return frame[0] || frame[1]; });
}

} // namespace

int main()
{
    if (!checkDeck()) { std::cerr << "TAP deck commands or timing differ\n"; return 1; }
    if (!checkDisk()) { std::cerr << "D88 eject, write or model switch differs\n"; return 1; }
    if (!checkTapeSignal()) { std::cerr << "Tape signal or playback after model switch differs\n"; return 1; }
}

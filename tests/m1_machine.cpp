#include "machine.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <vector>

namespace {

using namespace acex1;

IplRom busProgram()
{
    constexpr auto ramProgram = std::to_array<std::uint8_t>({
        0x01, 0x7f, 0x1d, 0xed, 0x78, // IN A,(1D7Fh) must leave RAM selected
        0x32, 0x00, 0x90,             // LD (9000h),A
        0x3a, 0x42, 0x00, 0x32, 0x01, 0x90, // Read RAM byte behind IPL
        0xed, 0x79,                         // OUT (1D7Fh),A selects IPL
        0x3a, 0x42, 0x00, 0x32, 0x02, 0x90, // Read the IPL byte
        0x01, 0x7f, 0x1c, 0xed, 0x79, // OUT (1C7Fh),A must leave IPL selected
        0x3a, 0xff, 0x0f, 0x32, 0x03, 0x90, // Last byte of the IPL file
        0x3a, 0x00, 0x10, 0x32, 0x04, 0x90, // First empty byte in IPL bank
        0x3a, 0xff, 0x7f, 0x32, 0x05, 0x90, // Last byte in IPL bank
        0x01, 0x00, 0x1e, 0xed, 0x78,       // IN A,(1E00h) must leave IPL selected
        0x32, 0x06, 0x90,
        0x3a, 0x42, 0x00, 0x32, 0x07, 0x90,
        0xed, 0x79,                         // OUT (1E00h),A selects RAM
        0x3a, 0x00, 0x10, 0x32, 0x08, 0x90, // Recover RAM written through IPL
        0x3a, 0xff, 0x7f, 0x32, 0x09, 0x90,
        0x76,                               // HALT
    });
    constexpr auto iplProgram = std::to_array<std::uint8_t>({
        0x21, 0x00, 0x01, // LD HL,0100h
        0x11, 0x00, 0x80, // LD DE,8000h
        0x01, static_cast<std::uint8_t>(ramProgram.size()), 0x00, 0xed, 0xb0, // LDIR
        0x21, 0xc3, 0x00, 0x22, 0x42, 0x00, // Prepare JP 8000h in RAM at 0042h
        0x3e, 0x80, 0x32, 0x44, 0x00,
        0x3e, 0x5a, 0x32, 0x00, 0x10, 0x32, 0xff, 0x7f, 0x32, 0xff, 0xff,
        0x01, 0x7f, 0x1e, // LD BC,1E7Fh
        0xc3, 0x40, 0x00, // JP 0040h
    });
    IplRom rom{};
    std::ranges::copy(iplProgram, rom.begin());
    std::ranges::copy(ramProgram, rom.begin() + 0x0100);
    rom[0x0040] = 0xed; // OUT (C),A. The next fetch at 0042h must come from RAM.
    rom[0x0041] = 0x79;
    rom[0x0042] = 0x76;
    rom.back() = 0xa5;
    return rom;
}

bool checkBus()
{
    const auto rom = busProgram();
    Machine machine(rom);
    if (machine.now() != 0 || machine.peek(0) != 0x21 ||
        machine.peek(0x0fff) != 0xa5 || machine.peek(0x1000) != 0xff ||
        machine.peek(0x7fff) != 0xff || machine.peek(0x8000) != 0 ||
        machine.peek(0xffff) != 0) {
        std::cerr << "Incorrect reset memory mapping\n";
        return false;
    }

    std::vector<BusEvent> events;
    machine.runUntil(2200, [&events](BusEvent event) { events.push_back(event); });
    constexpr std::array<std::uint8_t, 10> expected{
        0xff, 0xc3, 0x76, 0xa5, 0xff, 0xff, 0xff, 0x76, 0x5a, 0x5a,
    };
    for (std::uint16_t offset = 0; offset < expected.size(); ++offset) {
        if (machine.peek(0x9000 + offset) != expected[offset]) {
            std::cerr << "Unexpected RAM result at offset " << offset << '\n';
            return false;
        }
    }
    if (machine.now() != 2200 || !machine.halted() || machine.peek(0xffff) != 0x5a ||
        events.empty() || events.front() != BusEvent{1, BusCycle::Fetch, 0, 0x21}) {
        std::cerr << "Execution did not start at the reset vector or reach HALT\n";
        return false;
    }

    const auto switched = std::ranges::find_if(events, [](const BusEvent& event) {
        return event.cycle == BusCycle::Out && event.address == 0x1e7f;
    });
    if (switched == events.end() || switched->data != 0x5a || switched + 1 == events.end() ||
        (switched + 1)->cycle != BusCycle::Fetch || (switched + 1)->address != 0x0042 ||
        (switched + 1)->data != 0xc3) {
        std::cerr << "The first fetch after switching did not read RAM\n";
        return false;
    }

    Machine split(rom);
    std::vector<BusEvent> splitEvents;
    const BusTrace trace = [&splitEvents](BusEvent event) { splitEvents.push_back(event); };
    split.runUntil(1, trace);
    split.runUntil(switched->tick, trace);
    split.runUntil(switched->tick - 1, trace);
    if (split.now() != switched->tick || split.peek(0x0042) != 0xc3) {
        std::cerr << "A deadline did not include its bus access\n";
        return false;
    }
    split.runUntil(2200, trace);
    if (splitEvents != events || split.now() != machine.now() || !split.halted()) {
        std::cerr << "Split execution changed the bus trace\n";
        return false;
    }

    machine.reset();
    if (machine.now() != 0 || machine.halted() || machine.peek(0x0042) != 0x76 ||
        machine.peek(0x0fff) != 0xa5 || machine.peek(0x9001) != 0xc3 ||
        machine.peek(0xffff) != 0x5a) {
        std::cerr << "Reset did not reselect IPL and preserve RAM\n";
        return false;
    }
    return true;
}

bool checkInterrupt()
{
    IplRom rom{};
    constexpr auto program = std::to_array<std::uint8_t>({
        0x31, 0xff, 0xff, 0x3e, 0x02, 0xed, 0x47, // LD SP,FFFFh; LD A,02h; LD I,A
        0xed, 0x5e, 0xfb, 0x76,                   // IM 2; EI; HALT
    });
    constexpr auto handler = std::to_array<std::uint8_t>({
        0x3e, 0x5a, 0x32, 0x00, 0x90, 0x76, // LD A,5Ah; LD (9000h),A; HALT
    });
    std::ranges::copy(program, rom.begin());
    std::ranges::copy(handler, rom.begin() + 0x0038);
    rom[0x0210] = 0x38; // The supplied vector 10h points to the handler at 0038h.
    Machine machine(rom);
    machine.runUntil(50);
    if (!machine.halted() || machine.peek(0x9000) != 0) {
        std::cerr << "CPU did not enter HALT before the interrupt\n";
        return false;
    }
    machine.setInterrupt(true, 0x10);
    std::vector<BusEvent> events;
    machine.runUntil(120, [&events](BusEvent event) { events.push_back(event); });
    const auto ack = std::ranges::find_if(events, [](const BusEvent& event) {
        return event.cycle == BusCycle::InterruptAck;
    });
    if (ack == events.end() || ack->tick <= 50 || ack->data != 0x10 ||
        machine.peek(0x9000) != 0x5a || !machine.halted()) {
        std::cerr << "IRQ line did not reach the interrupt handler\n";
        return false;
    }
    return true;
}

} // namespace

int main()
{
    const bool bus = checkBus();
    const bool interrupt = checkInterrupt();
    return bus && interrupt ? 0 : 1;
}

#include "machine.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {

using namespace acex1;

constexpr std::uint16_t status = 0x0ff8;
constexpr std::uint16_t track = 0x0ff9;
constexpr std::uint16_t sector = 0x0ffa;
constexpr std::uint16_t data = 0x0ffb;
constexpr std::uint16_t drive = 0x0ffc;
constexpr Tick bytePeriod = 128;
constexpr Tick readLead = 21 * bytePeriod;
constexpr Tick firstId = 32 * bytePeriod;
constexpr Tick secondId = firstId + (128 + 70) * bytePeriod;
constexpr Tick revolution = Machine::clockHz / 5;

void expect(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

Tick waitDrq(Fdc& fdc, Tick tick)
{
    const auto limit = tick + revolution + 2 * readLead;
    while (tick < limit && !fdc.dmaRequest(tick)) tick += 32;
    expect(fdc.dmaRequest(tick), "Expected a data request within one revolution plus the record lead-in");
    return tick;
}

std::vector<std::uint8_t> makeDisk()
{
    auto disk = ace88::D88Image::parse(ace88::D88Image::blank(), 1);
    constexpr std::array ids{ace88::SectorId{0, 0, 1, 0}, ace88::SectorId{0, 0, 2, 0}};
    constexpr std::array secondSide{ace88::SectorId{0, 1, 1, 0}};
    constexpr std::array secondCylinder{ace88::SectorId{1, 0, 1, 0}};
    expect(disk && disk->formatTrack(0, 0, ids, 0xa5) &&
           disk->formatTrack(0, 1, secondSide, 0x19, true) &&
           disk->formatTrack(1, 0, secondCylinder, 0x5a), "Could not create synthetic 2D disk");
    return {disk->bytes().begin(), disk->bytes().end()};
}

void checkReadStart()
{
    Fdc fdc;
    expect(fdc.mount(0, makeDisk(), 0), "Could not mount disk for the first DRQ check");
    fdc.write(drive, 0x80, 0);
    fdc.write(sector, 1, 0);
    fdc.write(status, 0x80, 0);
    expect((fdc.read(status, 162) & 3) == 1 && fdc.read(data, 162) == 0,
           "Data-register access before sector search completed consumed the first byte");
    expect((fdc.read(status, 376) & 3) == 1 && fdc.read(data, 376) == 0,
           "A read before the data field consumed the first sector byte");
    const auto first = firstId + readLead;
    expect((fdc.read(status, first - 1) & 3) == 1 &&
           (fdc.read(status, first) & 3) == 3 && fdc.read(data, first) == 0xa5,
           "First DRQ did not deliver the first sector byte");
}

void checkHeadSettle()
{
    constexpr Tick settle = Machine::clockHz * 30 / 1000;
    Fdc fdc;
    expect(fdc.mount(0, makeDisk(), 0), "Could not mount disk for the head-settle check");
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0x94, 0); // E bit and multiple records.
    expect((fdc.read(status, readLead) & 3) == 1 &&
           (fdc.read(status, settle + readLead - 1) & 3) == 1,
           "Read Sector with E requested data before the head settled");
    auto now = revolution + firstId + readLead;
    expect(!fdc.dmaRequest(now - 1), "Read Sector requested data before the next matching ID");
    for (unsigned byte = 0; byte < 128; ++byte, now += bytePeriod) {
        expect(fdc.dmaRequest(now) && fdc.read(data, now) == 0xa5, "Delayed sector data differs");
    }
    now = revolution + secondId + readLead;
    expect(fdc.dmaRequest(now) && fdc.read(data, now) == 0xa5,
           "Head settle was repeated before the next sector");
    fdc.write(status, 0xd0, now);
    fdc.write(sector, 1, now);
    fdc.write(status, 0xa4, now);
    now = 2 * revolution + firstId + 2 * bytePeriod;
    expect((fdc.read(status, now - 1) & 3) == 1 && fdc.dmaRequest(now),
           "Write Sector with E did not wait for head settle");
}

void checkForceReadyInterrupt()
{
    Fdc fdc;
    const auto disk = makeDisk();
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0xd1, 0);
    expect(!fdc.interruptPending(0) && fdc.mount(1, disk, 1) && !fdc.interruptPending(1) &&
           fdc.mount(0, disk, 2) && fdc.interruptPending(2),
           "D1 did not interrupt on the selected drive becoming ready");
    fdc.read(status, 2);
    expect(!fdc.interruptPending(2), "Reading FDC status did not clear the ready interrupt");
    fdc.write(status, 0xd2, 3);
    fdc.write(drive, 0x00, 4);
    expect(fdc.interruptPending(4), "D2 did not interrupt on the selected drive losing ready");
    fdc.write(status, 0xd1, 5);
    fdc.write(status, 0xd0, 6);
    fdc.write(drive, 0x80, 7);
    expect(!fdc.interruptPending(7), "D0 did not clear the programmed ready condition");
}

void checkForceIndexInterrupt()
{
    constexpr Tick rotation = Machine::clockHz / 5;
    Fdc fdc;
    const auto disk = makeDisk();
    expect(fdc.mount(0, disk, 0), "Could not mount disk for the index interrupt check");
    fdc.write(drive, 0x80, 0);
    expect((fdc.read(status, 1) & 2) != 0, "Expected to arm during a high index pulse");
    fdc.write(status, 0xd4, 1);
    expect(!fdc.interruptPending(1) && !fdc.interruptPending(rotation - 1),
           "Index interrupt fired before the next rising edge");
    expect(fdc.interruptPending(rotation), "D4 did not interrupt on the index rising edge");
    expect((fdc.read(status, rotation) & 2) != 0 && !fdc.interruptPending(rotation + 1),
           "Reading status did not acknowledge one index pulse");
    expect(!fdc.interruptPending(2 * rotation - 1) && fdc.interruptPending(2 * rotation),
           "The next index pulse did not interrupt again");

    fdc.write(status, 0xd0, 2 * rotation + 1);
    expect(!fdc.interruptPending(2 * rotation + 1), "D0 did not clear the pending index interrupt");
    expect(!fdc.interruptPending(3 * rotation) && (fdc.read(status, 3 * rotation) & 2) != 0 &&
           !fdc.interruptPending(4 * rotation),
           "D0 did not disable subsequent index interrupts");

    fdc.write(status, 0xd4, 4 * rotation + 1);
    fdc.write(drive, 0, 4 * rotation + 2);
    expect(!fdc.interruptPending(5 * rotation), "A stopped drive generated an index interrupt");
    fdc.write(drive, 0x80, 5 * rotation + 1);
    expect(!fdc.interruptPending(5 * rotation + 1) && fdc.interruptPending(6 * rotation + 20'000),
           "Index IRQ did not latch across a poll that skipped the pulse");

    fdc.read(status, 6 * rotation + 20'000);
    expect(fdc.eject(0, 7 * rotation + 1) && fdc.interruptPending(7 * rotation + 1),
           "Ejecting a disk lost the preceding index interrupt");
    fdc.read(status, 7 * rotation + 1);
    expect(fdc.mount(0, disk, 8 * rotation + 1) && !fdc.interruptPending(8 * rotation + 1),
           "Mounting a disk latched an index edge from an empty drive");
    expect(fdc.interruptPending(9 * rotation), "The mounted disk did not resume index interrupts");
}

void checkForceInterruptStatus()
{
    constexpr Tick rotation = Machine::clockHz / 5;
    Fdc fdc;
    auto disk = makeDisk();
    disk[0x2b0 + 7] = 0x10; // Deleted data mark.
    disk[0x2b0 + 8] = 0xb0; // Data CRC error.
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0xd5, 0); // READY rising edge or index.
    expect(fdc.mount(0, disk, 1) && fdc.interruptPending(1),
           "Combined Force Interrupt missed the READY edge");
    fdc.read(status, 1);
    expect(!fdc.interruptPending(rotation - 1) && fdc.interruptPending(rotation),
           "Combined Force Interrupt missed the index after acknowledgement");

    fdc.write(status, 0x80, rotation);
    expect(!fdc.interruptPending(rotation), "A new command did not acknowledge INTRQ");
    const auto firstByte = rotation + firstId + readLead;
    expect((fdc.read(status, firstByte - bytePeriod - 1) & 0x2b) == 1 &&
           (fdc.read(status, firstByte - bytePeriod) & 0x2b) == 0x21,
           "Read Sector published the record type before the data mark");
    expect(fdc.dmaRequest(firstByte) && fdc.read(data, firstByte) == 0xa5,
           "Could not start reading the bad-CRC sector");
    fdc.write(status, 0x10, firstByte);
    expect(fdc.dmaRequest(firstByte + bytePeriod), "An ordinary command interrupted a busy FDC");
    fdc.write(status, 0xd8, firstByte + bytePeriod);
    expect(!fdc.dmaRequest(firstByte + bytePeriod) && fdc.interruptPending(firstByte + bytePeriod),
           "Immediate Force Interrupt did not terminate the transfer");
    expect((fdc.read(status, firstByte + bytePeriod) & 0x2f) == 0x20,
           "Force Interrupt discarded the record type or published an unfinished CRC");
    expect(!fdc.interruptPending(firstByte + bytePeriod),
           "Reading status did not acknowledge D8 after interrupting a transfer");
    fdc.write(status, 0xd0, firstByte + bytePeriod);
    expect((fdc.read(status, firstByte + bytePeriod) & 0x1d) == 0x04 &&
           !fdc.interruptPending(2 * rotation), "Idle D0 did not restore Type I status and disarm INTRQ");
}

void checkImmediateForceInterrupt()
{
    Fdc fdc;
    fdc.write(status, 0xd8, 0);
    expect(fdc.interruptPending(0), "D8 did not assert INTRQ while idle");
    fdc.read(status, 0);
    expect(!fdc.interruptPending(0), "Reading status did not acknowledge D8 while idle");

    fdc.write(status, 0xd8, 1);
    fdc.write(status, 0x00, 2); // Restore.
    expect(!fdc.interruptPending(2) && (fdc.read(status, 2) & 1) != 0,
           "Restore did not start and acknowledge D8");

    fdc.write(status, 0xd8, 3);
    expect(fdc.interruptPending(3), "D8 did not assert INTRQ during Restore");
    fdc.write(status, 0xd0, 4);
    expect(!fdc.interruptPending(4), "D0 did not acknowledge D8");
}

void checkSeekVerify()
{
    constexpr Tick step = 6 * (Machine::clockHz / 1000);
    auto disk = makeDisk();
    disk[0x2b0 + 8] = 0xa0;
    disk[0x2b0 + 16 + 128 + 8] = 0xa0;
    Fdc fdc;
    expect(fdc.mount(0, disk, 0), "Could not mount disk for Verify");
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0x04, 0);
    const auto fail = 5 * revolution;
    expect(!fdc.interruptPending(fail - 1) && fdc.interruptPending(fail) &&
           (fdc.read(status, fail) & 0x1d) == 0x1c, "Verify did not report bad ID CRC and Seek Error");

    fdc.write(status, 0x40, fail); // Step in without updating the track register.
    expect(fdc.interruptPending(fail + step) && fdc.read(track, fail + step) == 0 &&
           (fdc.read(status, fail + step) & 4) == 0, "Step without U did not separate cylinder and register");
    fdc.write(status, 0x74, fail + step); // Step out with update and verify.
    expect(fdc.interruptPending(10 * revolution) && fdc.read(track, 10 * revolution) == 0 &&
           (fdc.read(status, 10 * revolution) & 0x1c) == 0x1c, "Step Out with Verify did not reach track zero");
}

void checkTransfers()
{
    const auto original = makeDisk();
    auto protect = original;
    protect[ace88::D88Image::protectOffset] = 0x10;
    auto container = original;
    container.insert(container.end(), protect.begin(), protect.end());
    Fdc fdc;
    expect(fdc.mount(0, container, 0) && fdc.mount(1, container, 0, 2), "Could not mount both D88 members");
    auto broken = original;
    broken[0x2b0 + 14] = broken[0x2b0 + 15] = 0xff;
    expect(!fdc.mount(0, broken, 0) && !fdc.mount(0, ace88::D88Image::blank(true), 0) &&
           !fdc.mount(0, container, 0, 3) && std::ranges::equal(fdc.image(0), original),
           "Failed mount changed the mounted disk");

    Tick tick = 0;
    fdc.write(drive, 0x80, tick);
    fdc.write(sector, 1, tick);
    fdc.write(status, 0x80, tick);
    expect((fdc.read(status, tick) & 3) == 1, "Read command did not start busy before DRQ");
    for (int byte = 0; byte < 128; ++byte) {
        tick = byte == 0 ? waitDrq(fdc, tick) : tick + bytePeriod;
        expect((fdc.read(status, tick) & 3) == 3, "Read byte did not request data");
        expect(fdc.read(data, tick) == 0xa5, "Read byte differs");
    }
    expect(fdc.interruptPending(tick) && fdc.read(status, tick) == 0 &&
           !fdc.interruptPending(tick), "Read completion did not latch and clear INTRQ");

    fdc.write(status, 0xa0, tick);
    tick = waitDrq(fdc, tick);
    fdc.write(data, 0x27, tick);
    fdc.write(status, 0xd0, tick);
    expect(!fdc.interruptPending(tick) && std::ranges::equal(fdc.image(0), original),
           "Force interrupt committed a partial write");

    fdc.write(status, 0xa0, tick);
    for (unsigned byte = 0; byte < 128; ++byte) {
        tick = byte == 0 ? waitDrq(fdc, tick) : tick + bytePeriod;
        expect((fdc.read(status, tick) & 3) == 3, "Write byte did not request data");
        fdc.write(data, static_cast<std::uint8_t>(byte), tick);
    }
    expect(fdc.interruptPending(tick) && fdc.read(status, tick) == 0, "Write did not finish");
    const auto rewritten = ace88::D88Image::parse(fdc.image(0), 1);
    expect(rewritten.has_value(), "Written disk could not be parsed");
    const auto payload = rewritten->payload(rewritten->track(0, 0).front());
    for (unsigned byte = 0; byte < payload.size(); ++byte) {
        expect(payload[byte] == byte, "Written byte was not present in the image");
    }
    expect(rewritten->payload(rewritten->track(0, 0)[1]).front() == 0xa5,
           "Write changed the neighbouring sector");

    fdc.write(drive, 0x81, tick);
    fdc.write(status, 0xa0, tick);
    expect(fdc.interruptPending(tick) && fdc.read(status, tick) == 0x40 &&
           std::ranges::equal(fdc.image(1), protect), "Write-protected disk was not protected");

    fdc.write(drive, 0x90, tick);
    fdc.read(0x0ffc, tick);
    fdc.write(status, 0x8a, tick); // Compare the side-1 sector ID.
    tick = waitDrq(fdc, tick);
    expect((fdc.read(status, tick) & 3) == 3 && fdc.read(data, tick) == 0x19,
           "Side select or FM data timing differs");
    fdc.write(status, 0xd8, tick);
    expect(fdc.interruptPending(tick), "Immediate force interrupt did not assert INTRQ");
    fdc.read(status, tick);
    fdc.read(0x0ffd, tick);
    fdc.write(status, 0x80, tick);
    expect((fdc.read(status, tick) & 0x13) == 1, "FM sector matched an MFM read");
    constexpr Tick rotation = Machine::clockHz / 5;
    tick += 5 * rotation - tick % rotation;
    expect((fdc.read(status, tick) & 0x13) == 0x10, "MFM search did not time out on the FM side");

    fdc.write(drive, 0x80, tick);
    fdc.write(data, 1, tick);
    fdc.write(status, 0x14, tick);
    expect((fdc.read(status, tick) & 1) != 0, "Seek completed without advancing time");
    tick += rotation + firstId;
    expect(fdc.interruptPending(tick) && fdc.read(track, tick) == 1 &&
           (fdc.read(status, tick) & 0x15) == 0, "Seek did not change the physical cylinder");
    fdc.write(status, 0x80, tick);
    tick = waitDrq(fdc, tick);
    expect(fdc.read(data, tick) == 0x5a, "Read did not use the physical cylinder after seek");
    tick += 2 * bytePeriod;
    expect(!fdc.interruptPending(tick) && (fdc.read(status, tick) & 7) == 7 &&
           fdc.read(data, tick) == 0x5a, "Missing byte did not report Lost Data while continuing");
    tick += 126 * bytePeriod;
    expect(fdc.interruptPending(tick) && (fdc.read(status, tick) & 7) == 4,
           "Read completion did not retain Lost Data");

    fdc.write(drive, 0x82, tick);
    fdc.write(status, 0x80, tick);
    expect(fdc.read(status, tick) == 0x80, "Empty drive did not report Not Ready");
    fdc.reset();
    expect(std::ranges::equal(fdc.image(0), rewritten->bytes()), "Reset discarded the mounted disk changes");
}

void checkSearchTimeout()
{
    constexpr Tick rotation = Machine::clockHz / 5;
    const auto image = makeDisk();
    for (const bool turbo : {false, true}) {
        Fdc fdc(turbo);
        expect(fdc.mount(0, image, 0), "Could not mount disk for ID timeout");
        fdc.write(drive, 0x80, 0);
        fdc.write(sector, 99, 0);
        fdc.write(status, 0x80, rotation / 2);
        expect((fdc.read(status, rotation / 2) & 0x13) == 1 &&
               (fdc.read(status, 5 * rotation - 1) & 0x13) == 1,
               "Missing initial ID did not remain busy until the fifth index");
        expect(fdc.interruptPending(5 * rotation) && (fdc.read(status, 5 * rotation) & 0x13) == 0x10,
               "Missing initial ID did not time out at the fifth index");
        fdc.write(status, 0x80, 5 * rotation + 1);
        fdc.write(status, 0xd0, 6 * rotation);
        expect(!fdc.interruptPending(10 * rotation) && (fdc.read(status, 10 * rotation) & 1) == 0,
               "Aborted ID search later timed out");

        fdc.write(sector, 2, 10 * rotation);
        fdc.write(status, 0x90, 10 * rotation);
        auto split = fdc;
        expect(!split.interruptPending(11 * rotation), "Subsequent ID search ended early");
        const auto end = 15 * rotation;
        expect(split.interruptPending(end) && fdc.interruptPending(end) &&
               fdc.read(status, end) == split.read(status, end) &&
               (fdc.read(status, end) & 0x17) == 0x14,
               "Skipped polls changed the outcome of a lost read and subsequent ID search");
    }
}

void checkReadAddressPhase()
{
    constexpr Tick rotation = Machine::clockHz / 5;
    const auto disk = makeDisk();
    auto readAddress = [&](Tick commandTick) {
        Fdc fdc;
        expect(fdc.mount(0, disk, 0), "Could not mount track for Read Address timing");
        fdc.write(drive, 0x80, 0);
        fdc.write(status, 0xc0, commandTick);
        Tick first = commandTick;
        while (first < commandTick + rotation && !fdc.dmaRequest(first)) first += bytePeriod;
        expect(fdc.dmaRequest(first), "Read Address did not find an ID in one revolution");
        std::array<std::uint8_t, 6> bytes{};
        for (auto& byte : bytes) {
            byte = fdc.read(data, first);
            first += bytePeriod;
        }
        expect(fdc.interruptPending(first), "Read Address did not terminate");
        return bytes[2];
    };
    expect(readAddress(0) == 1 && readAddress(40 * bytePeriod) == 2 &&
           readAddress(rotation - bytePeriod) == 1,
           "Read Address did not select the next physical ID from the current phase");

    Fdc fdc;
    expect(fdc.mount(0, disk, 0), "Could not mount disk for Read Address settling");
    fdc.write(drive, 0x80, 0);
    constexpr Tick settle = Machine::clockHz * 30 / 1000;
    fdc.write(status, 0xc4, rotation - settle / 2);
    constexpr Tick firstAfterSettle = 2 * rotation + 34 * bytePeriod;
    expect((fdc.read(status, firstAfterSettle - 1) & 3) == 1 && fdc.dmaRequest(firstAfterSettle),
           "Read Address selected an ID that had already passed during head settle");
}

void checkReadAddressStatus()
{
    auto disk = makeDisk();
    disk[0x2b0 + 8] = 0xa0; // Bad first ID CRC.
    Fdc fdc;
    expect(fdc.mount(0, disk, 0), "Could not mount disk for Read Address completion");
    fdc.write(drive, 0x80, 0);
    fdc.write(sector, 23, 0);
    fdc.write(status, 0xc0, 0);
    expect(fdc.read(sector, 1) == 23 && (fdc.read(status, 1) & 9) == 1,
           "Read Address published an ID or CRC status before the field arrived");
    auto tick = waitDrq(fdc, 1);
    fdc.read(data, tick);
    fdc.write(status, 0xd0, tick);
    expect(fdc.read(sector, tick) == 23 && (fdc.read(status, tick) & 9) == 0,
           "An aborted Read Address published an incomplete ID");

    fdc.write(status, 0xc0, revolution);
    tick = waitDrq(fdc, revolution);
    for (unsigned i = 0; i < 6; ++i) {
        const auto byteTick = tick + i * bytePeriod;
        expect(fdc.read(sector, byteTick) == 23 && (fdc.read(status, byteTick) & 0x0b) == 3,
               "Read Address reported CRC status before transferring the sixth byte");
        fdc.read(data, byteTick);
    }
    tick += 5 * bytePeriod;
    expect(fdc.interruptPending(tick) && fdc.read(sector, tick) == 0 && (fdc.read(status, tick) & 0x0b) == 8,
           "Completed Read Address did not publish the cylinder and CRC status");

    fdc.write(drive, 0x90, 2 * revolution); // The second side is FM.
    fdc.write(status, 0xc0, 2 * revolution + 1);
    expect(!fdc.interruptPending(8 * revolution - 1) &&
           (fdc.read(status, 8 * revolution - 1) & 0x13) == 1 &&
           fdc.interruptPending(8 * revolution) && (fdc.read(status, 8 * revolution) & 0x13) == 0x10,
           "Read Address did not time out at the sixth index");
}

void checkSectorPhase()
{
    auto image = makeDisk();
    constexpr auto secondHeader = 0x2b0 + 16 + 128;
    image[secondHeader + 2] = 1;
    image[secondHeader + 16] = 0x67;
    Fdc fdc;
    expect(fdc.mount(0, image, 0), "Could not mount track with repeated valid IDs");
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0x80, 40 * bytePeriod);
    constexpr Tick secondId = (32 + 128 + 70) * bytePeriod;
    constexpr Tick firstRead = secondId + readLead;
    expect(!fdc.dmaRequest(firstRead - 1) && fdc.dmaRequest(firstRead) &&
           fdc.read(data, firstRead) == 0x67, "Read Sector did not wait for the next matching ID");

    constexpr Tick rotation = Machine::clockHz / 5;
    fdc.write(status, 0xd0, firstRead);
    fdc.write(status, 0xa0, rotation + 40 * bytePeriod);
    constexpr Tick firstWrite = rotation + secondId + 2 * bytePeriod;
    expect(!fdc.dmaRequest(firstWrite - 1) && fdc.dmaRequest(firstWrite),
           "Write Sector did not wait for the next matching ID");
    for (unsigned i = 0; i < 128; ++i) fdc.write(data, 0x5c, firstWrite + i * bytePeriod);
    const auto written = ace88::D88Image::parse(fdc.image(0), 1);
    expect(written && written->payload(written->track(0, 0)[0])[0] == 0xa5 &&
           written->payload(written->track(0, 0)[1])[0] == 0x5c,
           "Write Sector selected the wrong copy of a repeated ID");

    const auto afterWrite = firstWrite + 127 * bytePeriod;
    fdc.write(status, 0xa0, afterWrite);
    const auto partial = waitDrq(fdc, afterWrite);
    fdc.write(data, 0x39, partial);
    fdc.write(drive, 0x90, partial + 1);
    expect(fdc.interruptPending(partial + 1) && fdc.read(status, partial + 1) == 0x10 &&
           std::ranges::equal(fdc.image(0), written->bytes()), "Changing sides committed a partial sector");
}

void checkReadTrack()
{
    for (const bool fm : {false, true}) {
        Fdc fdc;
        auto disk = makeDisk();
        disk[0x2b0 + 7] = 0x10; // Deleted data mark on the MFM side.
        expect(fdc.mount(0, disk, 0), "Could not mount disk for Read Track");
        fdc.write(drive, fm ? 0x90 : 0x80, 0);
        if (fm) fdc.read(0x0ffc, 0);
        fdc.write(status, 0xe0, 1);
        expect((fdc.read(status, revolution - 1) & 0x13) == 1,
               "Read Track did not wait for the next index");
        const Tick period = fm ? 2 * bytePeriod : bytePeriod;
        std::vector<std::uint8_t> stream(revolution / period);
        for (std::size_t i = 0; i < stream.size(); ++i) {
            const auto tick = revolution + i * period;
            expect(fdc.dmaRequest(tick), "Read Track lost a byte position");
            stream[i] = fdc.read(data, tick);
        }
        expect(!fdc.interruptPending(2 * revolution - 1) && fdc.interruptPending(2 * revolution) &&
               (fdc.read(status, 2 * revolution) & 0x1f) == 0, "Read Track did not finish at the next index");
        const std::array<std::uint8_t, 5> id{0xfe, 0, static_cast<std::uint8_t>(fm), 1, 0};
        expect(std::ranges::equal(id, std::span{stream}.subspan(32, 5)), "Read Track did not emit CHRN");
        if (!fm) expect(stream[37] == 0xea && stream[38] == 0x2d && stream[230] == 0xfe,
                        "Read Track emitted the wrong MFM CRC or sector order");
        expect(stream[51] == (fm ? 0xfb : 0xf8) &&
               std::ranges::all_of(std::span{stream}.subspan(52, 128),
                                   [fm](auto value) { return value == (fm ? 0x19 : 0xa5); }),
               "Read Track emitted the wrong data mark or payload");

        fdc.write(status, 0xe0, 2 * revolution + 1);
        expect(fdc.dmaRequest(3 * revolution), "Second Read Track did not reach its index");
        fdc.read(data, 3 * revolution);
        fdc.write(status, 0xd0, 3 * revolution + 1);
        expect(!fdc.dmaRequest(3 * revolution + period) && !fdc.interruptPending(4 * revolution) &&
               std::ranges::equal(fdc.image(0), disk), "Interrupted Read Track altered the disk or raised INTRQ");
    }
}

void checkWriteTrack()
{
    for (const bool fm : {false, true}) {
        auto original = makeDisk();
        Fdc fdc;
        expect(fdc.mount(0, original, 0), "Could not mount disk for Write Track");
        fdc.write(drive, 0x80, 0);
        if (fm) fdc.read(0x0ffc, 0);
        const auto period = fm ? 2 * bytePeriod : bytePeriod;
        const auto gap = static_cast<std::uint8_t>(fm ? 0xff : 0x4e);
        auto missed = fdc;
        missed.write(status, 0xf0, 1);
        expect(!missed.interruptPending(revolution - 1) && missed.interruptPending(revolution) &&
               (missed.read(status, revolution) & 7) == 4 && std::ranges::equal(missed.image(0), original),
               "Write Track without a pre-index byte changed the disk or missed its deadline");
        fdc.write(status, 0xf0, 1);
        expect(fdc.dmaRequest(1), "Write Track did not request a pre-index byte");
        fdc.write(data, gap, 1);
        expect(!fdc.dmaRequest(revolution) && fdc.dmaRequest(revolution + period),
               "Write Track did not pace the first revolution");
        auto gaps = fdc;
        expect(gaps.interruptPending(2 * revolution) &&
               (gaps.read(status, 2 * revolution) & 0x24) == 0x24 &&
               std::ranges::equal(gaps.image(0), original),
               "A track with no representable sectors overwrote the original track");
        fdc.write(status, 0xd0, revolution + period);
        expect(std::ranges::equal(fdc.image(0), original), "Aborted Write Track changed the disk");

        fdc.write(status, 0xf0, revolution + 2 * period);
        expect(fdc.dmaRequest(revolution + 2 * period), "Write Track did not restart");
        fdc.write(data, gap, revolution + 2 * period);
        auto tick = 2 * revolution + period;
        auto send = [&](std::uint8_t value) {
            expect(fdc.dmaRequest(tick), "Write Track missed the scheduled DRQ");
            fdc.write(data, value, tick);
            tick += value == 0xf7 ? 2 * period : period;
        };
        for (unsigned i = 0; i < 30; ++i) send(gap);
        if (!fm) for (unsigned i = 0; i < 3; ++i) send(0xf5);
        for (auto value : {0xfe, 0, 0, 7, 0, 0xf7}) send(value);
        for (unsigned i = 0; i < 12; ++i) send(gap);
        if (!fm) for (unsigned i = 0; i < 3; ++i) send(0xf5);
        send(0xf8);
        for (unsigned i = 0; i < 128; ++i) send(0x5c);
        send(0xf7);
        while (tick < 3 * revolution) send(gap);
        expect(!fdc.interruptPending(3 * revolution - 1) && fdc.interruptPending(3 * revolution) &&
               fdc.read(status, 3 * revolution) == 0, "Write Track did not commit at the next index");

        const auto saved = ace88::D88Image::parse(fdc.image(0), 1);
        expect(saved && saved->track(0, 0).size() == 1, "Written D88 did not contain the formatted track");
        const auto record = saved->track(0, 0).front();
        expect(record.id == ace88::SectorId{0, 0, 7, 0} && record.deleted &&
               record.status == 0 && (record.density == 0x40) == fm &&
               std::ranges::all_of(saved->payload(record), [](auto value) { return value == 0x5c; }) &&
               saved->track(0, 1).size() == 1 && saved->payload(saved->track(0, 1).front())[0] == 0x19,
               "Write Track did not preserve formatted fields and the adjacent track");

        Fdc restored;
        expect(restored.mount(0, saved->bytes(), 0), "Could not reattach the written track");
        restored.write(drive, 0x80, 0);
        if (fm) restored.read(0x0ffc, 0);
        restored.write(status, 0xc0, 0);
        auto first = waitDrq(restored, 0);
        expect(restored.read(data, first) == 0 && restored.read(data, first + period) == 0 &&
               restored.read(data, first + 2 * period) == 7, "Read Address did not find the formatted ID");
        restored.write(status, 0xd0, first + 2 * period);
        restored.write(sector, 7, first + 2 * period);
        restored.write(status, 0x80, first + 2 * period);
        first = waitDrq(restored, first + 2 * period);
        expect(restored.read(data, first) == 0x5c, "Read Sector did not find the formatted data");

        original[ace88::D88Image::protectOffset] = 0x10;
        expect(fdc.mount(0, original, 3 * revolution), "Could not mount a protected disk");
        fdc.write(status, 0xf0, 3 * revolution);
        expect(!fdc.dmaRequest(3 * revolution) && fdc.interruptPending(3 * revolution) &&
               fdc.read(status, 3 * revolution) == 0x40 && std::ranges::equal(fdc.image(0), original),
               "Write Track did not respect write protection");
    }
}

void checkSectorCandidates()
{
    auto image = makeDisk();
    constexpr auto firstHeader = 0x2b0;
    constexpr auto secondHeader = firstHeader + 16 + 128;
    image[firstHeader + 8] = 0xa0;
    image[secondHeader + 2] = 1; // Same ID as the first sector, with usable CRC.
    image[secondHeader + 16] = 0x67;
    Fdc fdc;
    expect(fdc.mount(0, image, 0), "Could not mount sectors with duplicate IDs");
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0x80, 0);
    const auto first = secondId + readLead;
    expect(fdc.dmaRequest(first) && fdc.read(data, first) == 0x67,
           "A bad CRC prevented a later matching ID from being read");

    fdc.write(status, 0xd0, first);
    image[secondHeader + 8] = 0xe0; // The remaining copy has no address mark.
    expect(fdc.mount(0, image, first), "Could not mount disk with missing ID mark");
    fdc.write(status, 0x80, first);
    expect(!fdc.interruptPending(Machine::clockHz - 1) &&
           fdc.interruptPending(Machine::clockHz) && fdc.read(status, Machine::clockHz) == 0x18,
           "Search with only a bad ID CRC did not end with CRC Error and RNF");

    image[firstHeader + 8] = 0;
    image[secondHeader + 2] = 7;
    image[secondHeader + 8] = 0;
    const auto now = Machine::clockHz;
    expect(fdc.mount(0, image, now), "Could not mount a track with non-consecutive record numbers");
    fdc.write(status, 0x90, now);
    auto tick = waitDrq(fdc, now);
    for (unsigned i = 0; i < 128; ++i, tick += bytePeriod) fdc.read(data, tick);
    expect(fdc.read(sector, tick) == 2 && !fdc.dmaRequest(now + secondId + readLead) &&
           fdc.interruptPending(now + 5 * revolution) && fdc.read(status, now + 5 * revolution) == 0x10,
           "Multiple Read skipped the absent ID instead of timing out");
}

void checkWriteLostData()
{
    Fdc fdc;
    const auto original = makeDisk();
    expect(fdc.mount(0, original, 0), "Could not mount disk for write underruns");
    fdc.write(drive, 0x80, 0);
    fdc.write(status, 0xa0, 0);
    constexpr Tick first = firstId + 2 * bytePeriod;
    constexpr Tick deadline = first + 3 * bytePeriod;
    expect(!fdc.interruptPending(deadline - 1) && fdc.dmaRequest(deadline - 1),
           "Write Sector stopped before the first data byte deadline");
    expect(fdc.interruptPending(deadline) && (fdc.read(status, deadline) & 7) == 4 &&
           std::ranges::equal(fdc.image(0), original), "Missing first write byte changed the disk");

    fdc.write(status, 0xa0, deadline);
    const auto supplied = revolution + first + 2 * bytePeriod;
    fdc.write(data, 0x31, supplied);
    expect(!fdc.dmaRequest(supplied), "First write byte did not acknowledge DRQ");
    const auto third = supplied + 2 * bytePeriod;
    expect((fdc.read(status, third) & 7) == 7, "Write underrun did not continue with Lost Data");
    fdc.write(data, 0x73, third);
    const auto done = supplied + 128 * bytePeriod;
    expect(fdc.interruptPending(done) && (fdc.read(status, done) & 7) == 4,
           "Write completion did not retain Lost Data");
    const auto image = ace88::D88Image::parse(fdc.image(0), 1);
    expect(image.has_value(), "Could not parse the sector after write underruns");
    const auto bytes = image->payload(image->track(0, 0).front());
    expect(bytes[0] == 0x31 && bytes[1] == 0 && bytes[2] == 0x73 &&
           std::ranges::all_of(bytes.subspan(3), [](auto value) { return value == 0; }),
           "Write underrun did not zero-fill only the missed bytes");
}

void checkSectorMetadata()
{
    auto image = makeDisk();
    image[0x2b0 + 7] = 0x10; // Deleted data mark.
    image[0x2b0 + 8] = 0xb0; // Data CRC error (the ID field is valid).
    Fdc fdc;
    expect(fdc.mount(0, image, 0), "Could not mount a D88 with sector metadata");
    Tick tick = 0;
    fdc.write(drive, 0x80, tick);
    fdc.write(status, 0xc0, tick);
    constexpr std::array<std::uint8_t, 6> id{0, 0, 1, 0, 0xea, 0x2d};
    tick += 33 * bytePeriod;
    for (const auto value : id) {
        tick += bytePeriod;
        expect((fdc.read(status, tick) & 3) == 3 && fdc.read(data, tick) == value,
               "Read Address CHRN or ID CRC differs");
    }
    expect(fdc.read(status, tick) == 0 && fdc.read(sector, tick) == 0,
           "Read Address status or cylinder copy differs");

    fdc.write(sector, 1, tick);
    fdc.write(status, 0x90, tick); // Even a multiple read terminates on a data CRC error.
    for (unsigned byte = 0; byte < 128; ++byte) {
        tick = byte == 0 ? waitDrq(fdc, tick) : tick + bytePeriod;
        expect((fdc.read(status, tick) & 0x2b) == 0x23, "Read Sector reported CRC before the last byte");
        expect(fdc.read(data, tick) == 0xa5, "Data field of deleted sector differs");
    }
    expect(fdc.interruptPending(tick) && fdc.read(status, tick) == 0x28 && fdc.read(sector, tick) == 1,
           "Data CRC did not terminate the multiple read on the current sector");

    expect(fdc.mount(0, makeDisk(), tick), "Could not restore normal sectors");
    fdc.write(sector, 1, tick);
    fdc.write(status, 0x90, tick);
    for (unsigned record = 1; record <= 2; ++record) {
        for (unsigned byte = 0; byte < 128; ++byte) {
            tick = byte == 0 ? waitDrq(fdc, tick) : tick + bytePeriod;
            expect((fdc.read(status, tick) & 3) == 3 && fdc.read(data, tick) == 0xa5,
                   "Multi-sector read lost a data request");
        }
        expect(fdc.read(sector, tick) == record + 1, "Multi-sector read did not advance the sector register");
    }
    constexpr Tick rotation = Machine::clockHz / 5;
    const auto timeout = tick + 5 * rotation - tick % rotation;
    expect((fdc.read(status, timeout - 1) & 0x13) == 1 &&
           fdc.interruptPending(timeout) && fdc.read(status, timeout) == 0x10,
           "Multi-sector search did not end at the fifth index after the absent sector");
}

struct BootMedia {
    IplRom ipl;
    std::vector<std::uint8_t> disk;
};

BootMedia bootMedia(unsigned drive = 0)
{
    IplRom ipl{};
    const auto loader = std::to_array<std::uint8_t>({
        0x01, 0xfc, 0x0f, 0x3e, static_cast<std::uint8_t>(0x80 | drive), 0xed, 0x79, // Select drive and start motor.
        0x0e, 0xfa, 0x3e, 0x01, 0xed, 0x79,       // Sector 1
        0x0e, 0xf8, 0x3e, 0x80, 0xed, 0x79,       // Read Sector
        0x21, 0x00, 0x80, 0x16, 128,             // HL=8000h, D=byte count
        0x0e, 0xf8, 0xed, 0x78, 0xe6, 0x02, 0x28, 0xf8, // Poll DRQ
        0x0e, 0xfb, 0xed, 0x78, 0x77, 0x23, 0x15, 0x20, 0xef,
        0xc3, 0x00, 0x80,                         // Jump to the disk program
    });
    std::ranges::copy(loader, ipl.begin());
    auto disk = ace88::D88Image::parse(makeDisk(), 1);
    std::array<std::uint8_t, 128> boot{};
    constexpr std::array<std::uint8_t, 6> marker{0x3e, 0xc7, 0x32, 0x00, 0x90, 0x76};
    std::ranges::copy(marker, boot.begin());
    disk->writeSector(0, 0, 0, boot, false);
    return {ipl, {disk->bytes().begin(), disk->bytes().end()}};
}

void checkBusBoot()
{
    const auto boot = bootMedia();
    Machine machine(boot.ipl);
    expect(machine.mountDisk(0, boot.disk), "Could not mount synthetic boot media");
    machine.runUntil(24'000);
    expect(machine.halted() && machine.peek(0x9000) == 0xc7,
           "Guest IPL did not execute the program read from D88");
}

void checkKeyboardIrq()
{
    IplRom ipl{};
    constexpr auto setup = std::to_array<std::uint8_t>({
        0x31, 0xff, 0xff, 0x3e, 0x02, 0xed, 0x47, 0xed, 0x5e, // Stack, I, IM 2
        0x01, 0x00, 0x19, 0x3e, 0xe4, 0xed, 0x79, 0x3e, 0x20, 0xed, 0x79,
        0xfb, 0x76, // EI; HALT
    });
    constexpr auto handler = std::to_array<std::uint8_t>({
        0x01, 0x00, 0x19, 0xed, 0x78, 0x32, 0x00, 0x90, 0xed, 0x78, 0x32, 0x01, 0x90,
        0x3e, 0xe5, 0xed, 0x79, 0xfb, 0x76, // Stop notification and halt again.
    });
    std::ranges::copy(setup, ipl.begin());
    std::ranges::copy(handler, ipl.begin() + 0x0040);
    ipl[0x0220] = 0x40;
    Machine machine(ipl);
    machine.runUntil(200);
    unsigned acks = 0;
    const auto trace = [&acks](BusEvent event) {
        if (event.cycle == BusCycle::InterruptAck && event.data == 0x20) {
            ++acks;
        }
    };
    machine.setKey({'F', true, false});
    machine.runUntil(500, trace);
    machine.setKey({});
    machine.runUntil(800, trace);
    expect(acks == 1 && machine.peek(0x9000) == 0xbd && machine.peek(0x9001) == 'F' && machine.halted(),
           "Configured keyboard vector, response or E5 suppression differs");
}

void writeFixture(const std::filesystem::path& path, std::span<const std::uint8_t> bytes)
{
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    file.close();
    expect(bool(file), "Could not write synthetic CLI fixture");
}

} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t* argv[])
#else
int main(int argc, char* argv[])
#endif
{
    try {
        if (argc == 2) {
            const std::filesystem::path directory(argv[1]);
            const auto boot = bootMedia();
            writeFixture(directory / "boot.rom", boot.ipl);
            writeFixture(directory / "boot-drive1.rom", bootMedia(1).ipl);
            writeFixture(directory / "boot.d88", boot.disk);
            return 0;
        }
        checkReadStart();
        checkHeadSettle();
        checkForceReadyInterrupt();
        checkForceIndexInterrupt();
        checkForceInterruptStatus();
        checkImmediateForceInterrupt();
        checkSeekVerify();
        checkTransfers();
        checkSearchTimeout();
        checkReadAddressPhase();
        checkReadAddressStatus();
        checkSectorPhase();
        checkReadTrack();
        checkWriteTrack();
        checkSectorCandidates();
        checkWriteLostData();
        checkSectorMetadata();
        checkBusBoot();
        checkKeyboardIrq();
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

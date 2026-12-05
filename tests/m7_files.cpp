#include "disk_files.h"

#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace acex1;
using namespace acex1::frontend;

static bool checkRaw2D(Machine& machine, const std::filesystem::path& path)
{
    constexpr auto size = 327680;
    std::vector<std::uint8_t> raw(size);
    for (unsigned sector = 0; sector < size / 256; ++sector) {
        raw[sector * 256] = static_cast<std::uint8_t>(sector / 16);
        raw[sector * 256 + 255] = static_cast<std::uint8_t>(sector % 16 + 1);
    }
    const auto write = [&](std::size_t bytes) {
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char*>(raw.data()), bytes);
        return bool(file);
    };
    if (!write(raw.size())) return false;
    mountDiskFile(machine, path, 1, 1);
    const auto disk = ace88::D88Image::parse(machine.diskImage(1), 1);
    if (!disk || disk->highDensity()) return false;
    for (unsigned cylinder = 0; cylinder < 40; ++cylinder) {
        for (unsigned head = 0; head < 2; ++head) {
            const auto track = disk->track(cylinder, head);
            if (track.size() != 16) return false;
            for (unsigned sector = 0; sector < track.size(); ++sector) {
                const auto& entry = track[sector];
                const auto data = disk->payload(entry);
                if (entry.id != ace88::SectorId{static_cast<std::uint8_t>(cylinder), static_cast<std::uint8_t>(head),
                                                static_cast<std::uint8_t>(sector + 1), 1} ||
                    entry.density != 0 || data.size() != 256 || data.front() != cylinder * 2 + head ||
                    data.back() != sector + 1) return false;
            }
        }
    }
    for (const auto member : {2u, 1u}) {
        if (member == 1 && !write(raw.size() - 1)) return false;
        try {
            mountDiskFile(machine, path, member, 1);
            return false;
        } catch (const std::runtime_error&) {
        }
        if (!std::ranges::equal(machine.diskImage(1), disk->bytes())) return false;
    }
    return true;
}

static bool checkFormattedCopy(const std::filesystem::path& root)
{
    TurboIplRom rom{
        0x01, 0xfc, 0x0f, 0x3e, 0x80, 0xed, 0x79, // Select drive 0 and start the motor.
        0x0e, 0xf8, 0x3e, 0xf0, 0xed, 0x79, 0x21, 0x00, 0x01, // Write Track, HL = format bytes.
        0xed, 0x78, 0xcb, 0x47, 0x28, 0x10, 0xcb, 0x4f, 0x28, 0xf6, // Poll Busy and DRQ.
        0x7e, 0x23, 0x0c, 0x0c, 0x0c, 0xed, 0x79, 0x0d, 0x0d, 0x0d, 0x18, 0xea, 0x76,
    };
    std::fill(rom.begin() + 0x100, rom.end(), 0x4e);
    constexpr std::array<std::uint8_t, 9> id{0xf5, 0xf5, 0xf5, 0xfe, 0, 0, 9, 0, 0xf7};
    constexpr std::array<std::uint8_t, 4> dataMark{0xf5, 0xf5, 0xf5, 0xfb};
    const auto afterId = std::ranges::copy(id, rom.begin() + 0x120).out;
    const auto payload = std::ranges::copy(dataMark, afterId + 12).out;
    std::fill_n(payload, 128, 0x52);
    payload[128] = 0xf7;

    const auto original = root / "format-source.d88";
    const auto copy = root / "formatted-copy.d88";
    const auto blank = ace88::D88Image::blank();
    {
        std::ofstream file(original, std::ios::binary);
        file.write(reinterpret_cast<const char*>(blank.data()), blank.size());
        if (!file) return false;
    }
    Machine machine(rom, {}, Model::X1turbo);
    mountDiskFile(machine, original);
    machine.runUntil(Machine::clockHz);
    if (!machine.halted()) return false;
    std::filesystem::remove(copy);
    saveDiskCopy(machine, copy);
    Machine remounted(rom, {}, Model::X1turbo);
    mountDiskFile(remounted, original);
    if (!std::ranges::equal(remounted.diskImage(0), blank)) return false;
    mountDiskFile(remounted, copy);
    const auto disk = ace88::D88Image::parse(remounted.diskImage(0), 1);
    if (!disk || disk->track(0, 0).size() != 1) return false;
    const auto& sector = disk->track(0, 0).front();
    const auto bytes = disk->payload(sector);
    return sector.id == ace88::SectorId{0, 0, 9, 0} && !sector.deleted && sector.status == 0 &&
           bytes.size() == 128 && std::ranges::all_of(bytes, [](auto byte) { return byte == 0x52; });
}

int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    const std::filesystem::path root(argv[1]);
    std::filesystem::create_directories(root);
    IplRom rom{0x76};
    Machine live(rom), remounted(rom);
    const auto original = ace88::D88Image::blank();
    if (!live.mountDisk(1, original)) return 1;
    live.runUntil(193);
    const auto disk = root / "copy.d88";
    std::filesystem::remove(disk);
    saveDiskCopy(live, disk, 1);
    try {
        saveDiskCopy(live, disk, 1);
        std::cerr << "Disk save overwrote an existing file\n";
        return 1;
    } catch (const std::runtime_error&) {
    }
    mountDiskFile(remounted, disk, 1, 1);
    if (!std::ranges::equal(remounted.diskImage(1), original)) return 1;
    try {
        if (!checkRaw2D(remounted, root / "raw.2D")) {
            std::cerr << "Raw 2D sector layout or validation differs\n";
        } else if (!checkFormattedCopy(root)) {
            std::cerr << "Formatted track save or reload differs\n";
        } else {
            return 0;
        }
    } catch (const std::runtime_error& error) {
        std::cerr << error.what() << '\n';
    }
    return 1;
}

#include "disk_files.h"
#include "localization.h"

#include <cstdio>
#include <fstream>
#include <limits>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace acex1::frontend {
namespace {

bool raw2DExtension(const std::filesystem::path& path)
{
    const auto suffix = path.extension();
    return suffix == ".2d" || suffix == ".2D";
}

std::vector<std::uint8_t> readFile(const std::filesystem::path& path, Message error,
                                   std::streamoff minimum = 1)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw UiError(error);
    }
    const std::streamoff size = file.tellg();
    if (size < minimum || size > std::numeric_limits<std::uint32_t>::max()) {
        throw UiError(error);
    }
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    if (!file.seekg(0).read(reinterpret_cast<char*>(bytes.data()), size) ||
        file.peek() != std::char_traits<char>::eof() || file.bad()) {
        throw UiError(error);
    }
    return bytes;
}

void publishNewFile(std::span<const std::uint8_t> bytes, const std::filesystem::path& destination)
{
    auto temporary = destination;
    temporary += ".acex1.tmp";
#ifdef _WIN32
    auto* output = _wfopen(temporary.c_str(), L"wbx");
#else
    auto* output = std::fopen(temporary.c_str(), "wbx");
#endif
    if (!output) {
        throw UiError(Message::TemporaryFile);
    }
    const bool written = std::fwrite(bytes.data(), 1, bytes.size(), output) == bytes.size();
    const bool closed = std::fclose(output) == 0;
    bool published = false;
    std::error_code error;
    if (written && closed) {
#ifdef _WIN32
        published = MoveFileExW(temporary.c_str(), destination.c_str(), 0) != 0;
#else
        std::filesystem::create_hard_link(temporary, destination, error);
        published = !error;
#endif
    }
#ifdef _WIN32
    if (!published) {
        std::filesystem::remove(temporary, error);
    }
#else
    std::filesystem::remove(temporary, error);
#endif
    if (!published) {
        throw UiError(Message::SaveDiskFailed);
    }
}

} // namespace

void mountDiskFile(Machine& machine, const std::filesystem::path& path, unsigned member, unsigned drive)
{
    if (raw2DExtension(path)) {
        if (member != 1) throw UiError(Message::One2DMember);
        const auto raw = readFile(path, Message::Read2D);
        const auto disk = ace88::D88Image::wrapRaw2D(raw);
        if (disk.empty()) throw UiError(Message::Invalid2DSize);
        if (!machine.mountDisk(drive, disk)) throw UiError(Message::Mount2DFailed);
        return;
    }
    const auto bytes = readFile(path, Message::ReadD88, ace88::D88Image::minimumHeaderSize);
    if (!machine.mountDisk(drive, bytes, member)) {
        throw UiError(Message::MountD88Failed);
    }
}

void saveDiskCopy(const Machine& machine, const std::filesystem::path& destination, unsigned drive)
{
    if (raw2DExtension(destination)) throw UiError(Message::D88CopyFormat);
    const auto image = machine.diskImage(drive);
    if (image.empty()) throw UiError(Message::NoDisk);
    publishNewFile(image, destination);
}

void mountTapeFile(Machine& machine, const std::filesystem::path& path)
{
    if (!machine.mountTape(readFile(path, Message::ReadTape, 5))) {
        throw UiError(Message::InvalidTape);
    }
}

} // namespace acex1::frontend

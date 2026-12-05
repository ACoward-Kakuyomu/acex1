#include "rom_files.h"
#include "localization.h"

#include <algorithm>
#include <fstream>
#include <span>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace acex1::frontend {
namespace {

std::optional<unsigned> font1616Offset(unsigned row, unsigned column)
{
    auto lead = 0x81 + (row - 0x21) / 2;
    if (lead >= 0xa0) lead += 0x40;
    auto trail = column + (row & 1 ? 0x1f : 0x7e);
    if ((row & 1) && trail >= 0x7f) ++trail;
    const auto code = (lead << 8) | trail;
    constexpr unsigned bytesPerGlyph = KanjiRom::rows * 2;
    if (code >= 0x8140 && code < 0x84c0) return (code - 0x8140) * bytesPerGlyph;
    if (code >= 0x8890 && code < 0xa000) return 0x7000 + (code - 0x8890) * bytesPerGlyph;
    if (code >= 0xe040 && code < 0xeab0) return 0x35e00 + (code - 0xe040) * bytesPerGlyph;
    return {};
}

void loadImage(const std::filesystem::path& path, std::span<std::uint8_t> destination,
               const UiError& error, std::span<const std::size_t> allowed, std::size_t shortLimit = 0)
{
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file) {
        throw error;
    }

    const auto length = static_cast<std::streamoff>(file.tellg());
    if (length <= 0 || (length > static_cast<std::streamoff>(shortLimit) &&
                        std::ranges::find(allowed, static_cast<std::size_t>(length)) == allowed.end())) {
        throw error;
    }
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(destination.data()), length) ||
        file.peek() != std::char_traits<char>::eof() || file.bad()) {
        throw error;
    }
}

} // namespace

std::filesystem::path executableDirectory(const std::filesystem::path& invocation)
{
#ifdef _WIN32
    std::wstring buffer(32768, L'\0');
    const auto size = GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
    if (!size || size >= buffer.size()) throw UiError(Message::FindExeFolder);
    buffer.resize(size);
    return std::filesystem::path(buffer).parent_path();
#else
    return std::filesystem::absolute(invocation).parent_path();
#endif
}

TurboIplRom loadIpl(const std::filesystem::path& path)
{
    TurboIplRom image;
    image.fill(0xff);
    constexpr std::array lengths{IplRom{}.size(), TurboIplRom{}.size()};
    loadImage(path, image, UiError(Message::ReadIpl), lengths, 2048);
    return image;
}

FontRom loadFont(const std::filesystem::path& path)
{
    FontRom image;
    loadImage(path, image, UiError(Message::ReadFont8), std::array{image.size()});
    return image;
}

FontRom16 loadFont16(const std::filesystem::path& path)
{
    FontRom16 image;
    loadImage(path, image, UiError(Message::ReadFont16), std::array{image.size()});
    return image;
}

std::shared_ptr<const KanjiRom> loadKanji(const std::filesystem::path& directory,
                                         const std::filesystem::path& font1616)
{
    if (directory.empty() && font1616.empty()) return {};
    auto kanji = std::make_shared<KanjiRom>();
    if (!font1616.empty()) {
        std::vector<std::uint8_t> bytes(306176);
        loadImage(font1616, bytes, UiError(Message::ReadKanjiFont), std::array{bytes.size()});
        for (unsigned row = 0x21; row <= 0x77; ++row) {
            for (unsigned column = 0x21; column <= 0x7e; ++column) {
                const auto slot = kanjiSlot(row, column);
                const auto offset = font1616Offset(row, column);
                if (!slot || !offset) continue;
                auto& glyph = kanji->glyphs[*slot];
                for (unsigned line = 0; line < glyph.size(); ++line) {
                    glyph[line] = {bytes[*offset + line * 2], bytes[*offset + line * 2 + 1]};
                }
            }
        }
    }
    if (!directory.empty()) {
        constexpr std::array chips{std::array{"kanji4.rom", "kanji2.rom"}, std::array{"kanji3.rom", "kanji1.rom"}};
        std::array<std::uint8_t, 32768> bytes;
        constexpr unsigned glyphsPerChip = bytes.size() / KanjiRom::rows;
        for (unsigned block = 0; block < chips.size(); ++block) {
            for (unsigned half = 0; half < chips[block].size(); ++half) {
                const auto chip = chips[block][half];
                loadImage(directory / chip, bytes, UiError(Message::ReadKanjiRom, chip), std::array{bytes.size()});
                for (unsigned glyph = 0; glyph < glyphsPerChip; ++glyph) {
                    auto& target = kanji->glyphs[block * glyphsPerChip + glyph];
                    for (unsigned line = 0; line < target.size(); ++line) {
                        target[line][half] = bytes[glyph * KanjiRom::rows + line];
                    }
                }
            }
        }
    }
    return kanji;
}

} // namespace acex1::frontend

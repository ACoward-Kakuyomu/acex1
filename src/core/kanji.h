#pragma once

#include <array>
#include <cstdint>
#include <optional>

namespace acex1 {

struct KanjiRom {
    static constexpr unsigned rows = 16;
    static constexpr unsigned glyphsPerBank = 256;
    using Row = std::array<std::uint8_t, 2>;
    using Glyph = std::array<Row, rows>;
    std::array<Glyph, 32 * glyphsPerBank> glyphs{};
};

// The ROM address splits a JIS row into blocks of 8 rows by 32 columns.
constexpr std::optional<unsigned> kanjiSlot(unsigned row, unsigned column)
{
    if (column < 0x21 || column > 0x7e) return {};
    const auto group = (column >> 5) - 1;
    unsigned bank;
    if ((row >= 0x21 && row <= 0x27) || (row >= 0x70 && row <= 0x77)) {
        constexpr std::array banks{0u, 2u, 1u};
        bank = (row >= 0x70 ? 28 : 0) + banks[group];
    } else if (row >= 0x30 && row <= 0x6f) {
        bank = 4 + 6 * ((row - 0x30) >> 4) + ((row >> 3) & 1) + 2 * group;
    } else {
        return {};
    }
    return bank * KanjiRom::glyphsPerBank + (row & 7) * 32 + (column & 31);
}

} // namespace acex1

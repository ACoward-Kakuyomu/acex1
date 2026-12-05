#pragma once

#include "model.h"
#include "kanji.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

namespace acex1 {

using FontRom = std::array<std::uint8_t, 256 * 8>;
using FontRom16 = std::array<std::uint8_t, 256 * 16>;

struct VideoFrame {
    static constexpr int width = 640;
    static constexpr int standardHeight = 200;
    static constexpr int highResolutionHeight = 400;
    int height = standardHeight;
    std::vector<std::uint32_t> pixels;
};

class Video {
public:
    explicit Video(const FontRom& font, Model model = Model::X1, const std::optional<FontRom16>& tallFont = {},
                   const std::shared_ptr<const KanjiRom>& kanji = {});

    void reset();
    void setNarrow(bool narrow) { narrow_ = narrow; }
    std::uint8_t read(std::uint16_t address, std::uint64_t tick) const;
    void write(std::uint16_t address, std::uint8_t data, std::uint64_t tick);
    void writeBitmapTogether(std::uint16_t address, std::uint8_t data);
    std::uint8_t readKanji(unsigned port);
    void writeKanji(unsigned port, std::uint8_t data);
    std::uint8_t status(std::uint64_t tick) const;
    void render(std::uint64_t tick, VideoFrame& frame) const;

private:
    struct Beam {
        int column;
        int line;
        int frame;
    };
    enum class AnalogMode { FullColor, TwoPages, Colors64, Colors8 };

    int rasterHeight() const { return registers_[9] + 1; }
    int totalRasterLines() const { return (registers_[4] + 1) * rasterHeight() + registers_[5]; }
    unsigned startAddress() const { return (registers_[12] << 8) | registers_[13]; }
    Beam beamAt(std::uint64_t tick) const;
    unsigned glyphOffsetAt(std::uint64_t tick) const;
    unsigned fastGlyphCell(bool programmable) const;
    unsigned pcgOffset(std::uint16_t address, std::uint64_t tick) const;
    std::uint8_t kanjiDotRow(unsigned address, unsigned line) const;
    bool highResolution() const { return (screenControl_ & 1) != 0; }
    bool uses400LineLayout() const;
    unsigned accessPage() const { return (screenControl_ >> 4) & 1; }
    bool analogEnabled() const { return (analogControl_ & 0x80) != 0; }
    AnalogMode analogMode() const;
    unsigned analogPaletteIndex(std::uint16_t address) const;
    void resetAnalogPalette();
    void renderAnalog(VideoFrame& frame, int columns, int cellWidth) const;
    std::array<std::uint8_t, 3> bitmapCell(unsigned page, unsigned offset) const;
    unsigned bitmapRasterOffset(int y, bool high) const;

    static constexpr unsigned textMask = 0x7ff;
    static constexpr unsigned planeSize = 0x4000;
    static constexpr std::array<std::uint8_t, 3> defaultBitmapPalette{0xaa, 0xcc, 0xf0};
    FontRom font_;
    std::optional<FontRom16> tallFont_;
    Model model_;
    std::array<std::uint8_t, textMask + 1> codes_{};
    std::array<std::uint8_t, textMask + 1> attributes_{};
    std::array<std::uint8_t, textMask + 1> kanjiAttributes_{};
    std::shared_ptr<const KanjiRom> kanji_;
    std::optional<unsigned> kanjiGlyph_;
    std::uint16_t kanjiAddress_ = 0;
    unsigned kanjiRow_ = 0;
    unsigned kanjiReadHalves_ = 0;
    std::array<FontRom, 3> pcg_{};
    using BitmapPage = std::array<std::array<std::uint8_t, planeSize>, 3>;
    std::array<BitmapPage, 2> bitmap_{};
    std::array<std::uint8_t, 3> bitmapPalette_ = defaultBitmapPalette;
    std::uint8_t bitmapPriority_ = 0;
    std::array<std::uint8_t, 16> registers_{};
    std::uint8_t index_ = 0;
    std::uint8_t screenControl_ = 0;
    std::uint8_t displayControl_ = 0;
    std::array<std::uint16_t, 4096> analogPalette_{};
    std::array<std::uint8_t, 8> analogTextPalette_{};
    std::uint8_t analogControl_ = 0;
    std::uint8_t analogPaletteControl_ = 0;
    std::uint8_t analogPriority_ = 0;
    std::uint8_t analogAddressLatch_ = 0;
    bool narrow_ = false;
};

} // namespace acex1

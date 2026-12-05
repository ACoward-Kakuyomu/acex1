#include "machine.h"

#include <algorithm>

namespace acex1 {
namespace {

constexpr std::array<std::uint32_t, 8> palette{
    0x000000, 0x0000ff, 0xff0000, 0xff00ff, 0x00ff00, 0x00ffff, 0xffff00, 0xffffff,
};

unsigned colorAt(const std::array<std::uint8_t, 3>& planes, unsigned bit)
{
    return ((planes[0] & bit) ? 1 : 0) | ((planes[1] & bit) ? 2 : 0) |
           ((planes[2] & bit) ? 4 : 0);
}

// Expand B/R/G bits into the low bits of three component nibbles.
constexpr unsigned spreadColor(unsigned index)
{
    return (index & 1) | ((index & 2) << 3) | ((index & 4) << 6);
}

constexpr std::uint32_t rgb12(unsigned color)
{
    return (((color >> 4) & 15) * 17 << 16) | (((color >> 8) & 15) * 17 << 8) | ((color & 15) * 17);
}

} // namespace

Video::Video(const FontRom& font, Model model, const std::optional<FontRom16>& tallFont,
             const std::shared_ptr<const KanjiRom>& kanji)
    : font_(font), tallFont_(tallFont), model_(model), kanji_(kanji)
{
    if (model_ == Model::X1turboZ) resetAnalogPalette();
}

void Video::resetAnalogPalette()
{
    for (unsigned i = 0; i < analogPalette_.size(); ++i) analogPalette_[i] = i;
    for (unsigned i = 0; i < analogTextPalette_.size(); ++i) {
        analogTextPalette_[i] = ((i & 1) ? 3 : 0) | ((i & 2) ? 12 : 0) | ((i & 4) ? 48 : 0);
    }
    analogControl_ = analogPaletteControl_ = analogPriority_ = analogAddressLatch_ = 0;
}

void Video::reset()
{
    registers_.fill(0);
    bitmap_ = {};
    bitmapPalette_ = defaultBitmapPalette;
    bitmapPriority_ = 0;
    index_ = 0;
    screenControl_ = 0;
    displayControl_ = 0;
    narrow_ = false;
    kanjiGlyph_.reset();
    kanjiAddress_ = kanjiRow_ = kanjiReadHalves_ = 0;
    if (model_ == Model::X1turboZ) resetAnalogPalette();
}

Video::AnalogMode Video::analogMode() const
{
    if (narrow_ && !highResolution()) {
        return (analogControl_ & 0x10) ? AnalogMode::TwoPages : AnalogMode::FullColor;
    }
    return highResolution() && !narrow_ ? AnalogMode::Colors8 : AnalogMode::Colors64;
}

unsigned Video::analogPaletteIndex(std::uint16_t address) const
{
    const auto index = ((address & 0xff) << 4) | (analogAddressLatch_ >> 4);
    switch (analogMode()) {
    case AnalogMode::FullColor: return index;
    case AnalogMode::TwoPages: return (index & 0xccc) >> (2 * accessPage());
    case AnalogMode::Colors64: return index & 0xccc;
    case AnalogMode::Colors8: return ((index & 0x888) >> 3) * 15;
    }
    return index;
}

Video::Beam Video::beamAt(std::uint64_t tick) const
{
    constexpr auto standardDotHz = 42'954'545u / 3;
    constexpr auto highResolutionDotHz = 21'052'600u;
    const auto dotHz = uses400LineLayout() ? highResolutionDotHz : standardDotHz;
    const auto characterHz = dotHz / (narrow_ ? 16 : 8);
    const auto columns = registers_[0] + 1;
    const auto lines = totalRasterLines();
    const auto frameClocks = columns * lines;
    const auto blinkClocks = frameClocks * 64u;
    const auto clocks = ((tick / Machine::clockHz) % blinkClocks) * characterHz +
        (tick % Machine::clockHz) * characterHz / Machine::clockHz;
    const auto phase = clocks % blinkClocks;
    return {static_cast<int>(phase % columns),
            static_cast<int>(phase / columns % lines),
            static_cast<int>(phase / frameClocks)};
}

std::uint8_t Video::status(std::uint64_t tick) const
{
    const auto line = beamAt(tick).line;
    const auto syncLine = registers_[7] * rasterHeight();
    const auto syncWidth = registers_[3] >> 4;
    return (line < registers_[6] * rasterHeight() ? 0x80 : 0) |
           (line >= syncLine && line < syncLine + (syncWidth ? syncWidth : 16) ? 0x04 : 0);
}

unsigned Video::glyphOffsetAt(std::uint64_t tick) const
{
    const auto beam = beamAt(tick);
    const auto height = rasterHeight();
    const auto address = (startAddress() + beam.line / height * registers_[1] + beam.column) & textMask;
    const auto raster = beam.line % height / (uses400LineLayout() ? 2 : 1);
    return codes_[address] * 8 + raster % 8;
}

unsigned Video::fastGlyphCell(bool programmable) const
{
    constexpr std::array<unsigned, 4> candidates{0x7ff, 0x3ff, 0x5ff, 0x1ff};
    const auto selected = std::ranges::find_if(candidates, [&](unsigned cell) {
        return ((attributes_[cell] & 0x20) != 0) == programmable;
    });
    return selected == candidates.end() ? 0x3ffu : *selected;
}

unsigned Video::pcgOffset(std::uint16_t address, std::uint64_t tick) const
{
    if (screenControl_ & 0x20) {
        return codes_[fastGlyphCell(true)] * 8 + ((address >> 1) & 7);
    }
    return glyphOffsetAt(tick);
}

std::uint8_t Video::read(std::uint16_t address, std::uint64_t tick) const
{
    if (address >= planeSize) {
        return bitmap_[accessPage()][address / planeSize - 1][address % planeSize];
    }
    switch (address >> 12) {
    case 2: return attributes_[address & textMask];
    case 3: return model_ != Model::X1 && (address & 0x0800) ? kanjiAttributes_[address & textMask] :
                                                codes_[address & textMask];
    }
    const auto page = address >> 8;
    if (model_ == Model::X1turboZ) {
        if (address == 0x1fb0) return analogControl_;
        if ((address & 0xfff0) == 0x1fd0) return screenControl_;
        if (address == 0x1fe0) return displayControl_;
        if (analogEnabled()) {
            if (address >= 0x1fb8 && address <= 0x1fbf) return analogTextPalette_[address & 7];
            if (address == 0x1fc0) return analogPriority_;
            if (address == 0x1fc5) return analogPaletteControl_;
            if (page >= 0x10 && page <= 0x12 && (analogPaletteControl_ & 0x88) == 0x88) {
                const auto value = analogPalette_[analogPaletteIndex(address)] >> (4 * (page - 0x10));
                return analogAddressLatch_ | (value & 15);
            }
        }
    }
    if (page >= 0x15 && page <= 0x17) return pcg_[page - 0x15][pcgOffset(address, tick)];
    if (page == 0x14) {
        if (kanji_ && (screenControl_ & 0x20)) {
            const auto cell = fastGlyphCell(false);
            if (kanjiAttributes_[cell] & 0x80) return kanjiDotRow(cell, address & 15);
            const auto code = codes_[cell];
            if ((screenControl_ & 0x40) && tallFont_) return (*tallFont_)[code * 16 + (address & 15)];
            return font_[code * 8 + ((address >> 1) & 7)];
        }
        const auto offset = glyphOffsetAt(tick);
        if ((screenControl_ & 0x40) && tallFont_) {
            const auto beam = beamAt(tick);
            return (*tallFont_)[(offset / 8) * 16 + beam.line % rasterHeight() % 16];
        }
        return font_[offset];
    }
    return 0xff;
}

std::uint8_t Video::kanjiDotRow(unsigned address, unsigned line) const
{
    const auto attribute = kanjiAttributes_[address];
    const auto slot = ((attribute & 0x1f) << 8) | codes_[address];
    return kanji_->glyphs[slot][line][(attribute >> 6) & 1];
}

void Video::writeKanji(unsigned port, std::uint8_t data)
{
    if (!kanji_) return;
    switch (port) {
    case 0: kanjiAddress_ = (kanjiAddress_ & 0xff00) | data; break;
    case 1: kanjiAddress_ = (kanjiAddress_ & 0xff) | (data << 8); break;
    case 2:
        kanjiGlyph_.reset();
        if (kanjiAddress_ >= 0x100) {
            const auto base = kanjiAddress_ >= 0x4000 ? 0x4000u : 0x100u;
            const auto offset = kanjiAddress_ - base;
            const auto row = (base == 0x4000 ? 0x30 : 0x21) + offset / 0x600;
            if (base == 0x4000 || row <= 0x28) {
                kanjiGlyph_ = kanjiSlot(row, 0x20 + (offset % 0x600) / 16);
            }
        }
        kanjiRow_ = kanjiReadHalves_ = 0;
        break;
    }
}

std::uint8_t Video::readKanji(unsigned half)
{
    if (!kanji_) return 0xff;
    if (kanjiAddress_ < 0x100) {
        if (half) return 0;
        if (kanjiAddress_ >= 0x21 && kanjiAddress_ <= 0x28) return 1 + (kanjiAddress_ - 0x21) * 6;
        if (kanjiAddress_ >= 0x30 && kanjiAddress_ <= 0x4f) return 0x40 + (kanjiAddress_ - 0x30) * 6;
        return 0;
    }
    const auto data = kanjiGlyph_ ? kanji_->glyphs[*kanjiGlyph_][kanjiRow_][half] : 0;
    kanjiReadHalves_ |= 1u << half;
    if (kanjiReadHalves_ == 3) {
        kanjiRow_ = (kanjiRow_ + 1) % KanjiRom::rows;
        kanjiReadHalves_ = 0;
    }
    return data;
}

void Video::write(std::uint16_t address, std::uint8_t data, std::uint64_t tick)
{
    const auto page = address >> 8;
    if (address >= planeSize) {
        bitmap_[accessPage()][address / planeSize - 1][address % planeSize] = data;
    } else if (model_ != Model::X1 && (address & 0xfff0) == 0x1fd0) {
        screenControl_ = data;
    } else if (model_ != Model::X1 && address == 0x1fe0) {
        displayControl_ = data;
    } else if (model_ == Model::X1turboZ && address == 0x1fb0) {
        analogControl_ = data;
    } else if (analogEnabled() && address >= 0x1fb8 && address <= 0x1fbf) {
        analogTextPalette_[address & 7] = data;
    } else if (analogEnabled() && address == 0x1fc0) {
        analogPriority_ = data;
    } else if (analogEnabled() && address == 0x1fc5) {
        analogPaletteControl_ = data;
    } else if (page >= 0x10 && page <= 0x12) {
        analogAddressLatch_ = data & 0xf0;
        if (!analogEnabled()) {
            bitmapPalette_[page - 0x10] = data;
        } else if ((analogPaletteControl_ & 0x88) == 0x80) {
            const unsigned shift = 4 * (page - 0x10);
            auto& entry = analogPalette_[analogPaletteIndex(address)];
            entry = (entry & ~(15u << shift)) | ((data & 15u) << shift);
        }
    } else if (page == 0x13) {
        bitmapPriority_ = data;
    } else if (address == 0x1800) {
        index_ = data & 0x1f;
    } else if (address == 0x1801 && index_ < registers_.size()) {
        constexpr std::array<std::uint8_t, 16> masks{
            0xff, 0xff, 0xff, 0xff, 0x7f, 0x1f, 0x7f, 0x7f,
            0xff, 0x1f, 0x7f, 0x1f, 0x3f, 0xff, 0x3f, 0xff,
        };
        registers_[index_] = data & masks[index_];
    } else if (page >= 0x15 && page <= 0x17) {
        pcg_[page - 0x15][pcgOffset(address, tick)] = data;
    } else if (address >> 12 == 2) {
        attributes_[address & textMask] = data;
    } else if (address >> 12 == 3) {
        auto& ram = model_ != Model::X1 && (address & 0x0800) ? kanjiAttributes_ : codes_;
        ram[address & textMask] = data;
    }
}

void Video::writeBitmapTogether(std::uint16_t address, std::uint8_t data)
{
    constexpr std::array<unsigned, 4> planeMasks{7, 6, 5, 3};
    const auto mask = planeMasks[address / planeSize];
    auto& page = bitmap_[accessPage()];
    for (unsigned plane = 0; plane < page.size(); ++plane) {
        if (mask & (1u << plane)) {
            page[plane][address % planeSize] = data;
        }
    }
}

std::array<std::uint8_t, 3> Video::bitmapCell(unsigned page, unsigned offset) const
{
    return {bitmap_[page][0][offset], bitmap_[page][1][offset], bitmap_[page][2][offset]};
}

bool Video::uses400LineLayout() const
{
    // Legacy software can reprogram the CRTC to 200 lines while SCRN still
    // selects the 24 kHz single-page mode.
    return highResolution() && (!(screenControl_ & 2) || analogEnabled() ||
        totalRasterLines() > VideoFrame::highResolutionHeight ||
        registers_[6] * rasterHeight() > VideoFrame::standardHeight);
}

unsigned Video::bitmapRasterOffset(int y, bool high) const
{
    return (y % rasterHeight() / (high ? 2 : 1) & 7) * (textMask + 1);
}

void Video::renderAnalog(VideoFrame& frame, int columns, int cellWidth) const
{
    std::array<std::uint32_t, 8> textColors{};
    for (unsigned i = 0; i < textColors.size(); ++i) {
        const auto color = analogTextPalette_[i];
        textColors[i] = (((color >> 2) & 3) * 85 << 16) |
                        (((color >> 4) & 3) * 85 << 8) | ((color & 3) * 85);
    }
    const auto mode = analogMode();
    const bool low = !highResolution();
    const bool splitAddress = narrow_;
    const unsigned addressMask = splitAddress ? 0x3ff : textMask;
    const unsigned selected = (screenControl_ >> 3) & 1;
    const bool overlay = mode == AnalogMode::TwoPages && (analogPriority_ & 0x10);
    const bool pageOneInFront = overlay ? (analogPriority_ & 8) != 0 : selected != 0;
    const auto priority = analogPriority_ & (overlay ? 3 : 1);

    for (int y = 0; y < std::min<int>(registers_[6] * rasterHeight(), frame.height); ++y) {
        const auto rowAddress = startAddress() + y / rasterHeight() * registers_[1];
        const auto raster = bitmapRasterOffset(y, !low);
        const auto page = low ? 0u : (screenControl_ & 2) ? selected : static_cast<unsigned>(y & 1);
        auto* pixels = frame.pixels.data() + y * VideoFrame::width;
        for (int column = 0; column < columns; ++column) {
            const auto offset = raster | ((rowAddress + column) & addressMask);
            const auto first = bitmapCell(page, offset);
            const auto second = bitmapCell(splitAddress ? page : 1, offset | (splitAddress ? 0x400 : 0));
            std::array<std::uint8_t, 3> third{}, fourth{};
            if (low && splitAddress) {
                third = bitmapCell(1, offset);
                fourth = bitmapCell(1, offset | 0x400);
            }
            for (int dot = 0; dot < cellWidth; ++dot, ++pixels) {
                const auto bit = 0x80 >> (dot * 8 / cellWidth);
                const auto color = spreadColor(colorAt(first, bit));
                unsigned front = color * 15;
                unsigned back = 0;
                if (mode != AnalogMode::Colors8) {
                    front = (color << 3) | (spreadColor(colorAt(second, bit)) << 2);
                    if (low && splitAddress) {
                        const auto pageOne = (spreadColor(colorAt(third, bit)) << 1) |
                                             spreadColor(colorAt(fourth, bit));
                        if (mode == AnalogMode::FullColor) {
                            front |= pageOne;
                        } else {
                            if (overlay) back = pageOne;
                            if (pageOneInFront) {
                                back = overlay ? front : 0;
                                front = pageOne;
                            }
                        }
                    }
                }

                const auto text = *pixels;
                if (text && (priority == 0 || priority == 3 ||
                             (!front && (priority == 2 || !back)))) {
                    *pixels = textColors[text];
                } else {
                    *pixels = rgb12(analogPalette_[front ? front : back]);
                }
            }
        }
    }
}

void Video::render(std::uint64_t tick, VideoFrame& frame) const
{
    const bool high = uses400LineLayout();
    const auto rastersPerDot = high ? 2 : 1;
    frame.height = high ? VideoFrame::highResolutionHeight : VideoFrame::standardHeight;
    frame.pixels.assign(VideoFrame::width * frame.height, 0);
    if ((registers_[8] & 0x30) == 0x30) return;
    const auto frameNumber = beamAt(tick).frame;
    const auto height = rasterHeight();
    const auto cellWidth = narrow_ ? 16 : 8;
    const auto stride = registers_[1];
    const auto columns = std::min<int>(stride, VideoFrame::width / cellWidth);
    std::array<bool, VideoFrame::width / 8> previousTop{};

    for (int row = 0; row < registers_[6] && row * height < frame.height; ++row) {
        for (int column = 0; column < columns;) {
            const auto address = (startAddress() + row * stride + column) & textMask;
            const auto code = codes_[address];
            const auto attribute = attributes_[address];
            const auto color = attribute & 7;
            const bool reverse = (attribute & 0x08) != 0;
            const bool blink = (attribute & 0x10) && (frameNumber & 16);
            const auto invert = reverse != blink ? color : 0;
            const bool programmable = (attribute & 0x20) != 0;
            const bool kanji = kanji_ && model_ != Model::X1 && (kanjiAttributes_[address] & 0x80);
            const bool tall = (attribute & 0x40) != 0;
            const bool wide = (attribute & 0x80) != 0;
            const auto previousAddress = (address - stride) & textMask;
            const bool lower = tall && previousTop[column] && codes_[previousAddress] == code;
            previousTop[column] = tall && !lower;
            if (wide && column + 1 < columns) {
                previousTop[column + 1] = false;
            }

            const auto x = column * cellWidth;
            const auto width = cellWidth * (wide ? 2 : 1);
            for (int raster = 0; raster < height && row * height + raster < frame.height; ++raster) {
                const auto line = tall ? (raster + (lower ? height : 0)) / 2 : raster;
                const auto smallLine = line / rastersPerDot;
                const auto glyphOffset = code * 8 + smallLine;
                std::array<std::uint8_t, 3> planes{};
                if (programmable && smallLine < 8) {
                    for (std::size_t plane = 0; plane < planes.size(); ++plane) {
                        planes[plane] = pcg_[plane][glyphOffset];
                    }
                } else if (!programmable && kanji) {
                    const unsigned kanjiLine = high ? line / ((screenControl_ & 4) ? 2 : 1) : line * 2;
                    if (kanjiLine < KanjiRom::rows) planes.fill(kanjiDotRow(address, kanjiLine));
                } else if (!programmable && high && tallFont_ && line < 16) {
                    planes.fill((*tallFont_)[code * 16 + line]);
                } else if (!programmable && (!high || !tallFont_) && smallLine < 8) {
                    planes.fill(font_[glyphOffset]);
                }
                auto* pixels = frame.pixels.data() + (row * height + raster) * VideoFrame::width + x;
                for (int dot = 0; dot < width && x + dot < columns * cellWidth; ++dot) {
                    const auto bit = 0x80 >> (dot * 8 / width);
                    const auto rgb = colorAt(planes, bit);
                    pixels[dot] = (rgb & color) ^ invert;
                }
            }
            column += wide ? 2 : 1;
        }
    }

    if (analogEnabled()) {
        renderAnalog(frame, columns, cellWidth);
        return;
    }
    std::array<std::uint32_t, 8> bitmapColors{};
    for (unsigned i = 0; i < bitmapColors.size(); ++i) {
        bitmapColors[i] = palette[colorAt(bitmapPalette_, 1u << i)];
    }
    const auto displayedPage = (screenControl_ >> 3) & 1;
    const bool interleavePages = high && !(screenControl_ & 2);
    const auto clippedText = (displayControl_ & 8u) ? displayControl_ & 7u : 0u;
    for (int y = 0; y < std::min<int>(registers_[6] * height, frame.height); ++y) {
        const auto rowAddress = startAddress() + y / height * stride;
        const auto rasterOffset = bitmapRasterOffset(y, high);
        const auto page = interleavePages ? (y & 1) : displayedPage;
        auto* pixels = frame.pixels.data() + y * VideoFrame::width;
        for (int column = 0; column < columns; ++column) {
            const auto offset = rasterOffset | ((rowAddress + column) & textMask);
            const auto planes = bitmapCell(page, offset);
            for (int dot = 0; dot < cellWidth; ++dot, ++pixels) {
                const auto index = colorAt(planes, 0x80 >> (dot * 8 / cellWidth));
                if (*pixels == 0 || (bitmapPriority_ & (1u << index))) {
                    *pixels = bitmapColors[index];
                } else {
                    *pixels = *pixels == clippedText ? 0 : palette[*pixels];
                }
            }
        }
    }
}

} // namespace acex1

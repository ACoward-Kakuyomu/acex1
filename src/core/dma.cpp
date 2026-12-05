#include "dma.h"

#include <utility>

namespace acex1 {

Dma::Endpoint Dma::endpoint(unsigned port) const
{
    const auto& p = ports_[port];
    constexpr std::array clocks{4u, 3u, 2u, 4u};
    return {p.address, (p.control & 8) != 0, clocks[p.timing & 3]};
}

void Dma::selectRead(unsigned first)
{
    for (unsigned i = 0; i < 7; ++i) {
        const auto index = (first + i) % 7;
        if (readMask_ & (1u << index)) {
            readIndex_ = index;
            return;
        }
    }
    readIndex_ = 0;
}

std::uint8_t Dma::read(bool drq)
{
    const auto moved = remaining_ ? std::uint16_t(length_ + 1u - remaining_) : length_;
    const std::array<std::uint8_t, 7> values{
        static_cast<std::uint8_t>((endOfBlock_ ? 1 : 0x20) | 0x10 |
                                  (ready(drq) ? 0 : 2) | (pending_ ? 0 : 8)),
        static_cast<std::uint8_t>(moved), static_cast<std::uint8_t>(moved >> 8),
        static_cast<std::uint8_t>(ports_[0].address), static_cast<std::uint8_t>(ports_[0].address >> 8),
        static_cast<std::uint8_t>(ports_[1].address), static_cast<std::uint8_t>(ports_[1].address >> 8),
    };
    if (std::exchange(readStatusNext_, false)) return values[0];
    const auto value = values[readIndex_];
    selectRead((readIndex_ + 1) % 7);
    return value;
}

void Dma::load()
{
    for (auto& port : ports_) port.address = port.start;
    remaining_ = std::uint32_t(length_) + 1;
    endOfBlock_ = false;
}

void Dma::following(Field field, std::uint8_t data)
{
    const auto low = [data](std::uint16_t old) { return (old & 0xff00) | data; };
    const auto high = [data](std::uint16_t old) { return (old & 0x00ff) | (data << 8); };
    switch (field) {
    case Field::ALow: ports_[0].start = low(ports_[0].start); break;
    case Field::AHigh: ports_[0].start = high(ports_[0].start); break;
    case Field::BLow: ports_[1].start = low(ports_[1].start); break;
    case Field::BHigh: ports_[1].start = high(ports_[1].start); break;
    case Field::CountLow: length_ = low(length_); break;
    case Field::CountHigh: length_ = high(length_); break;
    case Field::ATiming: ports_[0].timing = data; break;
    case Field::BTiming: ports_[1].timing = data; break;
    case Field::IrqControl:
        irqControl_ = data;
        if (data & 8) queue(Field::Pulse);
        if (data & 0x10) queue(Field::Vector);
        break;
    case Field::Vector: vector_ = data; break;
    case Field::ReadMask: readMask_ = data & 0x7f; selectRead(0); break;
    case Field::Pulse:
    case Field::Mask:
    case Field::Match:
        break; // Consume parameters for functions outside the transfer subset.
    }
}

void Dma::write(std::uint8_t data)
{
    if (queued_) {
        const auto field = fields_[next_++];
        if (next_ == queued_) next_ = queued_ = 0;
        following(field, data);
        return;
    }

    if (data != 0x87) enabled_ = false;
    if ((data & 0x87) == 0x04) { // WR1
        ports_[0].control = data;
        if (data & 0x40) queue(Field::ATiming);
    } else if ((data & 0x87) == 0) { // WR2
        ports_[1].control = data;
        if (data & 0x40) queue(Field::BTiming);
    } else if (!(data & 0x80)) { // WR0
        wr0_ = data;
        if (data & 8) queue(Field::ALow);
        if (data & 0x10) queue(Field::AHigh);
        if (data & 0x20) queue(Field::CountLow);
        if (data & 0x40) queue(Field::CountHigh);
    } else if ((data & 0x83) == 0x80) { // WR3
        irqEnabled_ = (data & 0x20) != 0;
        if (data & 8) queue(Field::Mask);
        if (data & 0x10) queue(Field::Match);
        enabled_ = (data & 0x40) != 0;
    } else if ((data & 0x83) == 0x81) { // WR4
        wr4_ = data;
        if (data & 4) queue(Field::BLow);
        if (data & 8) queue(Field::BHigh);
        if (data & 0x10) queue(Field::IrqControl);
    } else if ((data & 0xc7) == 0x82) { // WR5
        wr5_ = data;
    } else if ((data & 0x83) == 0x83) { // WR6
        switch (data) {
        case 0x83: break; // Disable DMA.
        case 0x87: enabled_ = true; break;
        case 0x8b: endOfBlock_ = pending_ = false; break;
        case 0xa3: irqEnabled_ = pending_ = inService_ = forceReady_ = false; break;
        case 0xa7: readStatusNext_ = false; selectRead(0); break;
        case 0xab: irqEnabled_ = true; break;
        case 0xaf: irqEnabled_ = false; pending_ = false; break;
        case 0xb3: forceReady_ = true; break;
        case 0xb7: enableAfterReti_ = true; break;
        case 0xbb: queue(Field::ReadMask); break;
        case 0xbf: readStatusNext_ = true; break;
        case 0xc3: *this = {}; break;
        case 0xc7: ports_[0].timing = 0; break;
        case 0xcb: ports_[1].timing = 0; break;
        case 0xcf: forceReady_ = false; load(); break;
        case 0xd3: remaining_ = std::uint32_t(length_) + 1; endOfBlock_ = false; break;
        default: break;
        }
    }
}

void Dma::completeByte()
{
    if (byteMode()) forceReady_ = false;
    for (auto& port : ports_) {
        if (!(port.control & 0x20)) port.address += (port.control & 0x10) ? 1 : -1;
    }
    if (remaining_ && --remaining_ == 0) {
        forceReady_ = false;
        endOfBlock_ = true;
        pending_ = irqEnabled_ && (irqControl_ & 2);
        if (wr5_ & 0x20) load();
        else enabled_ = false;
    }
}

std::uint8_t Dma::acknowledgeInterrupt()
{
    pending_ = false;
    inService_ = true;
    return (irqControl_ & 0x20) ? ((vector_ & 0xf9) | 4) : vector_;
}

} // namespace acex1

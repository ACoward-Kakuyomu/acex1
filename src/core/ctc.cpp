#include "ctc.h"

#include <algorithm>

namespace acex1 {

std::uint8_t Ctc::read(unsigned channel, std::uint64_t tick)
{
    advance(tick);
    const auto& counter = channels_[channel];
    if (counter.deadline == noEvent) {
        return static_cast<std::uint8_t>(counter.remaining);
    }
    const auto clocks = counter.deadline - tick;
    return static_cast<std::uint8_t>((clocks + counter.prescale() - 1) / counter.prescale());
}

void Ctc::write(unsigned channel, std::uint8_t data, std::uint64_t tick)
{
    advance(tick);
    auto& counter = channels_[channel];
    if (counter.loadConstant) {
        counter.loadConstant = false;
        counter.constant = data == 0 ? 256 : data;
        if (counter.deadline == noEvent) {
            counter.remaining = counter.constant;
            counter.waiting = !counter.isCounter() && (counter.control & 8);
            if (!counter.isCounter() && !counter.waiting) {
                counter.deadline = tick + counter.constant * counter.prescale();
            }
        }
        counter.control &= ~2;
    } else if (data & 1) {
        if (data & 2) {
            counter.remaining = read(channel, tick);
            if (counter.remaining == 0) counter.remaining = 256;
            counter.deadline = noEvent;
            counter.waiting = false;
        }
        counter.control = data;
        counter.loadConstant = (data & 4) != 0;
        if (!(data & 0x80)) {
            pending_ &= ~(1u << channel);
        }
    } else if (channel == 0) {
        vector_ = data & 0xf8;
    }
    reschedule();
}

void Ctc::reschedule()
{
    nextEvent_ = noEvent;
    for (const auto& counter : channels_) {
        nextEvent_ = std::min(nextEvent_, counter.deadline);
    }
}

void Ctc::expire(std::uint64_t tick)
{
    do {
        const auto event = nextEvent_;
        for (unsigned channel = 0; channel < channels_.size(); ++channel) {
            auto& counter = channels_[channel];
            if (counter.deadline == event) {
                counter.deadline = event + counter.constant * counter.prescale();
                countZero(channel, event);
            }
        }
        reschedule();
    } while (nextEvent_ <= tick && nextEvent_ != noEvent);
}

void Ctc::countZero(unsigned channel, std::uint64_t tick)
{
    if (channels_[channel].control & 0x80) {
        pending_ |= 1u << channel;
    }
    if (channel == 0) {
        auto& linked = channels_[3];
        if (linked.waiting) {
            linked.waiting = false;
            linked.deadline = tick + linked.constant * linked.prescale();
        } else if (linked.isCounter() && !(linked.control & 2) && --linked.remaining == 0) {
            linked.remaining = linked.constant;
            if (linked.control & 0x80) {
                pending_ |= 1u << 3;
            }
        }
    }
}

std::uint8_t Ctc::acknowledgeInterrupt()
{
    const auto channel = std::countr_zero(pending_);
    const auto mask = 1u << channel;
    pending_ &= ~mask;
    inService_ |= mask;
    return static_cast<std::uint8_t>(vector_ | (channel << 1));
}

} // namespace acex1

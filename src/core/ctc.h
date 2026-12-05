#pragma once

#include <array>
#include <bit>
#include <cstdint>
#include <limits>

namespace acex1 {

// X1 CTC with ZC0 connected to the channel 3 trigger.
class Ctc {
public:
    void advance(std::uint64_t tick)
    {
        if (tick >= nextEvent_ && nextEvent_ != noEvent) {
            expire(tick);
        }
    }
    std::uint8_t read(unsigned channel, std::uint64_t tick);
    void write(unsigned channel, std::uint8_t data, std::uint64_t tick);
    bool interruptPending() const { return std::countr_zero(pending_) < std::countr_zero(inService_); }
    bool inService() const { return inService_ != 0; }
    std::uint8_t acknowledgeInterrupt();
    void reti() { inService_ &= inService_ - 1; }

private:
    static constexpr auto noEvent = std::numeric_limits<std::uint64_t>::max();
    struct Channel {
        unsigned prescale() const { return (control & 0x20) ? 256 : 16; }
        bool isCounter() const { return (control & 0x40) != 0; }
        std::uint64_t deadline = noEvent;
        std::uint8_t control = 3;
        unsigned constant = 256;
        unsigned remaining = 256;
        bool waiting = false;
        bool loadConstant = false;
    };

    void expire(std::uint64_t tick);
    void countZero(unsigned channel, std::uint64_t tick);
    void reschedule();

    std::array<Channel, 4> channels_{};
    std::uint64_t nextEvent_ = noEvent;
    std::uint8_t vector_ = 0;
    std::uint8_t pending_ = 0;
    std::uint8_t inService_ = 0;
};

} // namespace acex1

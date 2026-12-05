#pragma once

#include <ymfm_opm.h>
#include <ymfm_ssg.h>

#include <array>
#include <cstdint>
#include <limits>
#include <vector>

namespace acex1 {

using PcmFrame = std::array<std::int16_t, 2>;

class Sound {
public:
    static constexpr unsigned sampleRate = 62'500;

    Sound();
    Sound(const Sound&) = delete;
    Sound& operator=(const Sound&) = delete;

    void reset();
    void advance(std::uint64_t tick, std::vector<PcmFrame>* pcm);
    void setJoystick(unsigned port, std::uint8_t pressed);
    void selectPsg(std::uint8_t index) { psgIndex_ = index; }
    std::uint8_t readPsg();
    void writePsg(std::uint8_t data);
    void writeOpm(unsigned port, std::uint8_t data) { opm_.write(port, data); }
    std::uint8_t readOpmStatus() { return opm_.read_status(); }
    bool opmIrq() const { return opmPins_.irq; }
    std::uint8_t opmGpio() const { return opmPins_.gpio; }

private:
    static constexpr auto noEvent = std::numeric_limits<std::uint64_t>::max();

    struct PsgPins : ymfm::ymfm_interface {
        std::uint8_t ymfm_external_read(ymfm::access_class type, std::uint32_t port) override;
        std::array<std::uint8_t, 2> inputs{0xff, 0xff};
    };

    struct OpmPins : ymfm::ymfm_interface {
        void reset();
        void expireTimers();
        void ymfm_set_timer(std::uint32_t timer, std::int32_t clocks) override;
        void ymfm_set_busy_end(std::uint32_t clocks) override;
        bool ymfm_is_busy() override;
        void ymfm_update_irq(bool asserted) override { irq = asserted; }
        void ymfm_external_write(ymfm::access_class type, std::uint32_t port, std::uint8_t data) override;

        std::uint64_t tick = 0;
        std::array<std::uint64_t, 2> timers{noEvent, noEvent};
        std::uint64_t busyUntil = 0;
        bool irq = false;
        std::uint8_t gpio = 0;
    };

    PsgPins psgPins_;
    OpmPins opmPins_;
    ymfm::ssg_engine psg_{psgPins_};
    ymfm::ym2151 opm_{opmPins_};
    std::uint8_t psgIndex_ = 0;
    std::uint64_t nextPsg_ = 0;
    std::int32_t psgSum_ = 0;
    std::int32_t psgDc_ = 0;
};

} // namespace acex1

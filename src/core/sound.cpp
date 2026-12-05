#include "machine.h"

#include <algorithm>

namespace acex1 {
namespace {

constexpr auto psgClock = 2'000'000u;
constexpr auto psgTicks = Machine::clockHz / psgClock * ymfm::ssg_engine::CLOCK_DIVIDER;
constexpr auto pcmTicks = Machine::clockHz / Sound::sampleRate;
constexpr auto psgPerFrame = pcmTicks / psgTicks;
constexpr std::array<std::uint8_t, 16> ayRegisterMasks{
    0xff, 0x0f, 0xff, 0x0f, 0xff, 0x0f, 0x1f, 0xff,
    0x1f, 0x1f, 0x1f, 0xff, 0xff, 0x0f, 0xff, 0xff,
};

} // namespace

std::uint8_t Sound::PsgPins::ymfm_external_read(ymfm::access_class type, std::uint32_t port)
{
    return type == ymfm::ACCESS_IO && port < inputs.size() ? inputs[port] : 0xff;
}

void Sound::OpmPins::reset()
{
    tick = busyUntil = 0;
    timers.fill(noEvent);
    irq = false;
    gpio = 0;
}

void Sound::OpmPins::expireTimers()
{
    for (unsigned timer = 0; timer < timers.size(); ++timer) {
        if (timers[timer] == tick) {
            timers[timer] = noEvent;
            m_engine->engine_timer_expired(timer);
        }
    }
}

void Sound::OpmPins::ymfm_set_timer(std::uint32_t timer, std::int32_t clocks)
{
    // The YM2151 input clock matches the main CPU clock.
    timers[timer] = clocks < 0 ? noEvent : tick + clocks;
}

void Sound::OpmPins::ymfm_set_busy_end(std::uint32_t clocks)
{
    busyUntil = tick + clocks;
}

bool Sound::OpmPins::ymfm_is_busy()
{
    return tick < busyUntil;
}

void Sound::OpmPins::ymfm_external_write(ymfm::access_class type, std::uint32_t port, std::uint8_t data)
{
    if (type == ymfm::ACCESS_IO && port == 0) {
        gpio = data;
    }
}

Sound::Sound()
{
    reset();
}

void Sound::reset()
{
    psg_.reset();
    opm_.reset();
    opm_.write_address(0);
    opmPins_.reset();
    psgIndex_ = 0;
    nextPsg_ = psgTicks;
    psgSum_ = psgDc_ = 0;
}

void Sound::setJoystick(unsigned port, std::uint8_t pressed)
{
    if (port < psgPins_.inputs.size()) {
        psgPins_.inputs[port] = ~(pressed & 0x6f);
    }
}

std::uint8_t Sound::readPsg()
{
    return psgIndex_ < ayRegisterMasks.size() ? psg_.read(psgIndex_) : 0xff;
}

void Sound::writePsg(std::uint8_t data)
{
    if (psgIndex_ < ayRegisterMasks.size()) {
        psg_.write(psgIndex_, data & ayRegisterMasks[psgIndex_]);
    }
}

void Sound::advance(std::uint64_t tick, std::vector<PcmFrame>* pcm)
{
    while (true) {
        const auto event = std::min({opmPins_.timers[0], opmPins_.timers[1], nextPsg_});
        if (event > tick || event == noEvent) {
            break;
        }
        opmPins_.tick = event;
        opmPins_.expireTimers();
        if (event != nextPsg_) {
            continue;
        }
        ymfm::ssg_engine::output_data psgOutput;
        psg_.clock();
        psg_.output(psgOutput);
        psgSum_ += psgOutput.data[0] + psgOutput.data[1] + psgOutput.data[2];
        nextPsg_ += psgTicks;
        if (event % pcmTicks != 0) {
            continue;
        }

        ymfm::ym2151::output_data opmOutput;
        opm_.generate(&opmOutput);
        const auto psgLevel = psgSum_ / (psgPerFrame * 4);
        psgSum_ = 0;
        // Remove the PSG's DC offset before adding its mono signal to both speakers.
        psgDc_ += (static_cast<std::int32_t>(psgLevel) * 256 - psgDc_) / 256;
        const auto mono = static_cast<std::int32_t>(psgLevel) - psgDc_ / 256;
        if (pcm) {
            pcm->push_back({static_cast<std::int16_t>(mono + opmOutput.data[0] / 2),
                            static_cast<std::int16_t>(mono + opmOutput.data[1] / 2)});
        }
    }
    opmPins_.tick = tick;
}

} // namespace acex1

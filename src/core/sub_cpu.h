#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <limits>
#include <string_view>

namespace acex1 {

class Tape;

struct KeyState {
    enum class Kind { Character, Function, Keypad };
    static constexpr std::string_view keypadOrder = "74182963"; // E3 byte 2, MSB first.

    static constexpr std::uint8_t keypadBit(char digit)
    {
        const auto position = keypadOrder.find(digit);
        return position == keypadOrder.npos ? 0 : static_cast<std::uint8_t>(0x80 >> position);
    }

    std::uint8_t code = 0;
    bool shift = false;
    bool control = false;
    std::uint8_t keypad = 0;
    Kind kind = Kind::Character;
};

class SubCpu {
public:
    explicit SubCpu(bool turbo = false);
    void setKey(KeyState key);
    bool hasResponse() const { return next_ < length_; }
    bool interruptPending() const { return irq_ || timerIrqs_; }
    void advanceTimers(std::uint64_t tick)
    {
        if (tick >= nextTimerCheck_ && nextTimerCheck_ != noTimerCheck) checkTimers(tick);
    }
    std::uint8_t acknowledgeInterrupt();
    std::uint8_t read();
    void write(std::uint8_t data, Tape& tape, std::uint64_t tick);

private:
    using TimerRecord = std::array<std::uint8_t, 6>;
    struct Timer {
        TimerRecord record{};
        unsigned minutesRemaining = 0;
    };
    static constexpr auto noTimerCheck = std::numeric_limits<std::uint64_t>::max();
    enum class Parameter { None, KeyVector, TvControl, TapeControl, ClockDate, ClockTime, Timer };
    std::uint8_t keyCode() const;
    void publishKeyEvent();
    void replyKey();
    void replyGameKeys();
    std::chrono::sys_seconds clockTime(std::uint64_t tick) const;
    void setClock(Parameter parameter, std::uint64_t tick);
    void scheduleTimerCheck(std::uint64_t tick);
    void checkTimers(std::uint64_t tick);

    bool turbo_;
    KeyState key_;
    Parameter parameter_ = Parameter::None;
    std::uint8_t tvControl_ = 0;
    std::uint8_t keyVector_ = 0;
    bool irq_ = false;
    bool keyEventPending_ = false;
    TimerRecord response_{};
    unsigned next_ = 0;
    unsigned length_ = 0;
    std::chrono::sys_seconds clockBase_;
    std::uint64_t clockBaseTick_ = 0;
    unsigned weekdayOffset_ = 0;
    TimerRecord parameterBytes_{};
    unsigned parameterCount_ = 0;
    std::array<Timer, 8> timers_{};
    unsigned timerSlot_ = 0;
    std::uint64_t nextTimerCheck_ = noTimerCheck;
    std::uint8_t timerIrqs_ = 0;
};

} // namespace acex1

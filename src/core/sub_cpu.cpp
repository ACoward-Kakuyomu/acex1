#include "sub_cpu.h"
#include "machine.h"
#include "tape.h"

#include <algorithm>
#include <bit>
#include <utility>

namespace acex1 {
namespace {

constexpr std::chrono::sys_days clockEpoch{std::chrono::year{1984} / std::chrono::January / 1};
constexpr std::chrono::days gregorianCycle{146'097}; // Date bytes and weekdays repeat every 400 years.
constexpr unsigned secondsPerMinute = 60;
constexpr auto ticksPerMinute = secondsPerMinute * Machine::clockHz;
constexpr std::uint8_t timerSetBase = 0xd0;
constexpr std::uint8_t timerReadBase = 0xd8;

constexpr bool isInterruptTimer(std::uint8_t control)
{
    return (control & 0xc0) == 0x80 && (control & 0x3f) <= 59;
}

constexpr std::uint8_t packedBcd(unsigned value)
{
    return static_cast<std::uint8_t>((value / 10) << 4 | (value % 10));
}

constexpr unsigned unpackBcd(std::uint8_t value)
{
    const auto tens = value >> 4;
    const auto units = value & 0xf;
    return tens <= 9 && units <= 9 ? tens * 10 + units : 100; // Outside every clock field's range.
}

} // namespace

SubCpu::SubCpu(bool turbo) : turbo_(turbo), clockBase_(clockEpoch) {}

std::chrono::sys_seconds SubCpu::clockTime(std::uint64_t tick) const
{
    return clockBase_ + std::chrono::seconds{(tick - clockBaseTick_) / Machine::clockHz};
}

void SubCpu::setClock(Parameter parameter, std::uint64_t tick)
{
    using namespace std::chrono;
    const auto first = parameterBytes_[0];
    const auto middle = parameterBytes_[1];
    const auto last = parameterBytes_[2];
    const auto today = floor<days>(clockTime(tick));
    if (parameter == Parameter::ClockTime) {
        const auto hour = unpackBcd(first);
        const auto minute = unpackBcd(middle);
        const auto second = unpackBcd(last);
        if (hour > 23 || minute > 59 || second > 59) return;
        clockBase_ = today + hours{hour} + minutes{minute} + seconds{second};
        clockBaseTick_ = tick;
        return;
    }

    const auto shortYear = unpackBcd(first);
    const auto suppliedWeekday = middle & 0xf;
    if (shortYear > 99 || suppliedWeekday > 6) return;
    const auto fullYear = static_cast<int>(shortYear) + (shortYear < 80 ? 2000 : 1900);
    const auto date = year{fullYear} / month{static_cast<unsigned>(middle >> 4)} / day{unpackBcd(last)};
    if (!date.ok()) return;
    const sys_days selectedDay{date};
    clockBase_ += selectedDay - today;
    weekdayOffset_ = (suppliedWeekday + 7 - weekday{selectedDay}.c_encoding()) % 7;
}

void SubCpu::scheduleTimerCheck(std::uint64_t tick)
{
    using namespace std::chrono;
    if (std::ranges::none_of(timers_, [](const auto& timer) { return isInterruptTimer(timer.record[0]); })) {
        nextTimerCheck_ = noTimerCheck;
        return;
    }
    const auto now = clockTime(tick);
    const auto elapsedInMinute = (now - floor<minutes>(now)).count() * Machine::clockHz +
                                 (tick - clockBaseTick_) % Machine::clockHz;
    nextTimerCheck_ = tick + (ticksPerMinute - elapsedInMinute);
}

void SubCpu::checkTimers(std::uint64_t tick)
{
    using namespace std::chrono;
    do {
        const auto now = clockTime(nextTimerCheck_);
        nextTimerCheck_ += ticksPerMinute;
        const auto midnight = floor<days>(now);
        const year_month_day date{clockEpoch + (midnight - clockEpoch) % gregorianCycle};
        const auto minuteOfDay = duration_cast<minutes>(now - midnight).count();
        const auto hour = packedBcd(static_cast<unsigned>(minuteOfDay / 60));
        const auto minute = packedBcd(static_cast<unsigned>(minuteOfDay % 60));
        const auto month = static_cast<unsigned>(date.month());
        const auto weekday = (std::chrono::weekday{midnight}.c_encoding() + weekdayOffset_) % 7;
        const auto day = packedBcd(static_cast<unsigned>(date.day()));

        for (unsigned slot = 0; slot < timers_.size(); ++slot) {
            auto& timer = timers_[slot];
            const auto [control, vector, matchMinute, matchHour, monthAndWeekday, matchDay] = timer.record;
            if (!isInterruptTimer(control)) continue;
            if (timer.minutesRemaining != 0) {
                if (--timer.minutesRemaining != 0) continue;
            } else {
                const auto matchMonth = static_cast<unsigned>(monthAndWeekday >> 4);
                const auto matchWeekday = static_cast<unsigned>(monthAndWeekday & 0xf);
                if (((matchMinute & 0x80) == 0 && matchMinute != minute) ||
                    (matchHour != 0xff && matchHour != hour) ||
                    (matchMonth != 0 && matchMonth != month) ||
                    (matchWeekday != 0xf && matchWeekday != weekday) ||
                    (matchDay != 0 && matchDay != day)) continue;
            }
            timer.minutesRemaining = control & 0x3f;
            timerIrqs_ |= 1u << slot;
        }
    } while (nextTimerCheck_ <= tick);
}

void SubCpu::setKey(KeyState key)
{
    const auto previous = keyCode();
    const bool wasFunction = key_.kind == KeyState::Kind::Function;
    key_ = key;
    if (keyVector_ && (keyCode() != previous ||
        (key_.kind == KeyState::Kind::Function) != wasFunction)) {
        keyEventPending_ = true;
        publishKeyEvent();
    }
}

std::uint8_t SubCpu::acknowledgeInterrupt()
{
    if (irq_ || !timerIrqs_) {
        irq_ = false;
        return keyVector_;
    }
    const auto slot = std::countr_zero(timerIrqs_);
    timerIrqs_ &= ~(1u << slot);
    return timers_[slot].record[1];
}

std::uint8_t SubCpu::keyCode() const
{
    if (key_.code || !key_.keypad) return key_.code;
    return KeyState::keypadOrder[std::countl_zero(key_.keypad)];
}

void SubCpu::replyKey()
{
    const auto code = keyCode();
    response_[0] = 0xff ^ (code ? 0x40 : 0) ^
                   (key_.kind == KeyState::Kind::Function ? 0x80 : 0) ^
                   (key_.shift ? 0x02 : 0) ^ (key_.control ? 0x01 : 0);
    response_[1] = code;
    next_ = 0;
    length_ = 2;
}

void SubCpu::replyGameKeys()
{
    response_ = {};
    response_[1] = key_.keypad;
    length_ = 3;
    if (key_.kind == KeyState::Kind::Function) return;
    if (key_.kind == KeyState::Kind::Keypad) {
        switch (key_.code) {
        case '-': response_[2] = 0x20; break;
        case '+': response_[2] = 0x10; break;
        case '*': response_[2] = 0x08; break;
        }
        return;
    }

    constexpr std::string_view letters = "QWEADZXC";
    auto letter = key_.code;
    if (key_.control && letter >= 1 && letter <= 26) letter += 'A' - 1;
    if (letter >= 'a' && letter <= 'z') letter -= 'a' - 'A';
    const auto position = letters.find(static_cast<char>(letter));
    if (position != letters.npos) response_[0] = 0x80 >> position;

    switch (key_.code) {
    case 0x1b: response_[2] = 0x80; break;
    case '1': response_[2] = 0x40; break;
    case '!': if (key_.shift) response_[2] = 0x40; break;
    case '\t': response_[2] = 0x04; break;
    case ' ': response_[2] = 0x02; break;
    case '\r': response_[2] = 0x01; break;
    }
}

std::uint8_t SubCpu::read()
{
    if (!hasResponse()) return 0xff;
    const auto data = response_[next_++];
    publishKeyEvent();
    return data;
}

void SubCpu::publishKeyEvent()
{
    if (!keyEventPending_ || hasResponse() || parameter_ != Parameter::None) return;
    keyEventPending_ = false;
    replyKey();
    irq_ = true;
}

void SubCpu::write(std::uint8_t data, Tape& tape, std::uint64_t tick)
{
    advanceTimers(tick);
    next_ = 0;
    length_ = 0;
    const auto parameter = std::exchange(parameter_, Parameter::None);
    switch (parameter) {
    case Parameter::KeyVector:
        keyVector_ = data;
        irq_ = false;
        keyEventPending_ = false;
        return;
    case Parameter::TvControl:
        tvControl_ = data;
        publishKeyEvent();
        return;
    case Parameter::TapeControl:
        tape.command(data, tick);
        publishKeyEvent();
        return;
    case Parameter::ClockDate:
    case Parameter::ClockTime:
    case Parameter::Timer:
        parameterBytes_[parameterCount_++] = data;
        if (parameterCount_ < (parameter == Parameter::Timer ? parameterBytes_.size() : 3)) {
            parameter_ = parameter;
            return;
        }
        if (parameter == Parameter::Timer) {
            timers_[timerSlot_] = Timer{parameterBytes_};
            timerIrqs_ &= ~(1u << timerSlot_);
        } else {
            setClock(parameter, tick);
        }
        scheduleTimerCheck(tick);
        publishKeyEvent();
        return;
    case Parameter::None:
        break;
    }

    if (data >= timerSetBase && data < timerReadBase) {
        timerSlot_ = data - timerSetBase;
        parameter_ = Parameter::Timer;
        parameterCount_ = 0;
        return;
    }
    if (data >= timerReadBase && data < timerReadBase + timers_.size()) {
        response_ = timers_[data - timerReadBase].record;
        length_ = response_.size();
        return;
    }

    switch (data) {
    case 0xe3:
        if (turbo_) replyGameKeys();
        break;
    case 0xe4:
        parameter_ = Parameter::KeyVector;
        break;
    case 0xe5:
        keyVector_ = 0;
        irq_ = false;
        keyEventPending_ = false;
        break;
    case 0xe6:
        replyKey();
        break;
    case 0xe7:
        parameter_ = Parameter::TvControl;
        break;
    case 0xe8:
        response_[0] = tvControl_;
        length_ = 1;
        break;
    case 0xe9:
        parameter_ = Parameter::TapeControl;
        break;
    case 0xea:
    case 0xeb:
        response_[0] = data == 0xea ? tape.control(tick) : tape.status(tick);
        length_ = 1;
        break;
    case 0xec:
    case 0xee:
        parameter_ = data == 0xec ? Parameter::ClockDate : Parameter::ClockTime;
        parameterCount_ = 0;
        break;
    case 0xed: {
        const auto elapsedDays = std::chrono::floor<std::chrono::days>(clockTime(tick)) - clockEpoch;
        const auto today = clockEpoch + elapsedDays % gregorianCycle;
        const std::chrono::year_month_day date{today};
        const auto weekday = (std::chrono::weekday{today}.c_encoding() + weekdayOffset_) % 7;
        const auto monthAndWeekday = (static_cast<unsigned>(date.month()) << 4) |
                                     weekday;
        response_ = {packedBcd(static_cast<int>(date.year()) % 100),
                     static_cast<std::uint8_t>(monthAndWeekday),
                     packedBcd(static_cast<unsigned>(date.day()))};
        length_ = 3;
        break;
    }
    case 0xef: {
        const auto now = clockTime(tick);
        const auto seconds = static_cast<unsigned>((now - std::chrono::floor<std::chrono::days>(now)).count());
        response_ = {packedBcd(seconds / 3600), packedBcd(seconds / 60 % 60),
                     packedBcd(seconds % 60)};
        length_ = 3;
        break;
    }
    }
    publishKeyEvent();
}

} // namespace acex1

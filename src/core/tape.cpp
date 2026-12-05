#include "machine.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace acex1 {
namespace {

constexpr unsigned sampleRate = 8000;
constexpr unsigned sampleTicks = Machine::clockHz / sampleRate;
constexpr unsigned windingSpeed = 16;

std::uint32_t littleEndian(std::span<const std::uint8_t> bytes)
{
    return bytes[0] | (std::uint32_t(bytes[1]) << 8) |
           (std::uint32_t(bytes[2]) << 16) | (std::uint32_t(bytes[3]) << 24);
}

} // namespace

bool Tape::mount(std::span<const std::uint8_t> image, std::uint64_t tick)
{
    constexpr std::uint8_t signature[]{'T', 'A', 'P', 'E'};
    if (image.size() <= 4) return false;
    const bool hasHeader = std::equal(signature, signature + 4, image.begin());
    if (hasHeader && (image.size() <= 40 || image[0x1b] != 1)) return false;
    if (littleEndian(image.subspan(hasHeader ? 0x1c : 0)) != sampleRate) return false;
    const auto samples = image.subspan(hasHeader ? 40 : 4);
    if (samples.size() > (std::uint64_t(std::numeric_limits<std::uint32_t>::max()) + 7) / 8) return false;
    const std::uint64_t count = hasHeader ? littleEndian(image.subspan(0x20)) : samples.size() * 8ULL;
    if (!count || (count + 7) / 8 != samples.size()) return false;
    bits_.assign(samples.begin(), samples.end());
    duration_ = count * sampleTicks;
    position_ = 0;
    tick_ = tick;
    control_ = 1;
    stopPulse_ = false;
    return true;
}

void Tape::advance(std::uint64_t tick)
{
    const auto elapsed = tick - tick_;
    tick_ = tick;
    if (control_ == 2) {
        position_ += std::min(elapsed, duration_ - position_);
        if (position_ == duration_) control_ = 1;
    } else if (control_ == 3 || control_ == 4) {
        const auto remaining = control_ == 3 ? duration_ - position_ : position_;
        const auto step = std::min(elapsed, (remaining + windingSpeed - 1) / windingSpeed) * windingSpeed;
        position_ = control_ == 3 ? position_ + std::min(step, remaining) : position_ - std::min(step, remaining);
        if (step >= remaining) control_ = 1;
    }
}

void Tape::reset(std::uint64_t tick)
{
    advance(tick);
    control_ = bits_.empty() ? 0 : 1;
    tick_ = 0;
    stopPulse_ = false;
}

void Tape::command(std::uint8_t value, std::uint64_t tick)
{
    advance(tick);
    if (value == 0) {
        bits_.clear();
        duration_ = position_ = 0;
        control_ = 0;
        stopPulse_ = false;
    } else if (!bits_.empty() && value <= 4) {
        control_ = value;
        if (value == 1) stopPulse_ = true;
    }
}

std::uint8_t Tape::control(std::uint64_t tick)
{
    advance(tick);
    return control_;
}

std::uint8_t Tape::status(std::uint64_t tick)
{
    advance(tick);
    if (bits_.empty()) return 0x05;
    return position_ < duration_ ? 0x03 : 0x02;
}

std::uint8_t Tape::portBits(std::uint64_t tick)
{
    advance(tick);
    const auto sample = position_ / sampleTicks;
    const auto high = control_ == 2 && (bits_[sample / 8] & (0x80 >> (sample % 8)));
    return (high ? 2 : 0) | (std::exchange(stopPulse_, false) ? 0 : 1);
}

} // namespace acex1

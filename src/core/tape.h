#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace acex1 {

class Tape {
public:
    bool mount(std::span<const std::uint8_t> image, std::uint64_t tick);
    void reset(std::uint64_t tick);
    void command(std::uint8_t value, std::uint64_t tick);
    std::uint8_t control(std::uint64_t tick);
    std::uint8_t status(std::uint64_t tick);
    std::uint8_t portBits(std::uint64_t tick);

private:
    void advance(std::uint64_t tick);

    std::vector<std::uint8_t> bits_;
    std::uint64_t duration_ = 0;
    std::uint64_t position_ = 0;
    std::uint64_t tick_ = 0;
    std::uint8_t control_ = 0;
    bool stopPulse_ = false;
};

} // namespace acex1

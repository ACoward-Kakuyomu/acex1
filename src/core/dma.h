#pragma once

#include <array>
#include <cstdint>

namespace acex1 {

class Dma {
public:
    struct Endpoint {
        std::uint16_t address;
        bool io;
        unsigned clocks;
    };

    void write(std::uint8_t data);
    std::uint8_t read(bool drq);
    bool armed() const { return enabled_ && remaining_ && (wr0_ & 3) == 1 && mode() != 3; }
    bool ready(bool drq) const { return forceReady_ || (!drq == bool(wr5_ & 8)); }
    bool byteMode() const { return mode() == 0; }
    bool continuous() const { return mode() == 1; }
    Endpoint source() const { return endpoint(sourcePort()); }
    Endpoint destination() const { return endpoint(sourcePort() ^ 1); }
    void completeByte();
    bool interruptPending() const { return pending_ && !inService_; }
    std::uint8_t acknowledgeInterrupt();
    void reti()
    {
        inService_ = false;
        if (enableAfterReti_) enabled_ = true;
        enableAfterReti_ = false;
    }

private:
    enum class Field { ALow, AHigh, CountLow, CountHigh, BLow, BHigh, ATiming, BTiming,
                       Mask, Match, IrqControl, Pulse, Vector, ReadMask };
    struct Port {
        std::uint16_t start = 0;
        std::uint16_t address = 0;
        std::uint8_t control = 0;
        std::uint8_t timing = 0;
    };

    unsigned sourcePort() const { return (wr0_ & 4) ? 0 : 1; }
    unsigned mode() const { return (wr4_ >> 5) & 3; }
    Endpoint endpoint(unsigned port) const;
    void following(Field field, std::uint8_t data);
    void queue(Field field) { fields_[queued_++] = field; }
    void selectRead(unsigned first);
    void load();

    std::array<Port, 2> ports_{};
    std::array<Field, 4> fields_{};
    unsigned queued_ = 0;
    unsigned next_ = 0;
    unsigned readIndex_ = 0;
    std::uint16_t length_ = 0;
    std::uint32_t remaining_ = 0;
    std::uint8_t wr0_ = 0;
    std::uint8_t wr4_ = 0;
    std::uint8_t wr5_ = 0;
    std::uint8_t irqControl_ = 0;
    std::uint8_t vector_ = 0;
    std::uint8_t readMask_ = 1;
    bool readStatusNext_ = false;
    bool enabled_ = false;
    bool forceReady_ = false;
    bool irqEnabled_ = false;
    bool enableAfterReti_ = false;
    bool endOfBlock_ = false;
    bool pending_ = false;
    bool inService_ = false;
};

} // namespace acex1

#pragma once

#include "d88.h"

namespace acex1 {

class Fdc {
public:
    explicit Fdc(bool supports2Hd = false) : supports2Hd_(supports2Hd) {}
    bool mount(unsigned drive, std::span<const std::uint8_t> container, std::uint64_t tick, unsigned member = 1);
    bool eject(unsigned drive, std::uint64_t tick);
    bool moveDisksTo(Fdc& fresh);
    std::span<const std::uint8_t> image(unsigned drive) const;
    bool bootHighDensity() const { return drives_[0].disk && drives_[0].disk->highDensity(); }
    void reset();
    std::uint8_t read(std::uint16_t address, std::uint64_t tick);
    void write(std::uint16_t address, std::uint8_t data, std::uint64_t tick);
    bool interruptPending(std::uint64_t tick);
    bool dmaRequest(std::uint64_t tick);

private:
    enum class Phase { Idle, Seek, Complete, Settle, Search, Read, Write, ReadAddress, ReadTrack, WriteTrack };

    struct Drive {
        std::optional<ace88::D88Image> disk;
        int cylinder = 0;
    };

    bool ready() const { return (control_ & 0x80) && selected().disk.has_value(); }
    unsigned driveNumber() const { return control_ & 3; }
    unsigned side() const { return (control_ >> 4) & 1; }
    bool densityMatches() const { return selected().disk->highDensity() == highDensity_; }
    Drive& selected() { return drives_[driveNumber()]; }
    const Drive& selected() const { return drives_[driveNumber()]; }
    unsigned bytePeriod() const;
    std::uint8_t readRecordType(std::uint64_t tick) const;
    std::uint8_t status(std::uint64_t tick) const;
    bool dataRequested(std::uint64_t tick) const;
    void advance(std::uint64_t tick);
    void advanceIndex(std::uint64_t tick);
    void readyChanged(bool wasReady);
    void command(std::uint8_t value, std::uint64_t tick);
    void seek(std::uint64_t tick);
    void verify(std::uint64_t tick);
    void startTransfer(std::uint64_t tick);
    void beginTransfer(std::uint64_t tick);
    void readTrack(std::uint64_t tick);
    void writeTrack(std::uint64_t tick);
    void writeTrackByte(std::uint8_t value);
    bool commitTrack();
    void waitForMissingId(std::uint64_t tick);
    void advanceByte(std::uint64_t tick);
    void finish(std::uint8_t errors);

    std::array<Drive, 4> drives_{};
    std::vector<std::uint8_t> buffer_;
    std::size_t byte_ = 0;
    std::size_t sectorIndex_ = 0;
    std::uint64_t due_ = 0;
    std::uint64_t indexRevolution_ = 0;
    std::uint64_t trackEnd_ = 0;
    int seekCylinder_ = 0;
    int stepDirection_ = 1;
    std::uint8_t seekTrack_ = 0;
    std::uint8_t control_ = 0;
    std::uint8_t command_ = 0;
    std::uint8_t track_ = 0;
    std::uint8_t sector_ = 1;
    std::uint8_t data_ = 0;
    std::uint8_t errors_ = 0;
    std::uint8_t forceInterruptMask_ = 0;
    Phase phase_ = Phase::Idle;
    bool supports2Hd_;
    bool highDensity_ = false;
    bool fm_ = false;
    bool typeI_ = true;
    bool readCrcError_ = false;
    bool readDeleted_ = false;
    bool irq_ = false;
};

} // namespace acex1

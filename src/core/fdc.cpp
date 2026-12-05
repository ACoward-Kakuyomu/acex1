#include "machine.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace acex1 {
namespace {

constexpr std::uint8_t busy = 0x01;
constexpr std::uint8_t drqOrIndex = 0x02;
constexpr std::uint8_t lostDataOrTrackZero = 0x04;
constexpr std::uint8_t crcError = 0x08;
constexpr std::uint8_t recordNotFound = 0x10;
constexpr std::uint8_t deletedOrHeadLoaded = 0x20;
constexpr std::uint8_t writeProtect = 0x40;
constexpr std::uint8_t notReady = 0x80;
constexpr std::uint8_t forceOnIndex = 0x04;
constexpr auto rotationPeriod = Machine::clockHz / 5;
constexpr auto searchTimeout = 5 * rotationPeriod;
constexpr unsigned postIndexGap = 32;
constexpr unsigned readLeadBytes = 7 + 12 + 2; // ID field, GAP 2, mark and first data byte.
constexpr unsigned slotOverheadBytes = readLeadBytes - 1 + 2 + 33 + 15; // CRC, GAP 3, next ID sync.

unsigned transferBytePeriod(bool fm, bool highDensity)
{
    // 250 kbps in MFM and 125 kbps in FM at the board's 1 MHz FDC clock.
    return Machine::clockHz / ((fm ? 15'625 : 31'250) * (highDensity ? 2 : 1));
}

constexpr auto headSettleTicks(bool highDensity)
{
    return (highDensity ? 15 : 30) * (Machine::clockHz / 1000);
}

using Sector = ace88::D88Image::Sector;

struct IdArrival {
    const Sector* sector = nullptr;
    std::uint64_t tick = 0;
};

template<class Visitor>
void visitIds(std::span<const Sector> entries, bool highDensity, Visitor visit)
{
    if (entries.empty()) return;
    const auto slotLength = [highDensity](const Sector& entry) {
        return (std::uint64_t{entry.size} + slotOverheadBytes) *
            transferBytePeriod(entry.density == 0x40, highDensity);
    };
    auto offset = std::uint64_t{postIndexGap} *
        transferBytePeriod(entries.front().density == 0x40, highDensity);
    auto trackLength = offset;
    for (const auto& entry : entries) trackLength += slotLength(entry);
    trackLength = std::max<std::uint64_t>(rotationPeriod, trackLength);
    for (const auto& entry : entries) {
        visit(entry, offset * rotationPeriod / trackLength);
        offset += slotLength(entry);
    }
}

template<class Match>
IdArrival nextId(std::span<const Sector> entries, bool highDensity, std::uint64_t tick, Match matches)
{
    const auto indexTick = tick - tick % rotationPeriod;
    IdArrival result{nullptr, tick + rotationPeriod};
    visitIds(entries, highDensity, [&](const Sector& entry, auto phase) {
        auto candidate = indexTick + phase;
        if (candidate < tick) candidate += rotationPeriod;
        if (matches(entry) && candidate < result.tick) result = {&entry, candidate};
    });
    return result;
}

std::uint16_t crcByte(std::uint16_t crc, std::uint8_t value)
{
    crc ^= static_cast<std::uint16_t>(value) << 8;
    for (int bit = 0; bit < 8; ++bit) {
        crc = (crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0);
    }
    return crc;
}

std::uint16_t fieldCrc(std::uint8_t mark, std::span<const std::uint8_t> bytes, bool fm)
{
    // The three MFM sync bytes precede the ID address mark.
    auto crc = crcByte(fm ? 0xffff : 0xcdb4, mark);
    for (const auto value : bytes) crc = crcByte(crc, value);
    return crc;
}

} // namespace

bool Fdc::mount(unsigned drive, std::span<const std::uint8_t> container, std::uint64_t tick, unsigned member)
{
    if (drive >= drives_.size()) {
        return false;
    }
    auto disk = ace88::D88Image::parse(container, member);
    if (!disk || (disk->highDensity() && !supports2Hd_)) {
        return false;
    }
    advanceIndex(tick);
    if (drive == driveNumber()) {
        if (phase_ != Phase::Idle) {
            finish(recordNotFound);
        }
    }
    const bool wasReady = ready();
    drives_[drive].disk = std::move(disk);
    readyChanged(wasReady);
    return true;
}

std::span<const std::uint8_t> Fdc::image(unsigned drive) const
{
    if (drive < drives_.size() && drives_[drive].disk) {
        return drives_[drive].disk->bytes();
    }
    return {};
}

bool Fdc::eject(unsigned drive, std::uint64_t tick)
{
    if (drive >= drives_.size() || !drives_[drive].disk) return false;
    advanceIndex(tick);
    if (drive == driveNumber()) {
        if (phase_ != Phase::Idle) finish(notReady);
    }
    const bool wasReady = ready();
    drives_[drive].disk.reset();
    readyChanged(wasReady);
    return true;
}

bool Fdc::moveDisksTo(Fdc& fresh)
{
    if (!fresh.supports2Hd_ && std::ranges::any_of(drives_, [](const Drive& drive) {
            return drive.disk && drive.disk->highDensity();
        })) return false;
    for (unsigned drive = 0; drive < drives_.size(); ++drive) {
        fresh.drives_[drive].disk = std::exchange(drives_[drive].disk, std::nullopt);
    }
    reset();
    return true;
}

void Fdc::reset()
{
    phase_ = Phase::Idle;
    control_ = command_ = track_ = data_ = errors_ = forceInterruptMask_ = 0;
    sector_ = 1;
    stepDirection_ = 1;
    typeI_ = true;
    fm_ = irq_ = highDensity_ = false;
}

unsigned Fdc::bytePeriod() const
{
    return transferBytePeriod(fm_, highDensity_);
}

bool Fdc::dataRequested(std::uint64_t tick) const
{
    if (phase_ == Phase::WriteTrack) return tick >= due_ && tick < trackEnd_;
    return (phase_ == Phase::Read || phase_ == Phase::Write || phase_ == Phase::ReadAddress ||
            phase_ == Phase::ReadTrack) &&
           tick >= due_;
}

std::uint8_t Fdc::status(std::uint64_t tick) const
{
    auto value = static_cast<std::uint8_t>(errors_ | readRecordType(tick));
    if (!ready()) value |= notReady;
    if (phase_ != Phase::Idle) value |= busy;
    if (typeI_) {
        const auto& unit = selected();
        if (unit.disk && unit.disk->writeProtected()) value |= writeProtect;
        if (command_ & 0x08) value |= deletedOrHeadLoaded;
        if (unit.cylinder == 0) value |= lostDataOrTrackZero;
        if (ready() && tick % rotationPeriod < Machine::clockHz / 500) value |= drqOrIndex;
    } else if (dataRequested(tick)) {
        value |= drqOrIndex;
    }
    return value;
}

std::uint8_t Fdc::readRecordType(std::uint64_t tick) const
{
    return phase_ == Phase::Read && readDeleted_ && (byte_ != 0 || tick >= due_ - bytePeriod())
        ? deletedOrHeadLoaded : 0;
}

bool Fdc::interruptPending(std::uint64_t tick)
{
    advance(tick);
    return irq_;
}

bool Fdc::dmaRequest(std::uint64_t tick)
{
    advance(tick);
    return dataRequested(tick);
}

std::uint8_t Fdc::read(std::uint16_t address, std::uint64_t tick)
{
    advance(tick);
    switch (address) {
    case 0x0ff8:
        irq_ = false;
        return status(tick);
    case 0x0ff9:
        return track_;
    case 0x0ffa:
        return sector_;
    case 0x0ffb:
        if (dataRequested(tick) && phase_ != Phase::Write && phase_ != Phase::WriteTrack) {
            data_ = buffer_[byte_];
            advanceByte(tick);
        }
        return data_;
    case 0x0ffc:
    case 0x0ffd: {
        const bool fm = address == 0x0ffc;
        if (fm_ != fm && phase_ != Phase::Idle) finish(recordNotFound);
        fm_ = fm;
        break;
    }
    case 0x0ffe:
    case 0x0fff:
        if (supports2Hd_) {
            const bool high = address == 0x0ffe;
            if (highDensity_ != high && phase_ != Phase::Idle) finish(recordNotFound);
            highDensity_ = high;
        }
        break;
    }
    return 0xff;
}

void Fdc::write(std::uint16_t address, std::uint8_t data, std::uint64_t tick)
{
    advance(tick);
    switch (address) {
    case 0x0ff8:
        command(data, tick);
        break;
    case 0x0ff9:
        track_ = data;
        break;
    case 0x0ffa:
        sector_ = data;
        break;
    case 0x0ffb:
        data_ = data;
        if (phase_ == Phase::WriteTrack && dataRequested(tick)) {
            writeTrackByte(data);
        } else if (phase_ == Phase::Write && dataRequested(tick)) {
            if (byte_ == 0) due_ += (tick - due_) / bytePeriod() * bytePeriod();
            buffer_[byte_] = data;
            advanceByte(tick);
        }
        break;
    case 0x0ffc: {
        const bool wasReady = ready();
        if (((control_ ^ data) & 0x93) != 0) {
            if (phase_ != Phase::Idle) finish(recordNotFound);
        }
        control_ = data;
        readyChanged(wasReady);
        break;
    }
    }
}

void Fdc::readyChanged(bool wasReady)
{
    const bool isReady = ready();
    if (isReady != wasReady && (forceInterruptMask_ & (isReady ? 1 : 2))) irq_ = true;
}

void Fdc::advanceIndex(std::uint64_t tick)
{
    if (!(forceInterruptMask_ & forceOnIndex)) return;
    const auto revolution = tick / rotationPeriod;
    if (revolution > indexRevolution_ && ready()) irq_ = true;
    indexRevolution_ = revolution;
}

void Fdc::advance(std::uint64_t tick)
{
    advanceIndex(tick);
    if (phase_ == Phase::Settle && tick >= due_) startTransfer(due_);
    if (phase_ == Phase::Seek && tick >= due_) {
        selected().cylinder = seekCylinder_;
        track_ = seekTrack_;
        if (command_ & 0x04) verify(due_ + headSettleTicks(highDensity_));
        else finish(0);
    }

    if (phase_ == Phase::WriteTrack) {
        if (buffer_.empty()) {
            if (tick >= trackEnd_ - rotationPeriod) finish(lostDataOrTrackZero);
            return;
        }
        const auto stop = std::min(tick, trackEnd_);
        if (stop > due_) {
            const auto missed = (stop - due_) / bytePeriod();
            if (missed) {
                buffer_.insert(buffer_.end(), missed, 0);
                due_ += missed * bytePeriod();
                errors_ |= lostDataOrTrackZero;
            }
        }
        if (tick >= trackEnd_) finish(errors_ | (commitTrack() ? 0 : deletedOrHeadLoaded));
        return;
    }

    const auto period = bytePeriod();
    while (dataRequested(tick) && tick - due_ >= period) {
        if (phase_ == Phase::Write && byte_ == 0) {
            if (tick - due_ >= 3 * period) finish(errors_ | lostDataOrTrackZero);
            return;
        }
        const auto missed = std::min<std::uint64_t>((tick - due_) / period, buffer_.size() - byte_);
        errors_ |= lostDataOrTrackZero;
        if (phase_ == Phase::Write) {
            std::fill_n(buffer_.begin() + byte_, missed, 0);
        } else {
            data_ = buffer_[byte_ + missed - 1];
        }
        byte_ += missed - 1;
        due_ += (missed - 1) * period;
        advanceByte(due_ + period);
    }
    if (phase_ == Phase::Search && tick >= due_) finish(errors_ | recordNotFound);
    if (phase_ == Phase::Complete && tick >= due_) finish(errors_);
}

void Fdc::command(std::uint8_t value, std::uint64_t tick)
{
    if ((value & 0xf0) == 0xd0) {
        if (phase_ == Phase::Idle) {
            typeI_ = true;
            errors_ = 0;
        } else {
            errors_ |= readRecordType(tick);
        }
        phase_ = Phase::Idle;
        forceInterruptMask_ = value & 7;
        indexRevolution_ = tick / rotationPeriod;
        irq_ = (value & 0x08) != 0;
        return;
    }
    if (phase_ != Phase::Idle) {
        return;
    }
    command_ = value;
    forceInterruptMask_ = 0;
    typeI_ = value < 0x80;
    irq_ = false;
    errors_ = 0;
    if (typeI_) {
        seek(tick);
    } else {
        if ((value & 0x04) && ready()) {
            due_ = tick + headSettleTicks(highDensity_);
            phase_ = Phase::Settle;
        } else {
            startTransfer(tick);
        }
    }
}

void Fdc::seek(std::uint64_t tick)
{
    const int cylinder = selected().cylinder;
    int steps;
    seekTrack_ = track_;
    if ((command_ & 0xf0) == 0x00) {
        steps = -cylinder;
        seekTrack_ = 0;
        stepDirection_ = -1;
    } else if ((command_ & 0xf0) == 0x10) {
        steps = static_cast<int>(data_) - track_;
        seekTrack_ = data_;
        if (steps) stepDirection_ = steps > 0 ? 1 : -1;
    } else {
        if (command_ & 0x40) stepDirection_ = (command_ & 0x20) ? -1 : 1;
        steps = stepDirection_;
        if (command_ & 0x10) seekTrack_ = static_cast<std::uint8_t>(track_ + steps);
    }
    const auto cylinders = highDensity_ ? ace88::D88Image::highDensityCylinders : ace88::D88Image::cylinders;
    seekCylinder_ = std::clamp(cylinder + steps, 0, static_cast<int>(cylinders) - 1);
    if (steps < 0 && seekCylinder_ == 0) seekTrack_ = 0;
    constexpr unsigned stepMs[]{6, 12, 20, 30};
    due_ = tick + std::max(1, std::abs(steps)) * stepMs[command_ & 3] * (Machine::clockHz / 1000);
    phase_ = Phase::Seek;
}

void Fdc::startTransfer(std::uint64_t tick)
{
    if ((command_ & 0xf0) == 0xf0) {
        writeTrack(tick);
        return;
    }
    if ((command_ & 0xf0) == 0xe0) {
        readTrack(tick);
        return;
    }
    if (command_ >= 0xc0) phase_ = Phase::ReadAddress;
    else phase_ = (command_ & 0x20) ? Phase::Write : Phase::Read;
    beginTransfer(tick);
}

void Fdc::verify(std::uint64_t tick)
{
    const auto& unit = selected();
    const auto entries = ready() && densityMatches() ? unit.disk->track(unit.cylinder, side()) :
                                                       std::span<const Sector>{};
    bool badCrc = false;
    const auto found = nextId(entries, highDensity_, tick, [&](const Sector& entry) {
        if (entry.id.cylinder != track_ || entry.density != (fm_ ? 0x40 : 0) || entry.status == 0xe0) return false;
        if (entry.status != 0xa0) return true;
        badCrc = true;
        return false;
    });
    if (found.sector) {
        phase_ = Phase::Complete;
        due_ = found.tick;
    } else {
        if (badCrc) errors_ |= crcError;
        waitForMissingId(tick);
    }
}

void Fdc::waitForMissingId(std::uint64_t tick)
{
    const bool readAddress = phase_ == Phase::ReadAddress;
    phase_ = Phase::Search;
    due_ = tick - tick % rotationPeriod + searchTimeout + (readAddress ? rotationPeriod : 0);
}

void Fdc::beginTransfer(std::uint64_t tick)
{
    errors_ &= lostDataOrTrackZero;
    if (!ready()) {
        finish(errors_);
        return;
    }
    const auto& unit = selected();
    const auto& disk = *unit.disk;
    if (!densityMatches()) {
        waitForMissingId(tick);
        return;
    }
    if (phase_ == Phase::Write && disk.writeProtected()) {
        finish(errors_ | writeProtect);
        return;
    }
    const auto entries = disk.track(unit.cylinder, side());
    const auto density = fm_ ? 0x40 : 0;
    bool badCrc = false;
    const auto found = nextId(entries, highDensity_, tick, [&](const Sector& entry) {
        if (entry.density != density || entry.status == 0xe0) return false;
        if (phase_ == Phase::ReadAddress) return true;
        if (entry.id.cylinder != track_ || entry.id.record != sector_ ||
            ((command_ & 2) && (entry.id.head & 1) != ((command_ >> 3) & 1))) return false;
        if (entry.status == 0xa0) {
            badCrc = true;
            return false;
        }
        return entry.size != 0 && (phase_ == Phase::Write || entry.status != 0xf0);
    });
    if (!found.sector) {
        if (badCrc) errors_ |= crcError;
        waitForMissingId(tick);
        return;
    }
    const auto& entry = *found.sector;
    if (phase_ == Phase::ReadAddress) {
        const auto id = entry.id;
        buffer_ = {id.cylinder, id.head, id.record, id.sizeCode};
        readCrcError_ = entry.status == 0xa0;
        const auto crc = fieldCrc(0xfe, buffer_, fm_) ^ (readCrcError_ ? 1 : 0);
        buffer_.push_back(static_cast<std::uint8_t>(crc >> 8));
        buffer_.push_back(static_cast<std::uint8_t>(crc));
    } else if (phase_ == Phase::Read) {
        const auto payload = disk.payload(entry);
        buffer_.assign(payload.begin(), payload.end());
        readDeleted_ = entry.deleted != 0;
        readCrcError_ = entry.status == 0xb0;
    } else {
        sectorIndex_ = found.sector - entries.data();
        buffer_.resize(entry.size);
    }
    byte_ = 0;
    due_ = found.tick + (phase_ == Phase::Read ? readLeadBytes : 2) * bytePeriod();
}

void Fdc::readTrack(std::uint64_t tick)
{
    if (!ready() || !densityMatches()) {
        finish(ready() ? recordNotFound : 0);
        return;
    }
    const auto& unit = selected();
    const auto& disk = *unit.disk;
    const auto density = fm_ ? 0x40 : 0;
    const auto period = bytePeriod();
    buffer_.assign(rotationPeriod / period, fm_ ? 0xff : 0x4e);
    const auto emit = [&](std::size_t offset, std::uint8_t mark, std::span<const std::uint8_t> field,
                          bool badCrc, unsigned syncZeros) {
        const unsigned sync = fm_ ? 0 : 3;
        if (offset < syncZeros + sync || offset + 3 + field.size() > buffer_.size()) return;
        auto out = buffer_.begin() + offset;
        std::fill_n(out - sync - syncZeros, syncZeros, 0);
        std::fill_n(out - sync, sync, 0xa1);
        *out++ = mark;
        out = std::ranges::copy(field, out).out;
        const auto crc = fieldCrc(mark, field, fm_) ^ (badCrc ? 1 : 0);
        *out++ = static_cast<std::uint8_t>(crc >> 8);
        *out = static_cast<std::uint8_t>(crc);
    };
    const auto entries = disk.track(unit.cylinder, side());
    if (std::ranges::any_of(entries, [density](const auto& entry) { return entry.density == density; })) {
        if (fm_) std::fill_n(buffer_.begin() + 10, 6, 0);
        else std::fill_n(buffer_.begin() + 13, 3, 0xc2);
        buffer_[16] = 0xfc;
    }
    visitIds(entries, highDensity_, [&](const Sector& entry, auto phase) {
        if (entry.density != density || entry.status == 0xe0) return;
        const auto offset = phase / period;
        const auto id = entry.id;
        const std::array<std::uint8_t, 4> chrn{id.cylinder, id.head, id.record, id.sizeCode};
        emit(offset, 0xfe, chrn, entry.status == 0xa0, fm_ ? 6 : 12);
        if (entry.status != 0xf0 && entry.size) {
            emit(offset + readLeadBytes - 2, entry.deleted ? 0xf8 : 0xfb,
                 disk.payload(entry), entry.status == 0xb0, fm_ ? 6 : 8);
        }
    });
    byte_ = 0;
    due_ = tick + rotationPeriod - tick % rotationPeriod;
    phase_ = Phase::ReadTrack;
}

void Fdc::writeTrack(std::uint64_t tick)
{
    if (!ready()) {
        finish(0);
        return;
    }
    if (selected().disk->writeProtected()) {
        finish(writeProtect);
        return;
    }
    if (!densityMatches()) {
        finish(recordNotFound);
        return;
    }
    buffer_.clear();
    due_ = tick;
    trackEnd_ = tick + 2 * rotationPeriod - tick % rotationPeriod;
    phase_ = Phase::WriteTrack;
}

void Fdc::writeTrackByte(std::uint8_t value)
{
    if (buffer_.empty()) due_ = trackEnd_ - rotationPeriod;
    buffer_.push_back(value);
    due_ += (value == 0xf7 ? 2 : 1) * bytePeriod();
}

bool Fdc::commitTrack()
{
    // Expand format tokens and retain address-mark positions independently of payload bytes.
    std::vector<std::uint8_t> bytes;
    const auto capacity = rotationPeriod / bytePeriod();
    bytes.reserve(capacity + 1); // F7 may generate two CRC bytes at the index boundary.
    std::vector<std::size_t> marks;
    unsigned sync = 0;
    std::uint16_t crc = 0xffff;
    for (auto value : buffer_) {
        if (value == 0xf7) {
            bytes.push_back(static_cast<std::uint8_t>(crc >> 8));
            bytes.push_back(static_cast<std::uint8_t>(crc));
            sync = 0;
            continue;
        }
        if (!fm_ && value == 0xf5) {
            bytes.push_back(0xa1);
            ++sync;
            crc = 0xcdb4;
            continue;
        }
        if (!fm_ && value == 0xf6) value = 0xc2;
        const bool mark = value == 0xfe || (value >= 0xf8 && value <= 0xfb);
        if ((fm_ || sync >= 3) && mark) {
            if (fm_) crc = 0xffff;
            marks.push_back(bytes.size());
        }
        sync = 0;
        bytes.push_back(value);
        crc = crcByte(crc, value);
    }

    const auto written = std::span<const std::uint8_t>{bytes}.first(std::min<std::size_t>(capacity, bytes.size()));
    std::vector<ace88::D88Image::FormattedSector> sectors;
    std::size_t consumed = 0;
    for (const auto mark : marks) {
        if (mark < consumed || mark >= written.size()) continue;
        const auto field = written.subspan(mark + 1);
        const auto crcOk = [&](std::size_t length) {
            const auto crc = fieldCrc(written[mark], field.first(length), fm_);
            return crc == ((field[length] << 8) | field[length + 1]);
        };
        if (written[mark] == 0xfe) {
            if (field.size() < 6 || field[3] > 8) return false;
            sectors.push_back({{field[0], field[1], field[2], field[3]}, {},
                               static_cast<std::uint8_t>(crcOk(4) ? 0xf0 : 0xa0)});
            consumed = mark + 7;
        } else if (!sectors.empty() && sectors.back().data.empty()) {
            auto& sector = sectors.back();
            const auto length = std::size_t{128} << sector.id.sizeCode;
            if (field.size() < length + 2) return false;
            sector.data = field.first(length);
            sector.deleted = written[mark] != 0xfb;
            if (sector.status != 0xa0) sector.status = crcOk(length) ? 0 : 0xb0;
            consumed = mark + length + 3;
        }
    }
    auto& unit = selected();
    return unit.disk->replaceTrack(unit.cylinder, side(), sectors, fm_);
}

void Fdc::advanceByte(std::uint64_t tick)
{
    if (++byte_ < buffer_.size()) {
        due_ += bytePeriod();
        return;
    }
    if (phase_ == Phase::ReadTrack) {
        due_ += bytePeriod();
        phase_ = Phase::Complete;
        return;
    }
    if (phase_ == Phase::ReadAddress) {
        sector_ = buffer_.front();
        finish(errors_ | (readCrcError_ ? crcError : 0));
        return;
    }
    if (phase_ == Phase::Write) {
        auto& unit = selected();
        unit.disk->writeSector(unit.cylinder, side(), sectorIndex_, buffer_, (command_ & 1) != 0);
    } else {
        errors_ |= readRecordType(tick);
        if (readCrcError_) errors_ |= crcError;
    }
    if ((command_ & 0x10) && !(errors_ & crcError)) {
        ++sector_;
        beginTransfer(tick);
    } else {
        finish(errors_);
    }
}

void Fdc::finish(std::uint8_t errors)
{
    phase_ = Phase::Idle;
    errors_ = errors;
    irq_ = true;
}

} // namespace acex1

#include "machine.h"

#include <algorithm>
#include <utility>

namespace acex1 {
namespace {

constexpr std::uint8_t unmappedData = 0xff;
constexpr std::uint16_t iplLimit = 0x8000;

} // namespace

Machine::Machine(std::span<const std::uint8_t> ipl, const FontRom& font, Model model,
                 const std::optional<FontRom16>& tallFont, const std::shared_ptr<const KanjiRom>& kanji)
    : turbo_(model != Model::X1), video_(font, model, tallFont, kanji), subCpu_(turbo_), fdc_(turbo_),
      pins_(z80_init(&cpu_))
{
    ipl_.fill(unmappedData);
    const auto size = turbo_ ? ipl_.size() : IplRom{}.size();
    std::copy_n(ipl.begin(), std::min(ipl.size(), size), ipl_.begin());
}

bool Machine::moveMediaTo(Machine& fresh)
{
    if (!fdc_.moveDisksTo(fresh.fdc_)) return false;
    tape_.reset(now_);
    fresh.tape_ = std::exchange(tape_, Tape{});
    return true;
}

void Machine::reset()
{
    tape_.reset(now_);
    pins_ = z80_reset(&cpu_);
    now_ = 0;
    iplSelected_ = true;
    interrupt_ = false;
    interruptVector_ = 0xff;
    video_.reset();
    subCpu_ = SubCpu{turbo_};
    fdc_.reset();
    sound_.reset();
    fmCtc_ = {};
    mainCtc_ = {};
    dma_ = {};
    dmaClocks_ = 0;
    dmaWriting_ = dmaOwnsBus_ = dmaYield_ = false;
    portA_ = 0;
    portAInput_ = true;
    portC_ = 0;
    bitmapWriteTogether_ = false;
}

void Machine::runUntil(Tick deadline, const BusTrace& trace, std::vector<PcmFrame>* pcm)
{
    while (now_ < deadline) {
        subCpu_.advanceTimers(now_);
        fmCtc_.advance(now_);
        if (turbo_) {
            mainCtc_.advance(now_);
            if (runDmaCycle(trace, pcm)) continue;
        }
        const bool subCpuInterrupt = subCpu_.interruptPending();
        const bool fmInterrupt = fmCtc_.interruptPending();
        const bool ctcInterrupt = turbo_ && !fmCtc_.inService() && mainCtc_.interruptPending();
        const bool dmaInterrupt = turbo_ && !fmCtc_.inService() && !mainCtc_.inService() &&
                                  dma_.interruptPending();
        const bool irq = interrupt_ || subCpuInterrupt || fmInterrupt || ctcInterrupt || dmaInterrupt;
        pins_ = z80_tick(&cpu_, (pins_ & ~Z80_INT) | (irq ? Z80_INT : 0));
        ++now_;
        if (pins_ & Z80_RETI) {
            if (fmCtc_.inService()) fmCtc_.reti();
            else if (mainCtc_.inService()) mainCtc_.reti();
            else dma_.reti();
        }
        const auto address = Z80_GET_ADDR(pins_);
        BusCycle cycle;
        std::uint8_t data;
        if ((pins_ & (Z80_MREQ | Z80_RD)) == (Z80_MREQ | Z80_RD)) {
            cycle = (pins_ & Z80_M1) ? BusCycle::Fetch : BusCycle::Read;
            data = peek(address);
            Z80_SET_DATA(pins_, data);
        } else if ((pins_ & (Z80_MREQ | Z80_WR)) == (Z80_MREQ | Z80_WR)) {
            cycle = BusCycle::Write;
            data = Z80_GET_DATA(pins_);
            ram_[address] = data;
        } else if ((pins_ & (Z80_IORQ | Z80_M1)) == (Z80_IORQ | Z80_M1)) {
            cycle = BusCycle::InterruptAck;
            if (subCpuInterrupt) data = subCpu_.acknowledgeInterrupt();
            else if (fmInterrupt) data = fmCtc_.acknowledgeInterrupt();
            else if (ctcInterrupt) data = mainCtc_.acknowledgeInterrupt();
            else if (dmaInterrupt) data = dma_.acknowledgeInterrupt();
            else data = interruptVector_;
            Z80_SET_DATA(pins_, data);
        } else if ((pins_ & (Z80_IORQ | Z80_RD)) == (Z80_IORQ | Z80_RD)) {
            cycle = BusCycle::In;
            data = readIo(address, pcm);
            Z80_SET_DATA(pins_, data);
        } else if ((pins_ & (Z80_IORQ | Z80_WR)) == (Z80_IORQ | Z80_WR)) {
            cycle = BusCycle::Out;
            data = Z80_GET_DATA(pins_);
            writeIo(address, data, pcm);
        } else {
            continue;
        }
        if (trace) {
            trace({now_, cycle, address, data});
        }
    }
    subCpu_.advanceTimers(now_);
    fmCtc_.advance(now_);
    if (turbo_) mainCtc_.advance(now_);
    sound_.advance(now_, pcm);
}

bool Machine::runDmaCycle(const BusTrace& trace, std::vector<PcmFrame>* pcm)
{
    if (dmaYield_) {
        dmaYield_ = false;
        return false;
    }
    if (dmaClocks_ == 0) {
        if (!dma_.armed() || (!dmaOwnsBus_ && !z80_opdone(&cpu_))) {
            dmaOwnsBus_ = false;
            return false;
        }
        if (!dma_.ready(fdc_.dmaRequest(now_))) {
            dmaOwnsBus_ = dmaOwnsBus_ && dma_.continuous();
            if (dmaOwnsBus_) ++now_;
            return dmaOwnsBus_;
        }
        dmaEndpoint_ = dma_.source();
        dmaClocks_ = dmaEndpoint_.clocks;
        dmaOwnsBus_ = true;
    }

    ++now_;
    if (--dmaClocks_ != 0) return true;
    const auto address = dmaEndpoint_.address;
    const auto io = dmaEndpoint_.io;
    if (dmaWriting_) {
        if (io) writeIo(address, dmaData_, pcm);
        else ram_[address] = dmaData_;
        if (trace) trace({now_, io ? BusCycle::DmaOut : BusCycle::DmaWrite, address, dmaData_});
        dma_.completeByte();
        dmaWriting_ = false;
        dmaYield_ = dma_.byteMode();
        if (dmaYield_ || !dma_.armed()) dmaOwnsBus_ = false;
    } else {
        dmaData_ = io ? readIo(address, pcm) : peek(address);
        if (trace) trace({now_, io ? BusCycle::DmaIn : BusCycle::DmaRead, address, dmaData_});
        dmaEndpoint_ = dma_.destination();
        dmaClocks_ = dmaEndpoint_.clocks;
        dmaWriting_ = true;
    }
    return true;
}

std::uint8_t Machine::readIo(std::uint16_t address, std::vector<PcmFrame>* pcm)
{
    bitmapWriteTogether_ = false;
    if (address == 0x0e80 || address == 0x0e81) return video_.readKanji(address & 1);
    if (turbo_) {
        if ((address & 0xfff0) == 0x1f80) return dma_.read(fdc_.dmaRequest(now_));
        if ((address & 0xfff4) == 0x1fa0) return mainCtc_.read(address & 3, now_);
        if (address == 0x1ff0) return fdc_.bootHighDensity() ? 4 : 0;
    }
    if (address == 0x0701) {
        sound_.advance(now_, pcm);
        return sound_.readOpmStatus();
    }
    if (address >= 0x0704 && address <= 0x0707) {
        return fmCtc_.read(address - 0x0704, now_);
    }
    if (address >= 0x0ff8 && address <= 0x0fff) {
        return fdc_.read(address, now_);
    }
    switch (address >> 8) {
    case 0x1b:
        return sound_.readPsg();
    case 0x19:
        return subCpu_.read();
    case 0x1a:
        switch (address & 3) {
        case 0:
            return portAInput_ ? unmappedData : portA_;
        case 1:
            return video_.status(now_) | (subCpu_.hasResponse() ? 0 : 0x20) |
                     (iplSelected_ ? 0 : 0x10) | tape_.portBits(now_);
        case 2:
            return portC_;
        default:
            return unmappedData;
        }
    default:
        return video_.read(address, now_);
    }
}

void Machine::writeIo(std::uint16_t address, std::uint8_t data, std::vector<PcmFrame>* pcm)
{
    if (bitmapWriteTogether_) {
        video_.writeBitmapTogether(address, data);
        return;
    }
    if (address >= 0x0e80 && address <= 0x0e82) {
        video_.writeKanji(address - 0x0e80, data);
        return;
    }
    if (turbo_) {
        if ((address & 0xfff0) == 0x1f80) {
            dma_.write(data);
            return;
        }
        if ((address & 0xfff4) == 0x1fa0) {
            mainCtc_.write(address & 3, data, now_);
            return;
        }
    }
    if (address == 0x0700 || address == 0x0701) {
        sound_.advance(now_, pcm);
        sound_.writeOpm(address - 0x0700, data);
        return;
    }
    if (address >= 0x0704 && address <= 0x0707) {
        fmCtc_.write(address - 0x0704, data, now_);
        return;
    }
    if (address >= 0x0ff8 && address <= 0x0fff) {
        fdc_.write(address, data, now_);
        return;
    }
    switch (address >> 8) {
    case 0x1b:
        sound_.advance(now_, pcm);
        sound_.writePsg(data);
        break;
    case 0x1c:
        sound_.selectPsg(data);
        break;
    case 0x19:
        subCpu_.write(data, tape_, now_);
        break;
    case 0x1a: {
        if ((address & 3) == 0) {
            if (!portAInput_) portA_ = data;
            break;
        }
        const auto previous = portC_;
        if ((address & 3) == 2) {
            portC_ = data;
        } else if ((address & 3) == 3) {
            if (data & 0x80) {
                portA_ = 0;
                portAInput_ = (data & 0x10) != 0;
                portC_ = 0;
            } else {
                const auto bit = 1u << ((data >> 1) & 7);
                portC_ = (data & 1) ? (portC_ | bit) : (portC_ & ~bit);
            }
        }
        video_.setNarrow((portC_ & 0x40) != 0);
        bitmapWriteTogether_ = (previous & 0x20) && !(portC_ & 0x20);
        break;
    }
    case 0x1d:
        iplSelected_ = true;
        break;
    case 0x1e:
        iplSelected_ = false;
        break;
    default:
        video_.write(address, data, now_);
        break;
    }
}

void Machine::setInterrupt(bool asserted, std::uint8_t vector)
{
    interrupt_ = asserted;
    interruptVector_ = vector;
}

std::uint8_t Machine::peek(std::uint16_t address) const
{
    if (iplSelected_ && address < iplLimit) {
        return address < ipl_.size() ? ipl_[address] : unmappedData;
    }
    return ram_[address];
}

} // namespace acex1

#pragma once

#include "ctc.h"
#include "dma.h"
#include "fdc.h"
#include "sound.h"
#include "sub_cpu.h"
#include "tape.h"
#include "video.h"

#include <z80.h>

#include <array>
#include <cstdint>
#include <functional>

namespace acex1 {

using IplRom = std::array<std::uint8_t, 4 * 1024>;
using TurboIplRom = std::array<std::uint8_t, 32 * 1024>;
using Tick = std::uint64_t;

enum class BusCycle { Fetch, Read, Write, In, Out, InterruptAck, DmaRead, DmaWrite, DmaIn, DmaOut };

struct BusEvent {
    Tick tick;
    BusCycle cycle;
    std::uint16_t address;
    std::uint8_t data;

    bool operator==(const BusEvent&) const = default;
};

using BusTrace = std::function<void(BusEvent)>;

class Machine {
public:
    static constexpr unsigned clockHz = 4'000'000;

    explicit Machine(std::span<const std::uint8_t> ipl, const FontRom& font = {},
                     Model model = Model::X1, const std::optional<FontRom16>& tallFont = {},
                     const std::shared_ptr<const KanjiRom>& kanji = {});
    void reset();
    void runUntil(Tick deadline, const BusTrace& trace = {}, std::vector<PcmFrame>* pcm = nullptr);
    void setInterrupt(bool asserted, std::uint8_t vector = 0xff);
    void setKey(KeyState key) { subCpu_.setKey(key); }
    void setJoystick(unsigned port, std::uint8_t pressed) { sound_.setJoystick(port, pressed); }
    bool opmIrq() const { return sound_.opmIrq(); }
    std::uint8_t opmGpio() const { return sound_.opmGpio(); }
    bool mountDisk(unsigned drive, std::span<const std::uint8_t> container, unsigned member = 1)
    {
        return fdc_.mount(drive, container, now_, member);
    }
    bool ejectDisk(unsigned drive) { return fdc_.eject(drive, now_); }
    bool mountTape(std::span<const std::uint8_t> image) { return tape_.mount(image, now_); }
    void tapeCommand(std::uint8_t command) { tape_.command(command, now_); }
    bool moveMediaTo(Machine& fresh);
    std::span<const std::uint8_t> diskImage(unsigned drive) const { return fdc_.image(drive); }
    void renderFrame(VideoFrame& frame) const { video_.render(now_, frame); }

    Tick now() const { return now_; }
    bool halted() const { return (pins_ & Z80_HALT) != 0; }
    std::uint8_t peek(std::uint16_t address) const;

private:
    std::uint8_t readIo(std::uint16_t address, std::vector<PcmFrame>* pcm);
    void writeIo(std::uint16_t address, std::uint8_t data, std::vector<PcmFrame>* pcm);
    bool runDmaCycle(const BusTrace& trace, std::vector<PcmFrame>* pcm);

    TurboIplRom ipl_;
    bool turbo_;
    Video video_;
    SubCpu subCpu_;
    Tape tape_;
    Fdc fdc_;
    Sound sound_;
    Ctc fmCtc_;
    Ctc mainCtc_;
    Dma dma_;
    Dma::Endpoint dmaEndpoint_{};
    unsigned dmaClocks_ = 0;
    std::uint8_t dmaData_ = 0;
    bool dmaWriting_ = false;
    bool dmaOwnsBus_ = false;
    bool dmaYield_ = false;
    std::uint8_t portA_ = 0;
    bool portAInput_ = true;
    std::uint8_t portC_ = 0;
    std::array<std::uint8_t, 64 * 1024> ram_{};
    z80_t cpu_{};
    std::uint64_t pins_;
    Tick now_ = 0;
    bool iplSelected_ = true;
    bool interrupt_ = false;
    bool bitmapWriteTogether_ = false;
    std::uint8_t interruptVector_ = 0xff;
};

} // namespace acex1

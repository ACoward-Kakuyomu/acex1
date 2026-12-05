#include "machine.h"

#include <algorithm>
#include <array>
#include <initializer_list>
#include <iostream>

namespace {

using namespace acex1;

struct Program {
    void emit(std::initializer_list<std::uint8_t> bytes)
    {
        cursor = std::ranges::copy(bytes, cursor).out;
    }

    void port(std::uint16_t address)
    {
        emit({0x01, static_cast<std::uint8_t>(address), static_cast<std::uint8_t>(address >> 8)});
    }

    void out(std::uint16_t address, std::uint8_t value)
    {
        port(address);
        emit({0x3e, value, 0xed, 0x79});
    }

    void sample(std::uint16_t address, std::uint8_t offset)
    {
        port(address);
        emit({0xed, 0x78, 0x32, offset, 0xa0});
    }

    void crtc(std::uint8_t index, std::uint8_t value)
    {
        out(0x1800, index);
        out(0x1801, value);
    }

    void dma(std::initializer_list<std::uint8_t> values)
    {
        port(0x1f88);
        for (auto value : values) emit({0x3e, value, 0xed, 0x79});
    }

    IplRom rom{};
    IplRom::iterator cursor = rom.begin();
};

bool display()
{
    Program p;
    p.crtc(1, 2);
    p.crtc(6, 25);
    p.crtc(9, 15);
    p.crtc(10, 0x20);
    p.out(0x1fd0, 0x11);
    p.out(0x8000, 0x80);
    p.out(0xf830, 0x80);
    p.out(0x1a02, 0x20);
    p.out(0x1a02, 0);
    p.out(0x0001, 8);
    p.sample(0x4001, 0);
    p.sample(0xc001, 1);
    p.out(0x1fdf, 1);
    p.out(0x4000, 0x80);
    p.out(0x4800, 0x40);
    p.sample(0x8000, 2);
    p.sample(0x4000, 3);
    p.sample(0x4001, 4);
    p.out(0x3000, 0x41);
    p.out(0x3800, 0x19);
    p.sample(0x3000, 5);
    p.sample(0x3800, 6);
    p.out(0x1fd0, 8);
    p.emit({0x76});
    Machine turbo(p.rom, {}, Model::X1turbo);
    VideoFrame high;
    turbo.runUntil(4000, [&](BusEvent event) {
        if (event.cycle == BusCycle::In && event.address == 0x3800) turbo.renderFrame(high);
    });
    VideoFrame low;
    turbo.renderFrame(low);
    if (high.pixels.size() != 640 * 400 || low.pixels.size() != 640 * 200) return false;
    return high.pixels[0] == 0x0000ff && high.pixels[640] == 0xff0000 &&
           high.pixels[2 * 640 + 1] == 0x0000ff && high.pixels[399 * 640] == 0x00ff00 &&
           low.pixels[0] == 0xff0000 && turbo.peek(0xa000) == 8 &&
           turbo.peek(0xa001) == 8 && turbo.peek(0xa002) == 0 && turbo.peek(0xa003) == 0x80 &&
           turbo.peek(0xa004) == 0 && turbo.peek(0xa005) == 0x41 && turbo.peek(0xa006) == 0x19;
}

bool dmaDisk()
{
    auto image = ace88::D88Image::parse(ace88::D88Image::blank(true), 1);
    if (!image || !image->formatTrack(0, 0, std::array{ace88::SectorId{0, 0, 1, 3}}, 0x4a)) return false;
    std::array<std::uint8_t, 1024> data;
    for (unsigned i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i ^ (i >> 8));
    image->writeSector(0, 0, 0, data, false);
    Program p;
    p.emit({0x31, 0x00, 0xee, 0x3e, 2, 0xed, 0x47, 0xed, 0x5e}); // SP, I, IM 2
    p.sample(0x0ffe, 7);
    p.out(0x0ffc, 0x80);
    p.out(0x0ffa, 1);
    p.dma({0xc3, 0x7d, 0xfb, 0x0f, 0xff, 0x03, 0x2c, 0x10,
           0xdd, 0x00, 0x90, 0x12, 0xd0, 0xa0, 0x82, 0xcf, 0x87});
    p.out(0x0ff8, 0x80);
    p.emit({0xfb, 0x76}); // EI; HALT until DMA interrupt
    p.sample(0x0ff8, 2);
    p.dma({0xbf});
    p.sample(0x1f80, 3);
    p.emit({0x76});
    p.rom[0x02d0] = 0;
    p.rom[0x02d1] = 3;
    p.cursor = p.rom.begin() + 0x0300;
    p.emit({0x3e, 0x5a, 0x32, 0, 0xa0, 0xed, 0x4d}); // Marker; RETI
    Machine turbo(p.rom, {}, Model::X1turbo);
    if (!turbo.mountDisk(0, image->bytes())) return false;
    const auto diskEvent = [](const BusEvent& event) {
        return (event.cycle == BusCycle::DmaIn && event.address == 0x0ffb) ||
               event.cycle == BusCycle::DmaWrite || event.cycle == BusCycle::InterruptAck;
    };
    std::vector<BusEvent> trace;
    const auto collect = [&](BusEvent event) {
        if (diskEvent(event)) trace.push_back(event);
    };
    turbo.runUntil(32'000, collect);
    if (turbo.peek(0xa000) != 0) return false;
    turbo.runUntil(90'000, collect);
    const auto acknowledgements = std::ranges::count_if(trace, [](BusEvent event) {
        return event.cycle == BusCycle::InterruptAck && event.data == 0xd0;
    });
    if (trace.empty() || trace.front().cycle != BusCycle::DmaIn ||
        trace.front().tick < (32 + 21) * 64) return false;

    Machine sliced(p.rom, {}, Model::X1turbo);
    if (!sliced.mountDisk(0, image->bytes())) return false;
    std::vector<BusEvent> slicedTrace;
    for (Tick stop = 73; stop <= 90'000 + 72; stop += 73) {
        sliced.runUntil(std::min<Tick>(stop, 90'000), [&](BusEvent event) {
            if (diskEvent(event)) slicedTrace.push_back(event);
        });
    }
    if (trace != slicedTrace) return false;
    for (unsigned i = 0; i < data.size(); ++i) {
        if (turbo.peek(0x9000 + i) != data[i]) return false;
    }
    return turbo.halted() && acknowledgements == 1 && turbo.peek(0xa000) == 0x5a &&
           turbo.peek(0xa002) == 0 && (turbo.peek(0xa003) & 0x20) == 0;
}

bool highDensityWrite()
{
    auto image = ace88::D88Image::parse(ace88::D88Image::blank(true), 1);
    if (!image || !image->formatTrack(76, 1, std::array{ace88::SectorId{76, 1, 8, 3}}, 0xe5)) return false;
    Fdc base;
    Fdc turbo(true);
    if (base.mount(0, image->bytes(), 0) || !turbo.mount(0, image->bytes(), 0)) return false;

    turbo.write(0x0ffc, 0x90, 0); // Drive 0, motor on, head 1.
    turbo.read(0x0ffe, 0);
    turbo.write(0x0ffb, 76, 0);
    turbo.write(0x0ff8, 0x10, 0);
    constexpr Tick seekDone = 76 * 6 * (Machine::clockHz / 1000);
    if (turbo.read(0x0ff9, seekDone) != 76) return false;
    turbo.write(0x0ffa, 8, seekDone);
    turbo.read(0x0fff, seekDone);
    turbo.write(0x0ff8, 0x80, seekDone);
    constexpr Tick rotation = Machine::clockHz / 5;
    constexpr auto densityTimeout = seekDone + 5 * rotation - seekDone % rotation;
    if (turbo.read(0x0ff8, densityTimeout - 1) != 1 ||
        turbo.read(0x0ff8, densityTimeout) != 0x10) return false; // Density mismatch.
    turbo.read(0x0ffe, densityTimeout);
    turbo.write(0x0ff8, 0xa0, densityTimeout);
    constexpr auto firstByte = densityTimeout + (32 + 2) * 64;
    for (unsigned i = 0; i < 1024; ++i) {
        const auto tick = firstByte + i * 64;
        if (turbo.dmaRequest(tick - 1) || !turbo.dmaRequest(tick)) return false;
        turbo.write(0x0ffb, static_cast<std::uint8_t>(i ^ 0x51), tick);
    }
    const auto done = firstByte + 1024 * 64;
    if (!turbo.interruptPending(done) || turbo.read(0x0ff8, done) != 0) return false;
    const auto saved = ace88::D88Image::parse(turbo.image(0), 1);
    if (!saved || saved->track(76, 1).size() != 1) return false;
    const auto payload = saved->payload(saved->track(76, 1).front());
    if (payload.size() != 1024) return false;
    for (unsigned i = 0; i < payload.size(); ++i) {
        if (payload[i] != static_cast<std::uint8_t>(i ^ 0x51)) return false;
    }
    std::vector<std::uint8_t> protectedImage(turbo.image(0).begin(), turbo.image(0).end());
    protectedImage[ace88::D88Image::protectOffset] = 0x10;
    if (!turbo.mount(0, protectedImage, done)) return false;
    turbo.write(0x0ff8, 0xa0, done);
    if (turbo.read(0x0ff8, done) != 0x40 || !std::ranges::equal(turbo.image(0), protectedImage)) return false;

    turbo.write(0x0ff8, 0x90, done);
    constexpr auto readLead = 21 * 64;
    const auto firstRead = done + rotation - done % rotation + 32 * 64 + readLead;
    const auto lastRead = firstRead + 1023 * 64;
    for (unsigned i = 0; i < 1024; ++i) {
        if (turbo.read(0x0ffb, firstRead + i * 64) != payload[i]) return false;
    }
    if (turbo.read(0x0ff8, lastRead + 64) != 1 || turbo.dmaRequest(lastRead + 64) ||
        turbo.interruptPending(lastRead + 64)) return false;
    auto timeout = turbo;
    const auto searchEnd = lastRead + 5 * rotation - lastRead % rotation;
    if (timeout.interruptPending(searchEnd - 1) || !timeout.interruptPending(searchEnd) ||
        timeout.read(0x0ff8, searchEnd) != 0x10) return false;
    turbo.write(0x0ff8, 0xd0, lastRead + 65);
    return turbo.read(0x0ff8, lastRead + 65) == 0 && !turbo.interruptPending(lastRead + 65);
}

bool compatibilityDisplay()
{
    FontRom font{};
    FontRom16 font16{};
    font['A' * 8 + 7] = 0x80;
    font16['A' * 16 + 7] = 0x40;
    Video x1(font), turbo(font, Model::X1turbo, font16);
    const auto crtc = [](Video& video, std::uint8_t index, std::uint8_t value) {
        video.write(0x1800, index, 0);
        video.write(0x1801, value, 0);
    };
    for (auto* video : {&x1, &turbo}) {
        crtc(*video, 0, 55);
        crtc(*video, 1, 40);
        crtc(*video, 4, 31);
        crtc(*video, 5, 2);
        crtc(*video, 6, 25);
        crtc(*video, 9, 7);
        crtc(*video, 10, 0x20);
        crtc(*video, 12, 4);
        video->setNarrow(true);
        video->write(0x3400, 'A', 0);
        video->write(0x2400, 7, 0);
        video->write(0x340b, 'B', 0);
        video->write(0x240b, 0x21, 0); // Blue PCG, column 11.
        video->write(0x8c00, 0x80, 0); // Red on bitmap raster 1.
        video->write(0xfc00 + 960, 0x80, 0); // Green on the last raster of row 24.
    }
    turbo.write(0x1fd0, 3, 0);
    // In the legacy timing this write lands at column 11, raster 1.
    x1.write(0x1500, 0x80, 300);
    turbo.write(0x1500, 0x80, 300);
    VideoFrame expected, actual;
    x1.render(0, expected);
    turbo.render(0, actual);
    constexpr auto width = VideoFrame::width;
    if (actual.height != 200 || actual.pixels != expected.pixels ||
        (x1.status(60000) & 0x80) || x1.status(60000) != turbo.status(60000) ||
        actual.pixels[width + 11 * 16] != 0x0000ff ||
        actual.pixels[width] != 0xff0000 || actual.pixels[7 * width] != 0xffffff ||
        actual.pixels[199 * width] != 0x00ff00) return false;

    crtc(turbo, 9, 15);
    turbo.render(0, actual);
    return actual.height == 400 && actual.pixels[2 * width] == 0xff0000 &&
           actual.pixels[3 * width] == 0xff0000 && actual.pixels[399 * width] == 0x00ff00;
}

bool fastPcg()
{
    for (const auto model : {Model::X1turbo, Model::X1turboZ}) {
        Video video({}, model);
        const auto write = [&](std::uint16_t address, std::uint8_t value) {
            video.write(address, value, 0);
        };
        for (const auto [reg, value] : std::array{
                 std::array{1, 4}, std::array{4, 27}, std::array{6, 1}, std::array{9, 15}, std::array{10, 0x20}}) {
            write(0x1800, reg);
            write(0x1801, value);
        }
        write(0x1fd0, 0x21);
        constexpr std::array slots{0x7ff, 0x3ff, 0x5ff, 0x1ff};
        for (unsigned i = 0; i < slots.size(); ++i) {
            write(0x2000 + slots[i], 0x20);
            write(0x3000 + slots[i], 'A' + i);
            write(0x2000 + i, 0x27);
            write(0x3000 + i, 'A' + i);
        }
        for (unsigned i = 0; i < slots.size(); ++i) {
            const auto bit = static_cast<std::uint8_t>(0x80 >> i);
            write(0x1506, bit);
            write(0x1606, bit >> 1);
            write(0x1706, bit >> 2);
            if (video.read(0x15f7, 211) != bit || video.read(0x16f7, 283) != bit >> 1 ||
                video.read(0x17f7, 449) != bit >> 2) return false;
            write(0x2000 + slots[i], 0);
        }

        VideoFrame frame;
        video.render(0, frame);
        if (frame.height != 400) return false;
        for (unsigned i = 0; i < slots.size(); ++i) {
            const auto pixel = 6 * VideoFrame::width + i * 9;
            if (frame.pixels[pixel] != 0x0000ff || frame.pixels[pixel + 1] != 0xff0000 ||
                frame.pixels[pixel + 2] != 0x00ff00 || frame.pixels[pixel + VideoFrame::width] != 0x0000ff ||
                frame.pixels[pixel - VideoFrame::width] != 0) return false;
        }
    }
    return true;
}

bool digitalTextClip()
{
    FontRom font{};
    font['A' * 8] = 0xc0;
    for (const auto model : {Model::X1, Model::X1turbo, Model::X1turboZ}) {
        Video video(font, model);
        const auto write = [&](std::uint16_t address, std::uint8_t value) {
            video.write(address, value, 0);
        };
        for (const auto [reg, value] : std::array{
                 std::array{1, 3}, std::array{4, 27}, std::array{6, 1}, std::array{9, 15}, std::array{10, 0x20}}) {
            write(0x1800, reg);
            write(0x1801, value);
        }
        write(0x1fd0, 3);
        write(0x3000, 'A');
        write(0x2000, 1); // Blue text, including over red graphics.
        write(0x3001, 'A');
        write(0x2001, 4); // Green text.
        write(0x8000, 0x80); // Red graphics under the first blue pixel.
        write(0xc002, 0x80); // Green graphics outside text.

        VideoFrame frame;
        const bool turbo = model != Model::X1;
        write(0x1fe0, 1); // Disabled, with blue selected.
        video.render(0, frame);
        if (frame.pixels[0] != 0x0000ff || frame.pixels[1] != 0x0000ff) return false;
        write(0x1fe0, 9);
        video.render(0, frame);
        if (frame.pixels[0] != (turbo ? 0 : 0x0000ff) || frame.pixels[1] != (turbo ? 0 : 0x0000ff) ||
            frame.pixels[8] != 0x00ff00 || frame.pixels[16] != 0x00ff00) return false;
        write(0x1300, 1 << 2);
        video.render(0, frame);
        if (frame.pixels[0] != 0xff0000 || frame.pixels[1] != (turbo ? 0 : 0x0000ff)) return false;
        write(0x1fe0, 12); // Select green, leaving the blue text untouched.
        video.render(0, frame);
        if (frame.pixels[1] != 0x0000ff || frame.pixels[8] != (turbo ? 0 : 0x00ff00) ||
            frame.pixels[16] != 0x00ff00) return false;

        if (video.read(0x1fe0, 0) != (model == Model::X1turboZ ? 12 : 0xff)) return false;
        video.reset();
        if (model == Model::X1turboZ && video.read(0x1fe0, 0) != 0) return false;
    }
    return true;
}

bool dmaVideo()
{
    Program p;
    p.out(0x1fd0, 0x10);
    p.emit({0x21, 0x00, 0x90, 0x36, 0x11, 0x23, 0x36, 0x22, 0x23, 0x36, 0x33});
    p.dma({0xc3, 0x7d, 2, 0x90, 2, 0, 0x04, 0x18, 0xad, 0, 0x40, 0x82, 0xcf, 0xb3, 0x87});
    p.sample(0x4000, 0);
    p.sample(0x4001, 1);
    p.sample(0x4002, 2);
    p.out(0x1fd0, 0);
    p.sample(0x4000, 3);
    p.emit({0x76});

    Machine single(p.rom, {}, Model::X1turbo);
    Machine split(p.rom, {}, Model::X1turbo);
    std::vector<BusEvent> all, slices;
    single.runUntil(1500, [&](BusEvent event) { all.push_back(event); });
    for (Tick tick = 5; tick <= 1500; tick += 5) {
        split.runUntil(tick, [&](BusEvent event) { slices.push_back(event); });
    }
    const auto first = std::ranges::find(all, BusCycle::DmaRead, &BusEvent::cycle);
    const auto last = std::ranges::find(all, std::uint16_t{0x4002}, &BusEvent::address);
    if (all != slices || first == all.end() || last == all.end() || last < first) return false;
    return std::all_of(first, last + 1, [](BusEvent e) {
        return e.cycle == BusCycle::DmaRead || e.cycle == BusCycle::DmaOut;
    }) && (last - first == 5) && single.peek(0xa000) == 0x33 &&
        single.peek(0xa001) == 0x22 && single.peek(0xa002) == 0x11 && single.peek(0xa003) == 0;
}

bool dmaForceReady()
{
    Program p;
    p.dma({0xc3, 0x7d, 0x00, 0x01, 0x01, 0x00, 0x14, 0x10,
           0x8d, 0x00, 0x90, 0x82, 0xcf, 0xb3, 0x87});
    p.emit({0x76});
    p.rom[0x100] = 0x55;
    p.rom[0x101] = 0xaa;
    Machine machine(p.rom, {}, Model::X1turboZ);
    unsigned writes = 0;
    machine.runUntil(2000, [&](BusEvent event) {
        if (event.cycle == BusCycle::DmaWrite) ++writes;
    });
    return writes == 1 && machine.peek(0x9000) == 0x55 && machine.peek(0x9001) == 0;
}

bool dmaStatusRead()
{
    Program p;
    p.dma({0x7d, 0x34, 0x12, 0, 0, 0xcf, 0xbb, 0x18, 0xa7}); // RR3 and RR4.
    p.sample(0x1f80, 0);
    p.sample(0x1f80, 1);
    p.dma({0xbf});
    p.sample(0x1f80, 2);
    p.dma({0xa7});
    p.sample(0x1f80, 3);
    p.sample(0x1f80, 4);
    p.emit({0x76});
    Machine machine(p.rom, {}, Model::X1turbo);
    machine.runUntil(2000);
    return machine.peek(0xa000) == 0x34 && machine.peek(0xa001) == 0x12 &&
        (machine.peek(0xa002) & 0x12) == 0x12 &&
        machine.peek(0xa003) == 0x34 && machine.peek(0xa004) == 0x12;
}

} // namespace

int main()
{
    const auto screen = display();
    const auto disk = dmaDisk();
    const auto write = highDensityWrite();
    const auto videoDma = dmaVideo();
    const auto legacyScreen = compatibilityDisplay();
    const auto textClip = digitalTextClip();
    const auto fastPatterns = fastPcg();
    const auto forceReady = dmaForceReady();
    const auto statusRead = dmaStatusRead();
    if (!screen) std::cerr << "Turbo display or VRAM pages differ\n";
    if (!disk) std::cerr << "2HD DMA and interrupt differ\n";
    if (!write) std::cerr << "2HD sector writes, protection or density switch differ\n";
    if (!videoDma) std::cerr << "DMA to VRAM or split bus timing differs\n";
    if (!legacyScreen) std::cerr << "24 kHz compatibility rasters differ\n";
    if (!textClip) std::cerr << "Digital text black clipping or layer priority differs\n";
    if (!fastPatterns) std::cerr << "Fast PCG addressing or rendered patterns differ\n";
    if (!forceReady) std::cerr << "Force Ready transferred more than one byte with RDY inactive\n";
    if (!statusRead) std::cerr << "DMA Read Status Byte disturbed the read mask\n";
    return screen && disk && write && videoDma && legacyScreen && textClip && fastPatterns &&
        forceReady && statusRead ? 0 : 1;
}

#pragma once

#include <cstdint>
#include <span>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "core/asic.h"
#include "core/audio.h"
#include "core/cartridge.h"
#include "core/crtc.h"
#include "core/fdc.h"
#include "core/c4cpc.h"
#include "core/gate_array.h"
#include "core/gotek.h"
#include "core/ide.h"
#include "core/keyboard.h"
#include "core/memory.h"
#include "core/monitor.h"
#include "core/ppi.h"
#include "core/printerport.h"
#include "core/psg.h"
#include "core/tape.h"
#include "core/xmem.h"
#include "core/dandanator.h"
#include "core/z80.h"

namespace tuxape {

// A complete Amstrad CPC: the Z80 and every chip around it, wired together.
//
// Time is counted in Z80 T-states (4 MHz). The Gate Array only lets the Z80
// proceed on one T-state in four, so every machine cycle is stretched until
// it lines up with the video hardware; that stretching happens here, in the
// bus functions the CPU core calls.
class Cpc {
public:
    // The firmware's standard frame: 312 lines of 64 microseconds.
    static constexpr uint32_t kFrameMicroseconds = 312 * 64;

    Cpc();

    // The reset button. RAM contents survive.
    void reset();
    // Power off and on again: reset, with RAM cleared.
    void coldReset();

    // Runs the machine for a length of emulated time. The last instruction
    // may run over; the excess is taken off the next call.
    void run(uint32_t microseconds);
    void runFrame() { run(kFrameMicroseconds); }
    // Runs to where the CRTC's VSYNC begins, the instruction in progress
    // there being finished, or for `longest` microseconds if none comes.
    // Breakpoints stop it as they stop run().
    void runToVsync(uint32_t longest);

    // Brings the machine's clocks into step with one another and forgets
    // any time owed, so that what it does from here depends on its state
    // alone: a recorded session starts with this, when recorded and when
    // played back.
    void alignClocks();

    // For a debugger. One instruction, or one turn of one that repeats
    // (LDIR): a single step. And, for the hook below to stop the machine
    // on a breakpoint, an end to run() before the instruction it was
    // called for; run() then returns early.
    void stepInstruction();
    void stopRun() { stopRun_ = true; }
    // ED FF, which no program uses, as a breakpoint written into the
    // program: run() ends after it, and breakInstructionHit() says so once.
    void setBreakInstructions(bool on) { breakInstructions_ = on; }
    bool breakInstructionHit()
    {
        const bool hit = breakInstructionHit_;
        breakInstructionHit_ = false;
        return hit;
    }

    // Calls `hook` just before the instruction at a watched address runs.
    // Tools use this to observe a program, for instance to collect what it
    // prints by watching the firmware's character output routine.
    using ExecHook = std::function<void(uint16_t pc)>;
    void setExecHook(ExecHook hook) { execHook_ = std::move(hook); }
    void watchAddress(uint16_t addr, bool watch = true);

    // For breakpoints on memory and on input and output. `hook` is called
    // when the program reads or writes a byte at a watched address (not
    // when it fetches an instruction there): a write's hook comes before
    // the byte is stored, with the one it replaces. The other is called at
    // every input and output, with the value that went through.
    using MemoryHook = std::function<void(uint16_t addr, uint8_t value, uint8_t previous, bool write)>;
    void setMemoryHook(MemoryHook hook) { memoryHook_ = std::move(hook); }
    void watchMemory(uint16_t addr, bool reads, bool writes);
    void clearMemoryWatches();
    using IoHook = std::function<void(uint16_t port, uint8_t value, bool write)>;
    void setIoHook(IoHook hook) { ioHook_ = std::move(hook); }

    // "SSM" codes: a program can signal the emulator by executing two
    // do-nothing opcodes in a row, ED ll ED hh (the convention comes from the
    // Logon System Shaker tests). `hook` receives hh * 256 + ll.
    using SsmHook = std::function<void(uint16_t code)>;
    void setSsmHook(SsmHook hook) { ssmHook_ = std::move(hook); }

    // T-states since power on.
    uint64_t clock() const { return clk_; }
    // The same in microseconds, which is what the slower peripherals count in.
    uint64_t microseconds() const { return clk_ >> 2; }
    // The microsecond the instruction about to run starts in, once the
    // Gate Array has let its first cycle through: between two
    // instructions, the difference is the time the program took, to the
    // microsecond.
    uint64_t instructionTime() const { return (clk_ + 7 - ((kReadyPhase + 3) & 3)) >> 2; }

    Z80<Cpc>& cpu() { return cpu_; }
    Memory& memory() { return memory_; }
    Crtc& crtc() { return crtc_; }
    GateArray& gateArray() { return gateArray_; }
    Monitor& monitor() { return monitor_; }

    // Where on the picture the Z80 took its interrupts, for the Registers
    // window's "Row Highlight": the line and the column the beam was at,
    // and the line's number as the machine counts it (on a Plus, what a
    // program gives the ASIC to have its interrupt there; elsewhere from
    // the start of the CRTC's frame).
    struct InterruptMark {
        int16_t line;
        int16_t column;
        int16_t crtcLine;
        bool operator==(const InterruptMark&) const = default;
    };
    // Those of the last picture the monitor finished, or of the one it is
    // drawing.
    const std::vector<InterruptMark>& interruptMarks(bool finished) const
    {
        static const std::vector<InterruptMark> none;
        const uint64_t frame = monitor_.frameNumber();
        if (marksFrame_ == frame)
            return finished ? finishedMarks_ : marks_;
        return finished && marksFrame_ + 1 == frame ? marks_ : none;
    }
    // Where the CRTC's sync pulses fell, for the Registers window's "HBL /
    // VBL" box, only while asked for: an HSYNC a line (on the picture's
    // line, from its column, for so many microseconds, from that character)
    // and each VSYNC (from that line, for so many lines, and its number as
    // for an interrupt). Those of the last picture finished.
    struct HsyncMark {
        int16_t line;
        int16_t column;
        int16_t width;
        uint8_t hcc;
        bool operator==(const HsyncMark&) const = default;
    };
    struct VsyncMark {
        int16_t line;
        int16_t lines;
        int16_t crtcLine;
        bool operator==(const VsyncMark&) const = default;
    };
    struct SyncMarks {
        std::vector<HsyncMark> hsyncs;
        std::vector<VsyncMark> vsyncs;
        bool operator==(const SyncMarks&) const = default;
    };
    void setSyncMarksWanted(bool wanted);
    const SyncMarks& syncMarks() const { return finishedSyncs_; }

    // What else "Row Highlight" shows, only while asked for: the interrupts
    // asked for, whether the Z80 took them or not, by the Gate Array's
    // counter of 52 lines, by the Plus's raster interrupt (PRI), by its
    // sound channels.
    enum class InterruptSource : uint8_t { Counter, Raster, Channel0, Channel1, Channel2 };
    struct RaisedMark {
        int16_t line;
        int16_t column;
        int16_t crtcLine;
        InterruptSource source;
        bool taken;
        bool operator==(const RaisedMark&) const = default;
    };
    void setRaisedMarksWanted(bool wanted);
    // Those of the last picture the monitor finished.
    const std::vector<RaisedMark>& raisedMarks() const
    {
        static const std::vector<RaisedMark> none;
        const uint64_t frame = monitor_.frameNumber();
        if (raisedFrame_ == frame)
            return finishedRaised_;
        return raisedFrame_ + 1 == frame ? raised_ : none;
    }

    Ppi& ppi() { return ppi_; }
    Psg& psg() { return psg_; }
    Keyboard& keyboard() { return keyboard_; }
    Fdc& fdc() { return fdc_; }
    TapeDeck& tape() { return tape_; }

    // A Plus machine: a cartridge in place of the ROMs, and the ASIC with
    // what it adds. `discRom` is for a machine with a disc drive, where ROM
    // 7 is the cartridge's AMSDOS. Without a cartridge the machine is a CPC
    // again. Neither resets the machine.
    // `large`: a cartridge of more than 512K is in slots (see
    // Memory::setCartridge), not cut to its first 32 pages.
    void setCartridge(const Cartridge* cartridge, bool discRom = true, bool large = false);
    // Romantic Robot's Multiface II, on the expansion port: its ROM (8K;
    // empty for none). OUT &FEE8 pages its ROM and RAM in, OUT &FEEA out,
    // and it keeps in its RAM what the machine writes to the ports that
    // cannot be read back: the Gate Array's, the CRTC's, the ROM select
    // and the PPI's control.
    void setMultiface(std::span<const uint8_t> rom);
    bool hasMultiface() const { return memory_.hasMultiface(); }
    // Its red button: the machine is stopped where it is and the
    // Multiface's own program takes over. Nothing without one, or while
    // it is paged in already.
    void multifaceStop();
    // An X-MEM card on the expansion port (see xmem.h): put in, its flash
    // memory erased, or taken out. Null without one. The RAM it brings is
    // fitted like any other, with Memory::setRam. `file` is where its
    // flash memory is kept, for whoever reads and writes it there.
    void fitXmem(bool fitted, const std::string& file = {});
    Xmem* xmem() { return xmem_.get(); }
    const std::string& xmemFile() const { return xmemFile_; }
    // A Dandanator cartridge (see dandanator.h): put in, its flash erased,
    // or taken out. Null without one. `file` is where its flash is kept.
    void fitDandanator(bool fitted, const std::string& file = {});
    Dandanator* dandanator() { return dandanator_.get(); }
    const std::string& dandanatorFile() const { return dandanatorFile_; }
    // An X-MASS card (see ide.h): an IDE disc that is a file, put in or,
    // without a file's name, taken out. Null without one.
    void fitIde(const std::string& file);
    IdeDisc* ide() { return ide_.get(); }
    // A Gotek with HxC's firmware (see gotek.h) in place of drive `drive`
    // (0 for A:), whose disc goes; -1 takes it out, a 3" drive back in its
    // place. Null without one.
    void fitGotek(int drive);
    // A C4CPC (see c4cpc.h) in the cartridge port, or none: with one, the
    // machine is a Plus whose cartridge is the C4CPC's RAM, what its
    // switches choose loaded at power on (startC4cpc, or coldReset).
    void fitC4cpc(bool fitted);
    C4cpc* c4cpc() { return c4cpc_.get(); }
    // Its reset button: the cartridge of its switches, the machine started
    // again on it.
    void startC4cpc();
    Gotek* gotek() { return gotek_.get(); }
    bool plus() const { return plus_; }
    Asic& asic() { return asic_; }
    // The AMX mouse, on the joystick's port. The host says how far it has
    // moved, in the mouse's own steps (right and down are positive), and
    // which buttons are down; the machine finds the steps one at a time on
    // the joystick's direction lines, one for each look at the joystick, as
    // with the real thing. The left button is fire 2, the right fire 1.
    void setAmxMouse(bool on)
    {
        amx_ = on;
        amxX_ = amxY_ = 0;
        amxButtons_ = amxPulse_ = 0;
    }
    bool amxMouse() const { return amx_; }
    void moveAmxMouse(int dx, int dy)
    {
        amxX_ += dx;
        amxY_ += dy;
    }
    void setAmxButtons(bool left, bool middle, bool right)
    {
        amxButtons_ = static_cast<uint8_t>((left ? 0x10 : 0) | (right ? 0x20 : 0) | (middle ? 0x40 : 0));
    }
    uint8_t amxButtons() const { return amxButtons_; }
    // The printer's port (&EFxx). With a hook, a printer is there: each
    // character a program prints is handed to it, and the port's "busy"
    // line says the printer is ready for more.
    using PrinterHook = std::function<void(uint8_t character)>;
    void setPrinterHook(PrinterHook hook) { printerHook_ = std::move(hook); }
    // A printer with a mechanism of its own (see dmp2000.h): told each
    // character at the microsecond the strobe falls, it says when it is
    // busy. On a Plus it is given eight bits, the eighth being bit 3 of the
    // CRTC's register 12. It is the caller's, and wins over a hook.
    void setPrinter(PrinterPort* printer) { printer_ = printer; }
    // Two converters that make sound of the bytes written to them: the
    // Digiblaster, on the printer's port, and the AmDrum, on &FFxx. The
    // last byte either was given is what is heard.
    void setDigiblaster(bool on)
    {
        digiblaster_ = on;
        dac_ = 0x80;
    }
    void setAmDrum(bool on)
    {
        amDrum_ = on;
        dac_ = 0x80;
    }
    // WinAPE's "Turbo Mode": every instruction takes one microsecond, an
    // output two. Nothing like a real machine, and a good deal faster.
    void setTurbo(bool on) { turbo_ = on; }
    bool turbo() const { return turbo_; }
    // WinAPE's "Plus PPI Emulation": the 8255 behaves as the one inside a
    // Plus's ASIC does, on a machine that is not a Plus.
    void setPlusPpi(bool on)
    {
        plusPpi_ = on;
        ppi_.setPlus(plus_ || plusPpi_);
    }
    bool plusPpi() const { return plusPpi_; }
    // WinAPE's "Tape Loading Sounds": what the tape plays is heard while
    // a program listens to it.
    void setTapeSound(bool on) { tapeSound_ = on; }
    // Whether the machine has a floppy disc controller: not the 464 Plus,
    // whose board has the 6128 Plus's places for it left empty. Without
    // one, its ports read the empty bus (&FF) and writes go nowhere.
    void setDiscInterface(bool fitted) { discInterface_ = fitted; }
    bool discInterface() const { return discInterface_; }
    bool tapeSound() const { return tapeSound_; }
    // Sound output. Set its sample rate to start receiving samples.
    AudioMixer& audio() { return audio_; }

    // ---- Z80 bus (see z80.h) -----------------------------------------------

    uint8_t m1(uint16_t addr)
    {
        advance(1);
        waitForGateArray();
        advance(1);
        const uint8_t v = memory_.read(addr);
        // A Dandanator listens to every opcode fetched.
        if (dandanator_) [[unlikely]]
            if (dandanator_->fetched(v))
                memory_.dandanatorChanged();
        advance(2);
        return v;
    }

    uint8_t read(uint16_t addr)
    {
        advance(1);
        waitForGateArray();
        advance(1);
        uint8_t v = memory_.read(addr);
        if (memory_.readsWatched()) [[unlikely]]
            watchRead(addr);
        // Nothing answers in the unused parts of the ASIC's page of
        // registers: what is read there is what the bus last carried, the
        // last byte of the instruction that does the reading (Kevin
        // Thacker's "asicfloat" on a real machine: &7E for LD A,(HL), the
        // address's own high byte for LD A,(nn)).
        if (memory_.registersMapped() && addr >= 0x5000 && addr < 0x8000) [[unlikely]] {
            // What can be read back: the sprites' places, the palette, the
            // analogue inputs and the sound channels' status. The raster
            // registers at &6800 can only be written.
            const bool used = (addr >= 0x6000 && addr < 0x6080) || (addr >= 0x6400 && addr < 0x6440)
                              || (addr >= 0x6808 && addr < 0x6810) || (addr >= 0x6C00 && addr < 0x6C10);
            if (!used)
                v = memory_.read(static_cast<uint16_t>(cpu_.pc - 1));
        }
        if (memoryWatched_) [[unlikely]]
            memoryAccess(addr, v, v, false);
        advance(1);
        return v;
    }

    void write(uint16_t addr, uint8_t value)
    {
        advance(1);
        waitForGateArray();
        advance(1);
        if (memoryWatched_) [[unlikely]]
            memoryAccess(addr, value, memory_.readRam(addr), true);
        memory_.write(addr, value);
        advance(1);
    }

    uint8_t in(uint16_t port)
    {
        advance(2);
        waitForGateArray();
        advance(1);
        const uint8_t v = ioRead(port);
        // The Gate Array inside the ASIC does not look at which way the
        // data goes: read from, it takes what is left on the bus, the last
        // byte of the instruction, as if it were written.
        if (plus_ && (port & 0xC000) == 0x4000)
            gateArrayWrite(memory_.read(static_cast<uint16_t>(cpu_.pc - 1)), static_cast<uint8_t>(port >> 8));
        if (ioHook_) [[unlikely]]
            ioHook_(port, v, false);
        advance(1);
        return v;
    }

    void out(uint16_t port, uint8_t value)
    {
        // The devices see the write as soon as the I/O cycle is under way,
        // before the wait: with OUT (C),r that is the instruction's third
        // microsecond. The CRTC inside an ASIC (types 3 and 4) samples the
        // bus later and catches it on the fourth. (Compendium, 4.4.3.)
        //
        // Within that microsecond the write does not always come at the
        // same place. An I/O cycle that starts a T-state before the
        // microsecond (OUTI, OUT (n),A) needs no extra wait and reaches the
        // CRTC a quarter of a microsecond sooner than one that starts with
        // it (OUT (C),r): soon enough to have a say in what the chip does
        // with its HSYNC on that character (Compendium 14.5.4).
        const bool early = (clk_ & 3) == 3;
        if (turbo_) [[unlikely]]
            turboLeft_ += 4;  // an output takes a second microsecond
        // The UM6845R makes up its mind about C0 a little way into the
        // character: an early write to R0 counts for the comparison that
        // ends, or does not end, the line on the character it arrives on.
        // R0 raised by an OUTI whose fifth microsecond falls just after
        // the line's last character keeps the line going (Compendium 13.3,
        // 13.6.2, 13.7.1.1; Shaker "OUTI story", two results that a real
        // chip gives and no other type).
        const bool sooner = early && crtc_.type() == CrtcType::UM6845R && (port & 0x4300) == 0x0100
                            && crtc_.selected() == 0;
        if (sooner) [[unlikely]]
            crtcWrite(port, value, early);
        advance(2);
        const bool lateCrtc = crtc_.type() == CrtcType::AsicPlus || crtc_.type() == CrtcType::PreAsic;
        ioWrite(port, value);
        if (!lateCrtc && !sooner)
            crtcWrite(port, value, early);
        waitForGateArray();
        advance(1);
        if (lateCrtc)
            crtcWrite(port, value, early);
        if (ioHook_) [[unlikely]]
            ioHook_(port, value, true);
        advance(1);
    }

    void tick(int tstates) { advance(tstates); }

    // The Gate Array's clock runs half a microsecond ahead of the place
    // where this model moves the picture on, and the Z80 looks at INT as its
    // last T-state begins. Put together, an instruction ending one T-state
    // short of a microsecond already sees the interrupt that the end of an
    // HSYNC raises there (Compendium 27.7.2, the two ADD HL,DE in a row).
    //
    // The ASICs (the Plus's, and the "cost down" CPC's) raise it a little
    // sooner still within the microsecond: an instruction ending two
    // T-states short sees it too. The Shaker's "INT Z80A signal" runs
    // through a field of one instruction and notes where each interrupt
    // stops it. With NOP (4 T-states) and CP (HL) (7) every machine gives
    // the same addresses; with DEC DE (6), which ends half-way through a
    // microsecond, real machines of types 3 and 4 are stopped one
    // instruction sooner than those of types 0, 1 and 2 (&0758, &077A,
    // &0779... against &0759, &0779, &077A...).
    bool irq()
    {
        runVideo(clk_ + (static_cast<unsigned>(crtc_.type()) >= static_cast<unsigned>(CrtcType::AsicPlus) ? 2 : 1));
        return gateArray_.interruptRequested() || (plus_ && asic_.interruptPending());
    }

    void unusedEd(uint8_t op)
    {
        if (ssmHook_)
            ssmOpcode(op);
        if (breakInstructions_ && op == 0xFF)
            stopRun_ = breakInstructionHit_ = true;
    }

    uint8_t irqAck()
    {
        advance(3);
        waitForGateArray();
        advance(1);
        // The acknowledge takes bit 5 off the line counter. An HSYNC ending
        // within the half microsecond that follows has, for the Gate Array,
        // already ended and been counted (Compendium 27.7.1; which comes
        // first is what the Shaker's "killer" test measures, instruction by
        // instruction).
        runVideo(clk_ + 2);
        const bool raster = gateArray_.interruptRequested();
        markInterrupt();
        if (raisedWanted_) [[unlikely]]
            noteInterruptTaken(raster);
        gateArray_.acknowledgeInterrupt();
        advance(2);
        // On a Plus the ASIC puts its vector on the bus; on a CPC nothing
        // drives it.
        return plus_ ? asic_.acknowledgeInterrupt(raster) : 0xFF;
    }

private:
    // T-state, within each microsecond, on which the Gate Array releases
    // the WAIT line.
    static constexpr unsigned kReadyPhase = 1;

    // The interrupts of the picture being drawn, and of the one before.
    std::vector<InterruptMark> marks_, finishedMarks_;
    uint64_t marksFrame_ = 0;  // the picture marks_ are of
    void markInterrupt()
    {
        const uint64_t frame = monitor_.frameNumber();
        if (frame != marksFrame_) {
            if (frame == marksFrame_ + 1)
                finishedMarks_.swap(marks_);
            else
                finishedMarks_.clear();
            marks_.clear();
            marksFrame_ = frame;
        }
        marks_.push_back({static_cast<int16_t>(monitor_.rasterLine()), static_cast<int16_t>(monitor_.beamColumn()),
                          static_cast<int16_t>(crtcLineNumber())});
    }
    int crtcLineNumber() const { return plus_ ? crtc_.asicLine() : crtc_.frameLine(); }

    Z80<Cpc> cpu_;
    Memory memory_;
    Crtc crtc_;
    GateArray gateArray_;
    Monitor monitor_;
    Ppi ppi_;
    Psg psg_;
    Keyboard keyboard_;
    Fdc fdc_;
    TapeDeck tape_;
    Asic asic_;
    std::unique_ptr<Xmem> xmem_;
    std::unique_ptr<Dandanator> dandanator_;
    std::string dandanatorFile_;
    std::string xmemFile_;
    std::unique_ptr<IdeDisc> ide_;
    std::unique_ptr<Gotek> gotek_;  // after fdc_, whose drive it holds
    std::unique_ptr<C4cpc> c4cpc_;
    void watchRead(uint16_t addr);
    void c4cpcRestart();
    bool plus_ = false;
    AudioMixer audio_;

    uint64_t clk_ = 0;
    uint64_t soundClk_ = 0;  // microsecond the sound generators have reached
    uint64_t videoClk_ = 0;  // start of the microsecond of video in progress
    uint64_t runUntil_ = 0;

    SsmHook ssmHook_;
    int ssmLow_ = -1;        // first half of a code, or -1
    uint16_t ssmNextPc_ = 0;  // where the second half must sit

    ExecHook execHook_;
    bool stopRun_ = false;
    bool breakInstructions_ = false;
    bool amx_ = false;
    bool amxArmed_ = true;    // the joystick's line has been left since the last step was given
    int amxX_ = 0, amxY_ = 0;  // steps the machine has still to find
    uint8_t amxButtons_ = 0;  // as bits of the joystick's line, set for down
    uint8_t amxPulse_ = 0;    // the direction bits of the step being given
    uint8_t keyboardLine(int line);
    PrinterHook printerHook_;
    PrinterPort* printer_ = nullptr;
    uint8_t printerLatch_ = 0;
    bool digiblaster_ = false;
    bool amDrum_ = false;
    uint8_t dac_ = 0x80;  // what the converters were last given; &80 is silence
    // The Multiface's notes: the pen and the CRTC register last selected.
    uint8_t multifacePen_ = 0;
    uint8_t multifaceCrtc_ = 0;
    bool turbo_ = false;
    unsigned turboLeft_ = 4;  // T-states the instruction in hand may still take
    bool plusPpi_ = false;
    bool tapeSound_ = false;
    bool discInterface_ = true;
    bool tapeHeard_ = false;  // the tape's level when it was last listened to
    bool breakInstructionHit_ = false;
    std::vector<uint8_t> watched_;  // one flag per address; empty when nothing is watched
    int watchedCount_ = 0;
    MemoryHook memoryHook_;
    IoHook ioHook_;
    std::vector<uint8_t> memoryWatch_;  // per address: bit 0 reads, bit 1 writes
    int memoryWatched_ = 0;             // addresses with a bit set
    void memoryAccess(uint16_t addr, uint8_t value, uint8_t previous, bool write);

    void advance(unsigned tstates)
    {
        if (turbo_) [[unlikely]] {
            // The instruction has had its microsecond: the rest is free.
            tstates = tstates < turboLeft_ ? tstates : turboLeft_;
            turboLeft_ -= tstates;
        }
        clk_ += tstates;
        runVideo(clk_);
    }

    // Brings the picture, the CRTC and the Gate Array up to a moment given
    // in T-states.
    void runVideo(uint64_t until)
    {
        while (videoClk_ + 4 <= until) {
            // The microsecond that has just ended is drawn last, so that it
            // shows everything the CPU did during it...
            gateArray_.render(crtc_, memory_.baseRam(), monitor_);
            videoClk_ += 4;
            // ...and the CRTC moves on at once: what the CPU reads during
            // the new microsecond (VSYNC through the PPI, say) is current,
            // and an interrupt the Gate Array raises there can be taken by
            // an instruction that finishes at that very moment. The
            // Shaker's video memory test (A1) pins the first down; the
            // interrupt itself comes a microsecond after the HSYNC has
            // ended (see GateArray::setInterruptDelay).
            crtc_.tick();
            gateArray_.sync(crtc_, monitor_);
        }
    }

    // The Z80 samples WAIT in the middle of a machine cycle and idles until
    // the Gate Array lets it through.
    void waitForGateArray() { advance((kReadyPhase - static_cast<unsigned>(clk_)) & 3); }

    uint8_t ioRead(uint16_t port);
    void ioWrite(uint16_t port, uint8_t value);  // every device but the CRTC
    void crtcWrite(uint16_t port, uint8_t value, bool early = false);
    void gateArrayWrite(uint8_t value, uint8_t portHigh);
    uint8_t portB();
    void ssmOpcode(uint8_t op);
    void updatePsgBus();
    void syncSound();
    void syncSoundTo(uint64_t now);  // a microsecond

    // The sync pulses of the picture being drawn, and of the one before.
    bool hsyncWatched_ = false, vsyncWatched_ = false;
    uint64_t hsyncSince_ = 0;  // the microsecond it rose
    uint64_t syncsFrame_ = 0;
    SyncMarks syncs_, finishedSyncs_;
    VsyncMark vsyncUnderWay_ = {};
    void watchSyncs();

    // The interrupts asked for, in the picture being drawn and the one before.
    bool raisedWanted_ = false;
    uint64_t raisedFrame_ = 0;
    std::vector<RaisedMark> raised_, finishedRaised_;
    void turnRaisedMarks();
    void noteInterruptRaised(InterruptSource source);
    void noteInterruptTaken(bool byGateArray);
};

}  // namespace tuxape

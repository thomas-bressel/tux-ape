#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include "core/disc.h"

namespace tuxape {

// What may stand in a drive's place of a 3" drive's mechanism (a Gotek):
// it says whether the drive is ready, how far its head goes, may show a
// track of its own in place of the disc's, and hears where the head goes
// and what is read from and written to that track of its own.
class DriveDevice {
public:
    virtual ~DriveDevice() = default;
    // Ready without a disc in it.
    virtual bool ready() const = 0;
    // The farthest track the head can be stepped to.
    virtual int lastCylinder() const = 0;
    // A track of its own under the head, or nullptr for the disc's.
    virtual DiscTrack* ownTrack(int cylinder, int side) = 0;
    // The head has been sent to `cylinder` (a seek or recalibration begun).
    virtual void headMoved(int cylinder) = 0;
    // A sector of its own track, about to be read: its data to be made.
    virtual void reading(DiscSector& sector) = 0;
    // And one just written.
    virtual void written(const DiscSector& sector) = 0;
};

// NEC uPD765A floppy disc controller with its drives.
//
// The discs turn in real time: a sector can only be read when it comes
// round, bytes arrive every 32 microseconds and are lost if the CPU does not
// collect them, and the head takes time to move. Copy protections and
// loaders that measure these things need it. "Fast" mode removes the waits.
//
// The 3" drives are Matsushita EME-150 A, as roudoudou measured them for
// ACE-DL, his emulator, and gave them to TuxAPE: the disc keeps its angle
// from one start of the motor to the next; Ready comes once the index hole
// has passed twice with the motor on and a disc in, 200 to 400 ms after
// the motor starts, so that a loader which does not wait for the motor
// gets "not ready"; it stays 85 to 305 ms after the motor stops. A drive
// with a device in its place (a Gotek) has no motor to wait for.
//
// All times are in microseconds of emulated time.
class Fdc {
public:
    static constexpr int kDrives = 4;

    struct Drive {
        std::unique_ptr<Disc> disc;
        int cylinder = 0;  // where the head physically is
        // Read side 0 when asked for side 1 of a track that has none, as a
        // single-headed drive would.
        bool singleSidedRead = false;
        int nextSector = 0;  // rotation stand-in for fast mode
        // Something in place of the 3" mechanism, or nullptr; not owned.
        DriveDevice* device = nullptr;
    };

    Fdc() { reset(); }
    void reset();

    void setFast(bool fast) { fast_ = fast; }
    bool fast() const { return fast_; }
    // The CPC wires only one of the two unit-select lines, so units 2 and 3
    // are drives A and B again unless four drives are enabled.
    void setFourDrives(bool enabled) { fourDrives_ = enabled; }

    // Bus side.
    void writeMotor(uint8_t value, uint64_t now);
    uint8_t readStatus(uint64_t now);
    uint8_t readData(uint64_t now);
    void writeData(uint8_t value, uint64_t now);

    // Discs put in or taken out since the last look: a 3" drive is ready
    // two index holes after a disc goes in. Called by the machine before
    // each stretch of running, which is when the windows change the discs.
    void noticeDiscs(uint64_t now);

    Drive& drive(int n) { return drives_[n & 3]; }
    const Drive& drive(int n) const { return drives_[n & 3]; }
    bool motor() const { return motor_; }
    // The time between two steps of a head, as SPECIFY set it.
    int stepMicroseconds() const { return static_cast<int>(stepTime()); }
    // Drive whose activity light is on, or -1.
    int activeDrive() const { return motor_ ? physicalDrive(unit_) : -1; }

    // ---- For snapshots (TuxAPE's "TXFD" chunk) ----

    // All the controller holds and the heads' places, not the discs: what
    // SPECIFY set, the track it thinks each head is on, the command in
    // progress, the disc's angle. Times are kept from `now`, so that the
    // state comes back on a machine whose clock is elsewhere.
    std::vector<uint8_t> saveState(uint64_t now) const;
    // False, the controller untouched, if `data` is not such a state.
    bool restoreState(const uint8_t* data, size_t size, uint64_t now);
    // For a snapshot without that state: the controller as AMSDOS leaves it
    // (SPECIFY 03 A1 03 on a CPC, 03 AF 03 on a Plus), each of its tracks
    // where the head is. Without it, the step rate would be 32 ms and the
    // tracks 0, and AMSDOS's seeks would fail until a reset.
    void assumeAmsdos(bool plus);

    // ---- For the debugger (the Disc Controller window) ----

    // What the controller is doing, as a read of its main status register
    // at `now` would find it. Reading it changes nothing.
    struct View {
        uint8_t status = 0x80;  // the main status register
        enum class Phase : uint8_t { Command, Execution, Result } phase = Phase::Command;
        // During the execution phase, what it waits for.
        enum class Stage : uint8_t { None, Search, Transfer, ReadId, FormatIndex, FormatIds, Finish } stage = Stage::None;
        bool reading = false;   // the CPU takes the bytes (else gives them)
        uint8_t command[9] = {};
        int commandLength = 0, commandCount = 0;  // bytes due, bytes given so far
        uint8_t result[7] = {};
        int resultLength = 0, resultCount = 0;    // bytes ready, bytes taken so far
        int unit = 0, head = 0;
        uint8_t c = 0, h = 0, r = 0, n = 0;       // the sector in hand
        uint8_t st0 = 0, st1 = 0, st2 = 0;        // as the command in progress has them
        bool specified = false;
        uint8_t specify[2] = {};                  // SRT/HUT, HLT/ND as last given
        bool haveSt3 = false;
        uint8_t st3 = 0;                          // from the last Sense Drive
        int transferred = 0, transferLength = 0;  // data bytes of the sector in hand
        int64_t byteAge = -1;      // µs the byte waiting has waited; lost at 32
        int64_t untilEvent = -1;   // µs until what the execution waits for
        bool motor = false;
        uint64_t motorOnFor = 0;   // µs since the motor started
        int position = -1;         // byte of the track under the heads (0: the index hole)
        bool fast = false, fourDrives = false;
        struct Unit {
            uint8_t presentCylinder = 0;  // the controller's idea of the track
            bool seeking = false;
            int64_t seekLeft = 0;         // µs
            bool interruptPending = false;
            uint8_t interruptStatus = 0;  // ST0 a Sense Interrupt would give
        } units[kDrives];
        struct DriveState {
            bool disc = false, writeProtected = false;
            int cylinder = 0;             // where the head physically is
            int cylinders = 0, sides = 0;
            int sectors = 0;              // on the track under head 0
            int sectorUnder = -1;         // which of them the head is over, or -1
        } drives[kDrives];
    };
    View view(uint64_t now) const;

    // The last commands, oldest first: when each was given and answered,
    // its bytes, its result and the data bytes it moved.
    struct LoggedCommand {
        uint64_t start = 0, end = 0;  // µs: the last command byte; the result ready
        uint8_t command[9] = {};
        uint8_t length = 0;
        uint8_t result[7] = {};
        uint8_t resultLength = 0;     // 0 for those with no result phase
        uint32_t bytes = 0;
        bool finished = false;
    };
    static constexpr int kLogSize = 64;
    std::vector<LoggedCommand> log() const;
    uint64_t commandsGiven() const { return logCount_; }

private:
    enum class Phase : uint8_t { Command, Execute, Result };
    enum class Exec : uint8_t {
        None,
        Search,      // waiting for the wanted sector to come round
        Transfer,    // exchanging a sector's bytes with the CPU
        ReadId,      // waiting for the next ID field
        FormatWait,  // waiting for the index hole
        FormatIds,   // receiving the sector IDs to write
        Finish,      // waiting before the result is reported
    };
    enum class Op : uint8_t { None, Read, Write, Scan, ReadTrack };

    Drive drives_[kDrives];
    bool fast_ = false;
    bool fourDrives_ = false;
    bool motor_ = false;
    uint64_t motorOnTime_ = 0;
    uint8_t stepRate_ = 0;

    Phase phase_ = Phase::Command;
    Exec exec_ = Exec::None;
    Op op_ = Op::None;
    uint8_t command_[9] = {};
    int commandLength_ = 0;
    int commandCount_ = 0;
    uint8_t result_[7] = {};
    int resultLength_ = 0;
    int resultCount_ = 0;

    // The command being executed.
    int unit_ = 0;
    int head_ = 0;
    uint8_t c_ = 0, h_ = 0, r_ = 0, n_ = 0;
    uint8_t st0_ = 0, st1_ = 0, st2_ = 0;
    bool stopAfterSector_ = false;
    // What the debugger sees besides.
    bool specified_ = false;
    uint8_t specify_[2] = {};
    bool haveSt3_ = false;
    uint8_t lastSt3_ = 0;
    std::array<LoggedCommand, kLogSize> log_ = {};
    uint64_t logCount_ = 0;
    uint64_t now_ = 0;        // the time of what is being done
    uint32_t execBytes_ = 0;  // data bytes of the command in progress
    void endLog(int resultLength);
    int sectorIndex_ = 0;
    int sectorsLeft_ = 0;  // read track, format

    uint64_t eventTime_ = 0;
    std::vector<uint8_t> buffer_;
    size_t bufferPos_ = 0;
    bool byteReady_ = false;
    uint64_t byteTime_ = 0;  // when the current byte became (or becomes) available

    // Seeks run in the background, one per unit.
    uint8_t presentCylinder_[kDrives] = {};
    bool seeking_[kDrives] = {};
    uint64_t seekDone_[kDrives] = {};
    bool interruptPending_[kDrives] = {};
    uint8_t interruptStatus_[kDrives] = {};

    int physicalDrive(int unit) const { return fourDrives_ ? unit : unit & 1; }
    Drive& currentDrive() { return drives_[physicalDrive(unit_)]; }
    bool ready(int unit) const;
    // The disc's angle (µs into a revolution, 0 the index hole) at `now`.
    uint64_t angleAt(uint64_t now) const;
    // When the index hole passes for the second time after `from`.
    uint64_t secondIndexAfter(uint64_t from) const;
    uint64_t rotationStart_ = 0;  // since when the disc turns at its speed
    uint64_t startAngle_ = 0;     // its angle then
    uint64_t motorOffTime_ = 0;
    // A 3" drive's Ready: from when it is on with the motor, and until when
    // it holds after the motor stopped.
    uint64_t readyFrom_[kDrives] = {};
    uint64_t readyUntil_[kDrives] = {};
    const Disc* discSeen_[kDrives] = {};
    bool writeProtected(const Drive& drive) const;
    DiscTrack* currentTrack();
    // The track under the head is the drive's device's own.
    bool deviceTrack();
    // Sector the command in progress is working on, or nullptr if the disc
    // was taken out from under it.
    DiscSector* currentSector();
    void notReady(uint64_t now);
    uint64_t delayTo(int position, uint64_t now) const;
    uint64_t stepTime() const;

    void update(uint64_t now);
    void startCommand(uint64_t now);
    void startSeek(int unit, int target, bool recalibrate, uint64_t now);
    void startReadWrite(uint64_t now);
    void searchSector(uint64_t now);
    void startTransfer(uint64_t now);
    void sectorDone(uint64_t now);
    uint8_t takeByte(uint64_t now);
    void giveByte(uint8_t value, uint64_t now);
    void startReadId(uint64_t now);
    void startFormat(uint64_t now);
    void finishFormat(uint64_t now);
    void finish(uint64_t now, uint64_t delay);
    void enterResult();
    void setResult(int length);
    void idle();
    int transferLength() const;
};

}  // namespace tuxape

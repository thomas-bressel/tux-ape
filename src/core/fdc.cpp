#include "core/fdc.h"

#include <algorithm>
#include <cstdlib>

namespace tuxape {

namespace {

// At 250 kbit/s a byte takes 32 microseconds and a revolution 200 ms.
constexpr uint64_t kByteTime = 32;
constexpr uint64_t kRevolution = DiscTrack::kLength * kByteTime;
constexpr int kLastCylinder = Disc::kMaxCylinders - 1;
constexpr int kRecalibrateSteps = 77;
// The Matsushita EME-150 A, as roudoudou's ACE-DL has it: the
// motor takes 0.03 rpm a microsecond up to its speed, some 10 ms, in which
// the disc turns as much as in 5 ms at speed; stopped, it slows down to
// nothing in 65 ms, turning as much as in 33. Once the motor is off, Ready
// holds 85 ms and up to 220 ms more, as far as the disc has turned since
// the index hole.
constexpr uint64_t kSpinUp = 4950;
constexpr uint64_t kSlowDown = 32768;
constexpr uint64_t kReadyHold = 85000;
constexpr uint64_t kReadyHoldPerTurn = 220000;
constexpr uint64_t kNever = ~0ULL;

// Times are kept modulo 2^64: one restored from a snapshot may lie before
// the machine's 0. Compared by their difference, kNever never comes.
bool reached(uint64_t now, uint64_t time)
{
    return time != kNever && static_cast<int64_t>(now - time) >= 0;
}

enum : uint8_t {
    St0Abnormal = 0x40,
    St0Invalid = 0x80,
    St0SeekEnd = 0x20,
    St0EquipmentCheck = 0x10,
    St0NotReady = 0x08,
};
enum : uint8_t {
    St1EndOfCylinder = 0x80,
    St1DataError = 0x20,
    St1Overrun = 0x10,
    St1NoData = 0x04,
    St1NotWritable = 0x02,
    St1MissingAddressMark = 0x01,
};
enum : uint8_t {
    St2ControlMark = 0x40,
    St2DataError = 0x20,
    St2WrongCylinder = 0x10,
    St2ScanEqual = 0x08,
    St2ScanNotSatisfied = 0x04,
    St2BadCylinder = 0x02,
    St2MissingDataMark = 0x01,
};

enum : uint8_t {
    CmdReadTrack = 0x02,
    CmdSpecify = 0x03,
    CmdSenseDrive = 0x04,
    CmdWriteData = 0x05,
    CmdReadData = 0x06,
    CmdRecalibrate = 0x07,
    CmdSenseInterrupt = 0x08,
    CmdWriteDeleted = 0x09,
    CmdReadId = 0x0A,
    CmdReadDeleted = 0x0C,
    CmdFormat = 0x0D,
    CmdSeek = 0x0F,
    CmdScanEqual = 0x11,
    CmdScanLowOrEqual = 0x19,
    CmdScanHighOrEqual = 0x1D,
};

int commandLength(uint8_t first)
{
    switch (first & 0x1F) {
    case CmdReadTrack: case CmdWriteData: case CmdReadData: case CmdWriteDeleted: case CmdReadDeleted:
    case CmdScanEqual: case CmdScanLowOrEqual: case CmdScanHighOrEqual:
        return 9;
    case CmdFormat: return 6;
    case CmdSpecify: case CmdSeek: return 3;
    case CmdSenseDrive: case CmdRecalibrate: case CmdReadId: return 2;
    default: return 1;
    }
}

}  // namespace

void Fdc::reset()
{
    specified_ = haveSt3_ = false;
    logCount_ = 0;
    motor_ = false;
    stepRate_ = 0;
    phase_ = Phase::Command;
    exec_ = Exec::None;
    commandCount_ = 0;
    resultCount_ = resultLength_ = 0;
    byteReady_ = false;
    unit_ = head_ = 0;
    for (int u = 0; u < kDrives; ++u) {
        seeking_[u] = false;
        interruptPending_[u] = false;
        presentCylinder_[u] = 0;
        readyFrom_[u] = kNever;
        readyUntil_[u] = 0;
        discSeen_[u] = nullptr;
    }
}

bool Fdc::ready(int unit) const
{
    const int d = physicalDrive(unit);
    const Drive& drive = drives_[d];
    // A Gotek has no motor: an image in, it is ready.
    if (drive.device)
        return drive.disc != nullptr || drive.device->ready();
    if (!drive.disc)
        return false;
    if (fast_)
        return motor_;
    if (motor_)
        return reached(now_, readyFrom_[d]);
    return !reached(now_, readyUntil_[d]);
}

uint64_t Fdc::angleAt(uint64_t now) const
{
    // Off, the disc turns on a little, then stands.
    const uint64_t stop = motorOffTime_ + (fast_ ? 0 : kSlowDown);
    const uint64_t at = motor_ || !reached(now, stop) ? now : stop;
    const int64_t turned = static_cast<int64_t>(at - rotationStart_);
    return (startAngle_ + (turned > 0 ? static_cast<uint64_t>(turned) : 0)) % kRevolution;
}

uint64_t Fdc::secondIndexAfter(uint64_t from) const
{
    const uint64_t base = reached(from, rotationStart_) ? from : rotationStart_;
    const uint64_t angle = angleAt(base);
    return base + (angle == 0 ? 0 : kRevolution - angle) + kRevolution;
}

void Fdc::noticeDiscs(uint64_t now)
{
    for (int d = 0; d < kDrives; ++d) {
        const Disc* disc = drives_[d].disc.get();
        if (disc == discSeen_[d])
            continue;
        discSeen_[d] = disc;
        // Taken out: Ready goes. Put in: it comes after two index holes.
        readyFrom_[d] = disc && motor_ ? secondIndexAfter(now) : kNever;
        readyUntil_[d] = now;
    }
}

bool Fdc::writeProtected(const Drive& drive) const
{
    if (drive.device && drive.device->ownTrack(drive.cylinder, head_))
        return false;
    return !drive.disc || drive.disc->writeProtected;
}

bool Fdc::deviceTrack()
{
    Drive& drive = currentDrive();
    return drive.device && drive.device->ownTrack(drive.cylinder, head_);
}

DiscTrack* Fdc::currentTrack()
{
    Drive& drive = currentDrive();
    if (drive.device)
        if (DiscTrack* own = drive.device->ownTrack(drive.cylinder, head_))
            return own;
    if (!drive.disc)
        return nullptr;
    DiscTrack* track = drive.disc->track(drive.cylinder, head_);
    if ((!track || !track->formatted()) && head_ == 1 && drive.singleSidedRead)
        track = drive.disc->track(drive.cylinder, 0);
    return track;
}

DiscSector* Fdc::currentSector()
{
    DiscTrack* track = ready(unit_) ? currentTrack() : nullptr;
    if (!track || sectorIndex_ < 0 || sectorIndex_ >= static_cast<int>(track->sectors.size()))
        return nullptr;
    return &track->sectors[static_cast<size_t>(sectorIndex_)];
}

void Fdc::notReady(uint64_t now)
{
    st0_ |= St0NotReady;
    finish(now, 0);
}

// Time until a position on the track next passes under the head.
uint64_t Fdc::delayTo(int position, uint64_t now) const
{
    const uint64_t angle = angleAt(now);
    const uint64_t target = static_cast<uint64_t>(position) * kByteTime;
    return target > angle ? target - angle : target + kRevolution - angle;
}

uint64_t Fdc::stepTime() const
{
    // The step rate is programmed in units that are 2 ms with the CPC's
    // 4 MHz controller clock.
    return fast_ ? 400 : static_cast<uint64_t>(16 - stepRate_) * 2000;
}

void Fdc::writeMotor(uint8_t value, uint64_t now)
{
    const bool on = value & 1;
    now_ = now;
    noticeDiscs(now);
    if (on && !motor_) {
        // The disc starts from where it stopped, slowly at first.
        startAngle_ = angleAt(now);
        rotationStart_ = now + (fast_ ? 0 : kSpinUp);
        motorOnTime_ = now;
        for (int d = 0; d < kDrives; ++d) {
            // Still ready from before it stopped, it stays so.
            if (readyFrom_[d] != kNever && !reached(now, readyUntil_[d]))
                readyFrom_[d] = now;
            else
                readyFrom_[d] = kNever;
        }
        motor_ = true;
        for (int d = 0; d < kDrives; ++d)
            if (readyFrom_[d] == kNever && drives_[d].disc)
                readyFrom_[d] = secondIndexAfter(now);
    } else if (!on && motor_) {
        const uint64_t angle = angleAt(now);
        for (int d = 0; d < kDrives; ++d) {
            const bool wasReady = drives_[d].disc && reached(now, readyFrom_[d]);
            readyUntil_[d] = wasReady ? now + kReadyHold + kReadyHoldPerTurn * angle / kRevolution : now;
            if (!wasReady)
                readyFrom_[d] = kNever;
        }
        motorOffTime_ = now;
        motor_ = false;
    }
}

uint8_t Fdc::readStatus(uint64_t now)
{
    update(now);
    uint8_t status = 0;
    for (int u = 0; u < kDrives; ++u)
        if (seeking_[u])
            status |= static_cast<uint8_t>(1 << u);
    switch (phase_) {
    case Phase::Command:
        status |= 0x80;
        if (commandCount_ > 0)
            status |= 0x10;
        break;
    case Phase::Execute:
        // Busy, and "execution mode" for the commands that move data.
        status |= 0x10;
        if (exec_ != Exec::ReadId)
            status |= 0x20;
        if (op_ == Op::Read || op_ == Op::ReadTrack)
            status |= 0x40;
        if (byteReady_)
            status |= 0x80;
        break;
    case Phase::Result:
        status |= 0xD0;
        break;
    }
    return status;
}

uint8_t Fdc::readData(uint64_t now)
{
    update(now);
    if (phase_ == Phase::Result) {
        const uint8_t value = result_[resultCount_++];
        if (resultCount_ == resultLength_)
            idle();
        return value;
    }
    if (phase_ == Phase::Execute && exec_ == Exec::Transfer && byteReady_
        && (op_ == Op::Read || op_ == Op::ReadTrack))
        return takeByte(now);
    return 0xFF;
}

void Fdc::writeData(uint8_t value, uint64_t now)
{
    update(now);
    switch (phase_) {
    case Phase::Command:
        if (commandCount_ == 0)
            commandLength_ = commandLength(value);
        command_[commandCount_++] = value;
        if (commandCount_ == commandLength_)
            startCommand(now);
        break;
    case Phase::Execute:
        if (!byteReady_)
            break;
        if (exec_ == Exec::Transfer && (op_ == Op::Write || op_ == Op::Scan)) {
            giveByte(value, now);
        } else if (exec_ == Exec::FormatIds) {
            ++execBytes_;
            buffer_.push_back(value);
            if (buffer_.size() == static_cast<size_t>(sectorsLeft_) * 4)
                finishFormat(now);
        }
        break;
    case Phase::Result:
        break;
    }
}

void Fdc::update(uint64_t now)
{
    now_ = now;
    noticeDiscs(now);
    for (int u = 0; u < kDrives; ++u) {
        if (seeking_[u] && now >= seekDone_[u]) {
            seeking_[u] = false;
            interruptPending_[u] = true;
        }
    }

    // One event can lead straight to the next, hence the loop.
    for (;;) {
        switch (exec_) {
        case Exec::Search:
            if (now < eventTime_)
                return;
            startTransfer(eventTime_);
            continue;
        case Exec::Transfer:
            if (!byteReady_ && now >= byteTime_)
                byteReady_ = true;
            // A byte not collected before the next one arrives is lost.
            if (byteReady_ && !fast_ && now >= byteTime_ + kByteTime) {
                st1_ |= St1Overrun;
                finish(now, 0);
            }
            return;
        case Exec::ReadId: {
            if (now < eventTime_)
                return;
            now_ = eventTime_;
            const DiscSector* sector = currentSector();
            if (!sector) {
                notReady(now);
                return;
            }
            c_ = sector->c;
            h_ = sector->h;
            r_ = sector->r;
            n_ = sector->n;
            enterResult();
            return;
        }
        case Exec::FormatWait:
            if (now < eventTime_)
                return;
            exec_ = Exec::FormatIds;
            byteReady_ = true;
            byteTime_ = eventTime_;
            return;
        case Exec::Finish:
            if (now < eventTime_)
                return;
            now_ = eventTime_;
            enterResult();
            return;
        default:
            return;
        }
    }
}

void Fdc::startCommand(uint64_t now)
{
    const uint8_t code = command_[0] & 0x1F;
    now_ = now;
    execBytes_ = 0;
    LoggedCommand& logged = log_[logCount_++ % kLogSize];
    logged = {};
    logged.start = now;
    logged.length = static_cast<uint8_t>(commandLength_);
    std::copy_n(command_, commandLength_, logged.command);
    st0_ = st1_ = st2_ = 0;
    stopAfterSector_ = false;
    op_ = Op::None;
    if (commandLength_ > 1 && code != CmdSpecify) {
        unit_ = command_[1] & 3;
        head_ = (command_[1] >> 2) & 1;
    }

    switch (code) {
    case CmdSpecify:
        stepRate_ = command_[1] >> 4;
        specify_[0] = command_[1];
        specify_[1] = command_[2];
        specified_ = true;
        idle();
        break;

    case CmdSenseDrive: {
        const Drive& drive = currentDrive();
        uint8_t st3 = static_cast<uint8_t>(unit_ | head_ << 2);
        if (drive.cylinder == 0)
            st3 |= 0x10;
        if (ready(unit_))
            st3 |= 0x20;
        // A Matsushita drive's two-sided line copies the write protect:
        // #48 without a disc, as roudoudou measured it.
        if (writeProtected(drive))
            st3 |= drive.device ? 0x40 : 0x48;
        result_[0] = st3;
        lastSt3_ = st3;
        haveSt3_ = true;
        setResult(1);
        break;
    }

    case CmdRecalibrate:
        startSeek(unit_, 0, true, now);
        idle();
        break;
    case CmdSeek:
        startSeek(unit_, command_[2], false, now);
        idle();
        break;

    case CmdSenseInterrupt:
        for (int u = 0; u < kDrives; ++u) {
            if (interruptPending_[u]) {
                interruptPending_[u] = false;
                result_[0] = interruptStatus_[u];
                result_[1] = presentCylinder_[u];
                setResult(2);
                return;
            }
        }
        result_[0] = St0Invalid;
        setResult(1);
        break;

    case CmdReadId:
        startReadId(now);
        break;

    case CmdReadData: case CmdReadDeleted:
        op_ = Op::Read;
        startReadWrite(now);
        break;
    case CmdWriteData: case CmdWriteDeleted:
        op_ = Op::Write;
        startReadWrite(now);
        break;
    case CmdReadTrack:
        op_ = Op::ReadTrack;
        startReadWrite(now);
        break;
    case CmdScanEqual: case CmdScanLowOrEqual: case CmdScanHighOrEqual:
        op_ = Op::Scan;
        startReadWrite(now);
        break;

    case CmdFormat:
        startFormat(now);
        break;

    default:
        result_[0] = St0Invalid;
        setResult(1);
        break;
    }
}

void Fdc::startSeek(int unit, int target, bool recalibrate, uint64_t now)
{
    Drive& drive = drives_[physicalDrive(unit)];
    uint8_t status = static_cast<uint8_t>(St0SeekEnd | unit);
    int steps = 0;

    if (!ready(unit)) {
        status |= St0Abnormal | St0NotReady;
    } else if (recalibrate) {
        // Step out until the track 0 sensor trips, but no more than 77 times.
        steps = std::min(drive.cylinder, kRecalibrateSteps);
        drive.cylinder -= steps;
        if (drive.cylinder != 0)
            status |= St0Abnormal | St0EquipmentCheck;
        presentCylinder_[unit] = 0;
    } else {
        // The controller steps by the difference with where it believes
        // the head is, which need not be where the head really is.
        const int delta = target - presentCylinder_[unit];
        steps = std::abs(delta);
        drive.cylinder = std::clamp(drive.cylinder + delta, 0, drive.device ? drive.device->lastCylinder() : kLastCylinder);
        presentCylinder_[unit] = static_cast<uint8_t>(target);
    }
    if (drive.device)
        drive.device->headMoved(drive.cylinder);

    seeking_[unit] = true;
    seekDone_[unit] = now + static_cast<uint64_t>(steps) * stepTime();
    interruptPending_[unit] = false;
    interruptStatus_[unit] = status;
}

void Fdc::startReadWrite(uint64_t now)
{
    phase_ = Phase::Execute;
    c_ = command_[2];
    h_ = command_[3];
    r_ = command_[4];
    n_ = command_[5];

    if (!ready(unit_)) {
        notReady(now);
        return;
    }
    if (op_ == Op::Write && writeProtected(currentDrive())) {
        st1_ |= St1NotWritable;
        finish(now, 0);
        return;
    }
    sectorIndex_ = 0;
    sectorsLeft_ = command_[6];
    searchSector(now);
}

void Fdc::searchSector(uint64_t now)
{
    Drive& drive = currentDrive();
    DiscTrack* track = currentTrack();
    if (!track || !track->formatted()) {
        // Nothing to find; the controller gives up after two index holes.
        st1_ |= St1MissingAddressMark;
        finish(now, fast_ ? 0 : delayTo(0, now) + kRevolution);
        return;
    }
    const int count = static_cast<int>(track->sectors.size());

    if (op_ == Op::ReadTrack) {
        // Sectors are taken as they come after the index hole, whatever
        // their IDs say.
        if (sectorIndex_ >= count) {
            st1_ |= St1EndOfCylinder;
            finish(now, 0);
            return;
        }
        const int position = track->dataPosition[static_cast<size_t>(sectorIndex_)];
        exec_ = Exec::Search;
        if (fast_)
            eventTime_ = now;
        else if (sectorIndex_ == 0)
            eventTime_ = now + delayTo(0, now) + static_cast<uint64_t>(position) * kByteTime;
        else
            eventTime_ = now + delayTo(position, now);
        return;
    }

    // Start with the sector whose ID comes round first.
    int first = 0;
    if (fast_) {
        first = drive.nextSector % count;
    } else {
        uint64_t soonest = UINT64_MAX;
        for (int i = 0; i < count; ++i) {
            const uint64_t delay = delayTo(track->idPosition[static_cast<size_t>(i)], now);
            if (delay < soonest) {
                soonest = delay;
                first = i;
            }
        }
    }

    for (int i = 0; i < count; ++i) {
        const int index = (first + i) % count;
        const DiscSector& sector = track->sectors[static_cast<size_t>(index)];
        // A CRC error flagged without the "in data" bit is in the ID field:
        // the controller cannot recognise that sector at all.
        const bool idError = (sector.st1 & St1DataError) && !(sector.st2 & St2DataError);
        if (sector.c == c_ && sector.h == h_ && sector.r == r_ && sector.n == n_ && !idError) {
            sectorIndex_ = index;
            drive.nextSector = index + 1;
            exec_ = Exec::Search;
            const size_t at = static_cast<size_t>(index);
            eventTime_ = fast_ ? now
                               : now + delayTo(track->idPosition[at], now)
                                     + static_cast<uint64_t>(track->dataPosition[at] - track->idPosition[at])
                                           * kByteTime;
            return;
        }
        if (sector.r == r_ && sector.c != c_) {
            st2_ |= St2WrongCylinder;
            if (sector.c == 0xFF)
                st2_ |= St2BadCylinder;
        }
    }

    st1_ |= St1NoData;
    finish(now, fast_ ? 0 : delayTo(0, now) + kRevolution);
}

int Fdc::transferLength() const
{
    // With N = 0 the length comes from the DTL byte, up to the 128 bytes
    // such a sector holds.
    if (n_ == 0)
        return std::clamp<int>(command_[8], 1, 128);
    return 128 << std::min<int>(n_, 8);
}

void Fdc::startTransfer(uint64_t now)
{
    DiscSector* found = currentSector();
    if (!found) {
        notReady(now);
        return;
    }
    DiscSector& sector = *found;

    if (op_ == Op::Read) {
        // Read Data meeting a deleted sector, or Read Deleted Data meeting
        // a normal one: skip it if asked to, otherwise read it, flag it,
        // and stop there.
        const bool wantDeleted = (command_[0] & 0x1F) == CmdReadDeleted;
        if (sector.deleted() != wantDeleted) {
            if (command_[0] & 0x20) {
                if (r_ == command_[6]) {
                    st1_ |= St1EndOfCylinder;
                    finish(now, 0);
                } else {
                    ++r_;
                    searchSector(now);
                }
                return;
            }
            st2_ |= St2ControlMark;
            stopAfterSector_ = true;
        }
    }

    buffer_.assign(static_cast<size_t>(transferLength()), 0);
    if ((op_ == Op::Read || op_ == Op::ReadTrack || op_ == Op::Scan) && deviceTrack())
        currentDrive().device->reading(sector);
    if (op_ == Op::Read || op_ == Op::ReadTrack) {
        // Asking for more than was recorded reads on into whatever follows;
        // here, the same bytes again.
        const int size = sector.copySize();
        if (size > 0) {
            const uint8_t* copy = &sector.data[static_cast<size_t>(sector.nextCopy % sector.copies()) * size];
            for (size_t i = 0; i < buffer_.size(); ++i)
                buffer_[i] = copy[i % static_cast<size_t>(size)];
        }
        sector.nextCopy = (sector.nextCopy + 1) % sector.copies();
    }
    bufferPos_ = 0;
    byteReady_ = true;
    byteTime_ = now;
    exec_ = Exec::Transfer;
}

uint8_t Fdc::takeByte(uint64_t now)
{
    ++execBytes_;
    const uint8_t value = buffer_[bufferPos_++];
    byteReady_ = false;
    byteTime_ = fast_ ? now : byteTime_ + kByteTime;
    if (bufferPos_ == buffer_.size())
        sectorDone(now);
    else if (now >= byteTime_)
        byteReady_ = true;
    return value;
}

void Fdc::giveByte(uint8_t value, uint64_t now)
{
    ++execBytes_;
    buffer_[bufferPos_++] = value;
    byteReady_ = false;
    byteTime_ = fast_ ? now : byteTime_ + kByteTime;
    if (bufferPos_ == buffer_.size())
        sectorDone(now);
    else if (now >= byteTime_)
        byteReady_ = true;
}

void Fdc::sectorDone(uint64_t now)
{
    byteReady_ = false;
    DiscSector* found = currentSector();
    if (!found) {
        notReady(now);
        return;
    }
    Drive& drive = currentDrive();
    DiscTrack* track = currentTrack();
    DiscSector& sector = *found;

    switch (op_) {
    case Op::None:
        break;
    case Op::Read:
    case Op::ReadTrack:
        // A CRC error only shows once the whole sector has been read.
        if (sector.st1 & St1DataError) {
            st1_ |= St1DataError;
            st2_ |= sector.st2 & St2DataError;
        }
        if (op_ == Op::ReadTrack && sector.r != r_)
            st1_ |= St1NoData;
        break;

    case Op::Write: {
        const size_t before = sector.data.size();
        sector.data = buffer_;
        if (sector.data.size() < static_cast<size_t>(sector.nominalSize()))
            sector.data.resize(static_cast<size_t>(sector.nominalSize()), track->filler);
        sector.st1 &= ~St1DataError;
        sector.st2 &= ~(St2DataError | St2ControlMark);
        if ((command_[0] & 0x1F) == CmdWriteDeleted)
            sector.st2 |= St2ControlMark;
        sector.nextCopy = 0;
        if (sector.data.size() != before)
            track->updateLayout();
        if (deviceTrack())
            drive.device->written(sector);
        else if (drive.disc)
            drive.disc->modified = true;
        break;
    }

    case Op::Scan: {
        // Compare what the CPU sent with the sector; FF from the CPU
        // matches anything.
        const uint8_t code = command_[0] & 0x1F;
        bool equal = true, satisfied = true;
        const size_t size = std::min(buffer_.size(), sector.data.size());
        for (size_t i = 0; i < size && satisfied; ++i) {
            const uint8_t cpu = buffer_[i], disc = sector.data[i];
            if (cpu == 0xFF || cpu == disc)
                continue;
            equal = false;
            satisfied = code == CmdScanLowOrEqual ? disc < cpu : code == CmdScanHighOrEqual ? disc > cpu : false;
        }
        if (satisfied) {
            if (equal)
                st2_ |= St2ScanEqual;
            finish(now, 0);
            return;
        }
        // Not this one: step on by the amount given in place of DTL.
        const int next = r_ + std::max<int>(command_[8], 1);
        if (next > command_[6]) {
            st2_ |= St2ScanNotSatisfied;
            finish(now, 0);
            return;
        }
        r_ = static_cast<uint8_t>(next);
        searchSector(now);
        return;
    }
    }

    if (st1_ & St1DataError) {
        finish(now, 0);
        return;
    }
    if (op_ == Op::ReadTrack) {
        if (--sectorsLeft_ <= 0) {
            finish(now, 0);
            return;
        }
        ++sectorIndex_;
        searchSector(now);
        return;
    }
    // The CPC never signals "terminal count", so a transfer that reaches
    // its last sector always ends with End of Cylinder; software expects it.
    if (stopAfterSector_ || r_ == command_[6]) {
        st1_ |= St1EndOfCylinder;
        finish(now, 0);
        return;
    }
    ++r_;
    searchSector(now);
}

void Fdc::startReadId(uint64_t now)
{
    phase_ = Phase::Execute;
    if (!ready(unit_)) {
        notReady(now);
        return;
    }
    Drive& drive = currentDrive();
    DiscTrack* track = currentTrack();
    if (!track || !track->formatted()) {
        st1_ |= St1MissingAddressMark;
        finish(now, fast_ ? 0 : delayTo(0, now) + kRevolution);
        return;
    }
    const int count = static_cast<int>(track->sectors.size());
    uint64_t delay = 0;
    if (fast_) {
        sectorIndex_ = drive.nextSector % count;
    } else {
        delay = UINT64_MAX;
        for (int i = 0; i < count; ++i) {
            const uint64_t d = delayTo(track->idPosition[static_cast<size_t>(i)], now);
            if (d < delay) {
                delay = d;
                sectorIndex_ = i;
            }
        }
    }
    drive.nextSector = sectorIndex_ + 1;
    exec_ = Exec::ReadId;
    eventTime_ = now + delay;
}

void Fdc::startFormat(uint64_t now)
{
    phase_ = Phase::Execute;
    op_ = Op::Write;
    n_ = command_[2];
    sectorsLeft_ = command_[3];
    c_ = h_ = r_ = 0;
    buffer_.clear();

    if (!ready(unit_)) {
        notReady(now);
        return;
    }
    if (writeProtected(currentDrive())) {
        st1_ |= St1NotWritable;
        finish(now, 0);
        return;
    }
    if (sectorsLeft_ == 0) {
        finishFormat(now);
        return;
    }
    // Writing starts at the index hole.
    exec_ = Exec::FormatWait;
    eventTime_ = fast_ ? now : now + delayTo(0, now);
}

void Fdc::finishFormat(uint64_t now)
{
    Drive& drive = currentDrive();
    if (!ready(unit_)) {
        notReady(now);
        return;
    }
    // A device's own track is not formatted; a disc may not be there.
    if (!deviceTrack() && drive.disc)
        drive.disc->formatTrack(drive.cylinder, head_, buffer_, command_[4], command_[5]);
    if (buffer_.size() >= 4) {
        c_ = buffer_[buffer_.size() - 4];
        h_ = buffer_[buffer_.size() - 3];
        r_ = buffer_[buffer_.size() - 2];
    }
    // The track is complete when the index hole comes round again.
    finish(now, fast_ ? 0 : delayTo(0, now));
}

void Fdc::finish(uint64_t now, uint64_t delay)
{
    byteReady_ = false;
    now_ = now;
    if (delay == 0) {
        enterResult();
        return;
    }
    exec_ = Exec::Finish;
    eventTime_ = now + delay;
}

void Fdc::enterResult()
{
    uint8_t st0 = st0_;
    const bool failed = st0 || st1_
                        || (st2_ & (St2DataError | St2WrongCylinder | St2BadCylinder | St2MissingDataMark
                                    | St2ScanNotSatisfied));
    if (failed)
        st0 |= St0Abnormal;
    result_[0] = static_cast<uint8_t>(st0 | head_ << 2 | unit_);
    result_[1] = st1_;
    result_[2] = st2_;
    result_[3] = c_;
    result_[4] = h_;
    result_[5] = r_;
    result_[6] = n_;
    setResult(7);
}

void Fdc::setResult(int length)
{
    endLog(length);
    phase_ = Phase::Result;
    exec_ = Exec::None;
    byteReady_ = false;
    resultLength_ = length;
    resultCount_ = 0;
    commandCount_ = 0;
}

void Fdc::idle()
{
    endLog(0);
    phase_ = Phase::Command;
    exec_ = Exec::None;
    byteReady_ = false;
    commandCount_ = 0;
}

// The command in progress, answered: its result in the log.
void Fdc::endLog(int resultLength)
{
    if (logCount_ == 0)
        return;
    LoggedCommand& logged = log_[(logCount_ - 1) % kLogSize];
    if (logged.finished)
        return;
    logged.finished = true;
    logged.end = now_;
    logged.bytes = execBytes_;
    logged.resultLength = static_cast<uint8_t>(resultLength);
    std::copy_n(result_, resultLength, logged.result);
}

std::vector<Fdc::LoggedCommand> Fdc::log() const
{
    std::vector<LoggedCommand> out;
    const uint64_t count = std::min<uint64_t>(logCount_, kLogSize);
    for (uint64_t i = logCount_ - count; i < logCount_; ++i)
        out.push_back(log_[i % kLogSize]);
    return out;
}

// The "TXFD" state: a version byte, then the fields in the order below,
// little-endian. Times are signed offsets from the snapshot's moment.
namespace {
constexpr uint8_t kStateVersion = 1;
constexpr size_t kMaxBuffer = 0x10000;
}  // namespace

std::vector<uint8_t> Fdc::saveState(uint64_t now) const
{
    std::vector<uint8_t> out;
    auto put = [&](uint64_t value, int bytes) {
        for (int i = 0; i < bytes; ++i)
            out.push_back(static_cast<uint8_t>(value >> (8 * i)));
    };
    auto putTime = [&](uint64_t at) { put(at - now, 8); };  // modulo 2^64: a time past is negative
    put(kStateVersion, 1);
    put((motor_ ? 0x01 : 0) | (specified_ ? 0x02 : 0) | (haveSt3_ ? 0x04 : 0) | (byteReady_ ? 0x08 : 0)
            | (stopAfterSector_ ? 0x10 : 0),
        1);
    put(specify_[0], 1);
    put(specify_[1], 1);
    put(stepRate_, 1);
    put(lastSt3_, 1);
    put(static_cast<uint8_t>(phase_), 1);
    put(static_cast<uint8_t>(exec_), 1);
    put(static_cast<uint8_t>(op_), 1);
    out.insert(out.end(), command_, command_ + 9);
    put(static_cast<uint64_t>(commandLength_), 1);
    put(static_cast<uint64_t>(commandCount_), 1);
    out.insert(out.end(), result_, result_ + 7);
    put(static_cast<uint64_t>(resultLength_), 1);
    put(static_cast<uint64_t>(resultCount_), 1);
    for (int value : {unit_, head_})
        put(static_cast<uint64_t>(value), 1);
    for (uint8_t value : {c_, h_, r_, n_, st0_, st1_, st2_})
        put(value, 1);
    put(static_cast<uint64_t>(static_cast<uint16_t>(sectorIndex_)), 2);
    put(static_cast<uint64_t>(static_cast<uint16_t>(sectorsLeft_)), 2);
    putTime(motorOnTime_);
    putTime(eventTime_);
    putTime(byteTime_);
    for (int u = 0; u < kDrives; ++u) {
        put(presentCylinder_[u], 1);
        put((seeking_[u] ? 0x01 : 0) | (interruptPending_[u] ? 0x02 : 0), 1);
        put(interruptStatus_[u], 1);
        putTime(seekDone_[u]);
    }
    for (const Drive& drive : drives_) {
        put(static_cast<uint64_t>(drive.cylinder), 1);
        put(static_cast<uint64_t>(drive.nextSector), 2);
    }
    put(execBytes_, 4);
    put(bufferPos_, 4);
    put(buffer_.size(), 4);
    out.insert(out.end(), buffer_.begin(), buffer_.end());
    // Since 1.2.1: the disc's angle and the drives' Ready.
    putTime(rotationStart_);
    put(startAngle_, 4);
    putTime(motorOffTime_);
    for (int d = 0; d < kDrives; ++d) {
        putTime(readyFrom_[d]);
        putTime(readyUntil_[d]);
    }
    return out;
}

bool Fdc::restoreState(const uint8_t* data, size_t size, uint64_t now)
{
    size_t at = 0;
    bool short_ = false;
    auto get = [&](int bytes) {
        uint64_t value = 0;
        if (at + static_cast<size_t>(bytes) > size) {
            short_ = true;
            return value;
        }
        for (int i = 0; i < bytes; ++i)
            value |= static_cast<uint64_t>(data[at + static_cast<size_t>(i)]) << (8 * i);
        at += static_cast<size_t>(bytes);
        return value;
    };
    auto getTime = [&] { return now + get(8); };
    if (get(1) != kStateVersion)
        return false;

    // Read into a copy, so that a damaged chunk changes nothing.
    Fdc s;
    s.fast_ = fast_;
    s.fourDrives_ = fourDrives_;
    const uint64_t flags = get(1);
    s.motor_ = flags & 0x01;
    s.specified_ = flags & 0x02;
    s.haveSt3_ = flags & 0x04;
    s.byteReady_ = flags & 0x08;
    s.stopAfterSector_ = flags & 0x10;
    s.specify_[0] = static_cast<uint8_t>(get(1));
    s.specify_[1] = static_cast<uint8_t>(get(1));
    s.stepRate_ = static_cast<uint8_t>(get(1) & 0x0F);
    s.lastSt3_ = static_cast<uint8_t>(get(1));
    const uint64_t phase = get(1), exec = get(1), op = get(1);
    if (phase > static_cast<uint8_t>(Phase::Result) || exec > static_cast<uint8_t>(Exec::Finish)
        || op > static_cast<uint8_t>(Op::ReadTrack))
        return false;
    s.phase_ = static_cast<Phase>(phase);
    s.exec_ = static_cast<Exec>(exec);
    s.op_ = static_cast<Op>(op);
    for (uint8_t& byte : s.command_)
        byte = static_cast<uint8_t>(get(1));
    s.commandLength_ = static_cast<int>(get(1));
    s.commandCount_ = static_cast<int>(get(1));
    for (uint8_t& byte : s.result_)
        byte = static_cast<uint8_t>(get(1));
    s.resultLength_ = static_cast<int>(get(1));
    s.resultCount_ = static_cast<int>(get(1));
    if (s.commandLength_ > 9 || s.commandCount_ > 9 || s.resultLength_ > 7 || s.resultCount_ > 7)
        return false;
    s.unit_ = static_cast<int>(get(1) & 3);
    s.head_ = static_cast<int>(get(1) & 1);
    for (uint8_t* value : {&s.c_, &s.h_, &s.r_, &s.n_, &s.st0_, &s.st1_, &s.st2_})
        *value = static_cast<uint8_t>(get(1));
    s.sectorIndex_ = static_cast<int16_t>(get(2));
    s.sectorsLeft_ = static_cast<int16_t>(get(2));
    s.motorOnTime_ = getTime();
    s.eventTime_ = getTime();
    s.byteTime_ = getTime();
    for (int u = 0; u < kDrives; ++u) {
        s.presentCylinder_[u] = static_cast<uint8_t>(get(1));
        const uint64_t unitFlags = get(1);
        s.seeking_[u] = unitFlags & 0x01;
        s.interruptPending_[u] = unitFlags & 0x02;
        s.interruptStatus_[u] = static_cast<uint8_t>(get(1));
        s.seekDone_[u] = getTime();
    }
    int cylinders[kDrives], nextSectors[kDrives];
    for (int d = 0; d < kDrives; ++d) {
        cylinders[d] = static_cast<int>(get(1));  // a Gotek's head goes to 255
        nextSectors[d] = static_cast<int>(get(2));
    }
    s.execBytes_ = static_cast<uint32_t>(get(4));
    s.bufferPos_ = static_cast<size_t>(get(4));
    const size_t length = static_cast<size_t>(get(4));
    if (short_ || length > kMaxBuffer || at + length > size || s.bufferPos_ > length)
        return false;
    s.buffer_.assign(data + at, data + at + length);
    at += length;
    if (at + 8 + 4 + 8 + kDrives * 16 <= size) {
        s.rotationStart_ = getTime();
        s.startAngle_ = get(4) % kRevolution;
        s.motorOffTime_ = getTime();
        for (int d = 0; d < kDrives; ++d) {
            s.readyFrom_[d] = getTime();
            s.readyUntil_[d] = getTime();
        }
    } else {
        // A state of before: the disc's angle counted from the motor's
        // start, the drives ready as they then were.
        s.rotationStart_ = s.motorOnTime_;
        s.startAngle_ = 0;
        s.motorOffTime_ = now;
        for (int d = 0; d < kDrives; ++d) {
            s.readyFrom_[d] = s.motor_ ? now : kNever;
            s.readyUntil_[d] = 0;
        }
    }

    // The discs stay; the rest is the snapshot's.
    std::unique_ptr<Disc> discs[kDrives];
    bool singleSided[kDrives];
    for (int d = 0; d < kDrives; ++d) {
        discs[d] = std::move(drives_[d].disc);
        singleSided[d] = drives_[d].singleSidedRead;
    }
    *this = std::move(s);
    for (int d = 0; d < kDrives; ++d) {
        drives_[d].disc = std::move(discs[d]);
        drives_[d].singleSidedRead = singleSided[d];
        drives_[d].cylinder = cylinders[d];
        drives_[d].nextSector = nextSectors[d];
        discSeen_[d] = drives_[d].disc.get();
    }
    now_ = now;
    return true;
}

void Fdc::assumeAmsdos(bool plus)
{
    // SRT 10 (12 ms a step), HUT 1 or 15, HLT 1, no DMA.
    specify_[0] = plus ? 0xAF : 0xA1;
    specify_[1] = 0x03;
    stepRate_ = 0x0A;
    specified_ = true;
    for (int u = 0; u < kDrives; ++u)
        presentCylinder_[u] = static_cast<uint8_t>(drives_[physicalDrive(u)].cylinder);
}

Fdc::View Fdc::view(uint64_t now) const
{
    View v;
    // The main status register, as readStatus() would make it, the seeks
    // and the byte's arrival worked out for `now` without changing them.
    uint8_t status = 0;
    for (int u = 0; u < kDrives; ++u) {
        View::Unit& unit = v.units[u];
        const bool seeking = seeking_[u] && now < seekDone_[u];
        unit.presentCylinder = presentCylinder_[u];
        unit.seeking = seeking;
        unit.seekLeft = seeking ? static_cast<int64_t>(seekDone_[u] - now) : 0;
        unit.interruptPending = interruptPending_[u] || (seeking_[u] && !seeking);
        unit.interruptStatus = interruptStatus_[u];
        if (seeking_[u])
            status |= static_cast<uint8_t>(1 << u);
    }
    const bool byteReady = byteReady_ || (exec_ == Exec::Transfer && now >= byteTime_);
    switch (phase_) {
    case Phase::Command:
        v.phase = View::Phase::Command;
        status |= 0x80;
        if (commandCount_ > 0)
            status |= 0x10;
        break;
    case Phase::Execute:
        v.phase = View::Phase::Execution;
        status |= 0x10;
        if (exec_ != Exec::ReadId)
            status |= 0x20;
        if (op_ == Op::Read || op_ == Op::ReadTrack)
            status |= 0x40;
        if (byteReady)
            status |= 0x80;
        break;
    case Phase::Result:
        v.phase = View::Phase::Result;
        status |= 0xD0;
        break;
    }
    v.status = status;
    switch (exec_) {
    case Exec::Search: v.stage = View::Stage::Search; break;
    case Exec::Transfer: v.stage = View::Stage::Transfer; break;
    case Exec::ReadId: v.stage = View::Stage::ReadId; break;
    case Exec::FormatWait: v.stage = View::Stage::FormatIndex; break;
    case Exec::FormatIds: v.stage = View::Stage::FormatIds; break;
    case Exec::Finish: v.stage = View::Stage::Finish; break;
    default: v.stage = View::Stage::None; break;
    }
    v.reading = op_ == Op::Read || op_ == Op::ReadTrack;
    std::copy_n(command_, 9, v.command);
    v.commandLength = commandLength_;
    v.commandCount = phase_ == Phase::Command ? commandCount_ : commandLength_;
    std::copy_n(result_, 7, v.result);
    v.resultLength = phase_ == Phase::Result ? resultLength_ : 0;
    v.resultCount = phase_ == Phase::Result ? resultCount_ : 0;
    v.unit = unit_;
    v.head = head_;
    v.c = c_;
    v.h = h_;
    v.r = r_;
    v.n = n_;
    v.st0 = st0_;
    v.st1 = st1_;
    v.st2 = st2_;
    v.specified = specified_;
    v.specify[0] = specify_[0];
    v.specify[1] = specify_[1];
    v.haveSt3 = haveSt3_;
    v.st3 = lastSt3_;
    if (exec_ == Exec::Transfer) {
        v.transferred = static_cast<int>(bufferPos_);
        v.transferLength = static_cast<int>(buffer_.size());
        if (byteReady && !fast_)
            v.byteAge = static_cast<int64_t>(now - byteTime_);
    }
    if (exec_ == Exec::Search || exec_ == Exec::ReadId || exec_ == Exec::FormatWait || exec_ == Exec::Finish)
        v.untilEvent = eventTime_ > now ? static_cast<int64_t>(eventTime_ - now) : 0;
    v.motor = motor_;
    v.motorOnFor = motor_ ? now - motorOnTime_ : 0;
    if (motor_)
        v.position = static_cast<int>(angleAt(now) / kByteTime);
    v.fast = fast_;
    v.fourDrives = fourDrives_;
    for (int d = 0; d < kDrives; ++d) {
        const Drive& drive = drives_[d];
        View::DriveState& out = v.drives[d];
        out.cylinder = drive.cylinder;
        if (!drive.disc)
            continue;
        out.disc = true;
        out.writeProtected = drive.disc->writeProtected;
        out.cylinders = drive.disc->cylinders();
        out.sides = drive.disc->sides();
        if (const DiscTrack* track = drive.disc->track(drive.cylinder, 0)) {
            out.sectors = static_cast<int>(track->sectors.size());
            // The sector whose ID field or data the heads are over.
            for (size_t i = 0; v.position >= 0 && i < track->sectors.size() && i < track->idPosition.size(); ++i) {
                const int from = track->idPosition[i] - 10;
                const int to = track->dataPosition[i] + track->sectors[i].copySize();
                if (v.position >= from && v.position < to)
                    out.sectorUnder = static_cast<int>(i);
            }
        }
    }
    return v;
}

}  // namespace tuxape

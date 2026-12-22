#include "core/disc.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace tuxape {

namespace {

constexpr DiscFormat kFormats[] = {
    // name                 spt  first il trk sd bsh  dsm  off dir exm gap3  fill
    {"PARADOS 80",          10, 0x91, 5, 80, 1, 4, 0x0C7, 0, 128, 1, 0x10, 0xE5},
    {"PARADOS 41",          10, 0x81, 5, 41, 1, 3, 0x0CC, 0, 64,  0, 0x10, 0xE5},
    {"PARADOS 40D",         10, 0xA1, 5, 40, 2, 4, 0x0C7, 0, 128, 1, 0x10, 0xE5},
    {"ROMDOS D1",           9,  0x01, 5, 80, 2, 4, 0x167, 0, 128, 0, 0x52, 0xE5},
    {"ROMDOS D2",           9,  0x21, 5, 80, 2, 4, 0x167, 0, 256, 0, 0x52, 0xE5},
    {"ROMDOS D10",          10, 0x11, 5, 80, 2, 4, 0x18F, 0, 128, 0, 0x10, 0xE5},
    {"ROMDOS D20",          10, 0x31, 5, 80, 2, 4, 0x18F, 0, 256, 0, 0x10, 0xE5},
    {"ROMDOS D40",          10, 0x51, 5, 40, 2, 4, 0x0C7, 0, 128, 0, 0x10, 0xE5},
    {"S-DOS (ROMDOS D80)",  10, 0x71, 5, 80, 1, 4, 0x0C7, 0, 128, 0, 0x10, 0xE5},
    {"DATA (SS 40)",        9,  0xC1, 5, 40, 1, 3, 0x0B3, 0, 64,  0, 0x52, 0xE5},
    {"DATA (DS 40)",        9,  0xC1, 5, 40, 2, 4, 0x0B3, 0, 128, 1, 0x52, 0xE5},
    {"DATA (SS 80)",        9,  0xC1, 5, 80, 1, 4, 0x0B3, 0, 128, 1, 0x52, 0xE5},
    {"DATA (DS 80)",        9,  0xC1, 5, 80, 2, 5, 0x0B3, 0, 128, 3, 0x52, 0xE5},
    {"SYSTEM (SS 40)",      9,  0x41, 5, 40, 1, 3, 0x0AA, 2, 64,  0, 0x52, 0xE5},
    {"SYSTEM (DS 40)",      9,  0x41, 5, 40, 2, 4, 0x0AE, 2, 128, 1, 0x52, 0xE5},
    {"SYSTEM (SS 80)",      9,  0x41, 5, 80, 1, 4, 0x0AE, 2, 128, 1, 0x52, 0xE5},
    {"SYSTEM (DS 80)",      9,  0x41, 5, 80, 2, 5, 0x0B0, 2, 128, 3, 0x52, 0xE5},
    {"IBM (SS 40)",         8,  0x01, 1, 40, 1, 3, 0x09B, 1, 64,  0, 0x50, 0xE5},
    {"IBM (DS 40)",         8,  0x01, 1, 40, 2, 4, 0x09D, 1, 128, 1, 0x50, 0xE5},
    {"IBM (SS 80)",         8,  0x01, 1, 80, 1, 4, 0x09D, 1, 128, 1, 0x50, 0xE5},
    {"IBM (DS 80)",         8,  0x01, 1, 80, 2, 5, 0x09E, 1, 128, 3, 0x50, 0xE5},
    {"PCW (SS 40)",         9,  0x01, 5, 40, 1, 3, 0x0AE, 1, 64,  0, 0x52, 0xE5},
    {"PCW (DS 80)",         9,  0x01, 5, 80, 2, 4, 0x164, 1, 256, 0, 0x52, 0xE5},
    {"ULTRAFORM",           10, 0x10, 5, 41, 1, 3, 0x0CC, 0, 64,  0, 0x10, 0xE5},
    {"VORTEX",              9,  0x01, 5, 80, 2, 5, 0x0B0, 2, 128, 3, 0x52, 0xE5},
};

constexpr int kDefaultFormat = 9;  // DATA (SS 40)

constexpr char kStandardMagic[] = "MV - CPC";
constexpr char kExtendedMagic[] = "EXTENDED";
constexpr size_t kHeaderSize = 0x100;
constexpr int kMaxSectorsPerTrack = 29;  // what fits in a track header

uint16_t le16(const uint8_t* p)
{
    return static_cast<uint16_t>(p[0] | p[1] << 8);
}

}  // namespace

std::span<const DiscFormat> discFormats()
{
    return kFormats;
}

const DiscFormat& defaultDiscFormat()
{
    return kFormats[kDefaultFormat];
}

int DiscSector::copies() const
{
    const int nominal = nominalSize();
    const int size = static_cast<int>(data.size());
    return size >= 2 * nominal && size % nominal == 0 ? size / nominal : 1;
}

void DiscTrack::updateLayout()
{
    // Field lengths of the MFM track format, in bytes.
    constexpr int kPreamble = 80 + 12 + 4 + 50;  // gap 4a, sync, index mark, gap 1
    constexpr int kIdLead = 12 + 4;              // sync, ID address mark
    constexpr int kIdToData = 2 + 22 + 12 + 4;   // CRC, gap 2, sync, data address mark

    idPosition.resize(sectors.size());
    dataPosition.resize(sectors.size());
    int pos = kPreamble;
    for (size_t i = 0; i < sectors.size(); ++i) {
        idPosition[i] = pos + kIdLead + 4;
        dataPosition[i] = idPosition[i] + kIdToData;
        pos = dataPosition[i] + sectors[i].copySize() + 2 + gap3;
    }
    // More than fits in one revolution: the real disc had shorter gaps or
    // overlapping sectors. Squeeze everything in, keeping the order.
    if (pos > kLength) {
        for (size_t i = 0; i < sectors.size(); ++i) {
            idPosition[i] = static_cast<int>(static_cast<int64_t>(idPosition[i]) * kLength / pos);
            dataPosition[i] = static_cast<int>(static_cast<int64_t>(dataPosition[i]) * kLength / pos);
        }
    }
}

DiscTrack* Disc::track(int cylinder, int side)
{
    if (cylinder < 0 || cylinder >= cylinders_ || side < 0 || side >= sides_)
        return nullptr;
    return &tracks_[static_cast<size_t>(cylinder * sides_ + side)];
}

const DiscTrack* Disc::track(int cylinder, int side) const
{
    return const_cast<Disc*>(this)->track(cylinder, side);
}

DiscTrack& Disc::ensureTrack(int cylinder, int side)
{
    cylinder = std::clamp(cylinder, 0, kMaxCylinders - 1);
    side = std::clamp(side, 0, 1);
    resize(std::max(cylinders_, cylinder + 1), std::max(sides_, side + 1));
    return *track(cylinder, side);
}

void Disc::resize(int cylinders, int sides)
{
    if (cylinders == cylinders_ && sides == sides_)
        return;
    std::vector<DiscTrack> tracks(static_cast<size_t>(cylinders * sides));
    for (int c = 0; c < std::min(cylinders, cylinders_); ++c)
        for (int s = 0; s < std::min(sides, sides_); ++s)
            tracks[static_cast<size_t>(c * sides + s)] = std::move(tracks_[static_cast<size_t>(c * sides_ + s)]);
    tracks_ = std::move(tracks);
    cylinders_ = cylinders;
    sides_ = sides;
}

void Disc::format(const DiscFormat& format, bool clearUnused)
{
    if (clearUnused) {
        tracks_.clear();
        cylinders_ = 0;
        sides_ = 1;
    }
    resize(std::max(cylinders_, static_cast<int>(format.tracks)), std::max(sides_, static_cast<int>(format.sides)));

    // The order in which sector IDs are laid around the track. With an
    // interleave of 5, nine sectors come out as 1,6,2,7,3,8,4,9,5.
    std::vector<uint8_t> order;
    int id = 0;
    for (int slot = 0; slot < format.sectorsPerTrack; ++slot) {
        order.push_back(static_cast<uint8_t>(format.firstSectorId + id));
        id += format.interleave;
        if (id >= format.sectorsPerTrack)
            id -= 2 * format.interleave - 1;
    }

    std::vector<uint8_t> ids;
    for (int c = 0; c < format.tracks; ++c) {
        for (int s = 0; s < format.sides; ++s) {
            ids.clear();
            for (uint8_t r : order)
                ids.insert(ids.end(), {static_cast<uint8_t>(c), static_cast<uint8_t>(s), r, 2});
            formatTrack(c, s, ids, format.gap3, format.filler);
        }
    }
    modified = true;
}

void Disc::formatTrack(int cylinder, int side, std::span<const uint8_t> ids, uint8_t gap3, uint8_t filler)
{
    DiscTrack& track = ensureTrack(cylinder, side);
    track.sectors.clear();
    track.gap3 = gap3;
    track.filler = filler;
    for (size_t i = 0; i + 4 <= ids.size() && track.sectors.size() < kMaxSectorsPerTrack; i += 4) {
        DiscSector sector;
        sector.c = ids[i];
        sector.h = ids[i + 1];
        sector.r = ids[i + 2];
        sector.n = ids[i + 3];
        sector.data.assign(static_cast<size_t>(sector.nominalSize()), filler);
        track.sectors.push_back(std::move(sector));
    }
    track.updateLayout();
    modified = true;
}

std::optional<Disc> Disc::fromDsk(std::span<const uint8_t> file)
{
    if (file.size() < kHeaderSize)
        return std::nullopt;
    const bool extended = std::memcmp(file.data(), kExtendedMagic, 8) == 0;
    if (!extended && std::memcmp(file.data(), kStandardMagic, 8) != 0)
        return std::nullopt;

    const int cylinders = file[0x30];
    const int sides = file[0x31];
    if (cylinders == 0 || cylinders > kMaxCylinders || sides < 1 || sides > 2)
        return std::nullopt;

    Disc disc;
    disc.resize(cylinders, sides);
    size_t offset = kHeaderSize;
    for (int index = 0; index < cylinders * sides; ++index) {
        // Standard images give every track the same size; extended ones
        // have a table, where 0 means the track is not formatted.
        const size_t blockSize = extended ? static_cast<size_t>(file[0x34 + index]) * 256 : le16(&file[0x32]);
        if (blockSize == 0)
            continue;
        if (offset + kHeaderSize > file.size())
            break;  // truncated image: keep what there is
        const uint8_t* header = &file[offset];
        if (std::memcmp(header, "Track-Info", 10) != 0)
            break;

        DiscTrack& track = disc.tracks_[static_cast<size_t>(index)];
        const int count = std::min<int>(header[0x15], kMaxSectorsPerTrack);
        track.gap3 = header[0x16];
        track.filler = header[0x17];
        size_t dataOffset = offset + kHeaderSize;
        for (int i = 0; i < count; ++i) {
            const uint8_t* info = &header[0x18 + i * 8];
            DiscSector sector;
            sector.c = info[0];
            sector.h = info[1];
            sector.r = info[2];
            sector.n = info[3];
            sector.st1 = info[4];
            sector.st2 = info[5];
            // Standard images store every sector at the track's sector size.
            size_t length = extended ? le16(&info[6]) : static_cast<size_t>(128) << std::min<int>(header[0x14], 8);
            if (dataOffset >= file.size())
                length = 0;
            else
                length = std::min(length, file.size() - dataOffset);
            sector.data.assign(file.begin() + static_cast<ptrdiff_t>(dataOffset),
                               file.begin() + static_cast<ptrdiff_t>(dataOffset + length));
            dataOffset += length;
            track.sectors.push_back(std::move(sector));
        }
        track.updateLayout();
        offset += blockSize;
    }
    return disc;
}

namespace {

// The CRC of an ID or data field, as the FDC works it out: the three sync
// bytes before the mark are part of it.
uint16_t fieldCrc(uint16_t crc, uint8_t byte)
{
    crc ^= static_cast<uint16_t>(byte << 8);
    for (int bit = 0; bit < 8; ++bit)
        crc = static_cast<uint16_t>(crc & 0x8000 ? (crc << 1) ^ 0x1021 : crc << 1);
    return crc;
}

// One side of a track as bit cells, two to a bit of data (a clock and the
// bit), the first cell read in the top bit of each byte.
class Cells {
public:
    explicit Cells(std::vector<uint8_t> cells)
        : cells_(std::move(cells))
    {
    }
    size_t count() const { return cells_.size() * 8; }
    // Sixteen cells from a place, the track going round.
    uint16_t word(size_t at) const
    {
        uint16_t value = 0;
        for (int i = 0; i < 16; ++i, ++at)
            value = static_cast<uint16_t>(value << 1 | cell(at));
        return value;
    }
    // The byte of data in those sixteen cells: every second one.
    uint8_t byte(size_t at) const
    {
        uint8_t value = 0;
        for (int i = 0; i < 8; ++i)
            value = static_cast<uint8_t>(value << 1 | cell(at + 1 + static_cast<size_t>(i) * 2));
        return value;
    }

private:
    unsigned cell(size_t at) const
    {
        at %= count();
        return cells_[at >> 3] >> (7 - (at & 7)) & 1u;
    }
    std::vector<uint8_t> cells_;
};

// The sectors of a track of bit cells. A field starts with sync bytes that
// no data can be mistaken for: &A1 written with a clock bit left out.
void sectorsOf(const Cells& cells, DiscTrack& track)
{
    constexpr uint16_t kSync = 0x4489;
    const size_t count = cells.count();
    if (count < 16 * 64)
        return;
    bool haveId = false;
    DiscSector id;
    bool idGood = false;
    for (size_t at = 0; at < count;) {
        if (cells.word(at) != kSync) {
            ++at;
            continue;
        }
        while (cells.word(at) == kSync)
            at += 16;
        const uint8_t mark = cells.byte(at);
        uint16_t crc = 0xFFFF;
        for (int i = 0; i < 3; ++i)
            crc = fieldCrc(crc, 0xA1);
        crc = fieldCrc(crc, mark);
        if (mark == 0xFE) {
            uint8_t field[6];
            for (int i = 0; i < 6; ++i) {
                field[i] = cells.byte(at + 16 * static_cast<size_t>(1 + i));
                crc = fieldCrc(crc, field[i]);
            }
            id = DiscSector();
            id.c = field[0];
            id.h = field[1];
            id.r = field[2];
            id.n = field[3];
            idGood = crc == 0;
            haveId = true;
            at += 16 * 7;
        } else if ((mark == 0xFB || mark == 0xF8) && haveId) {
            const size_t size = static_cast<size_t>(id.nominalSize());
            DiscSector sector = id;
            sector.data.resize(size);
            for (size_t i = 0; i < size; ++i) {
                sector.data[i] = cells.byte(at + 16 * (1 + i));
                crc = fieldCrc(crc, sector.data[i]);
            }
            for (size_t i = 0; i < 2; ++i)
                crc = fieldCrc(crc, cells.byte(at + 16 * (1 + size + i)));
            // As the FDC would report them: a bad CRC in the ID or in the
            // data, a deleted data mark.
            sector.st1 = static_cast<uint8_t>(!idGood || crc != 0 ? 0x20 : 0);
            sector.st2 = static_cast<uint8_t>((crc != 0 && idGood ? 0x20 : 0) | (mark == 0xF8 ? 0x40 : 0));
            // A field that runs over the index was met at the start too.
            bool known = false;
            for (const DiscSector& other : track.sectors)
                known = known || (other.c == sector.c && other.h == sector.h && other.r == sector.r);
            if (!known && static_cast<int>(track.sectors.size()) < kMaxSectorsPerTrack)
                track.sectors.push_back(std::move(sector));
            haveId = false;
            at += 16 * (1 + size);
        } else {
            at += 16;
        }
    }
    track.updateLayout();
}

// One side of a track as the FDC writes it, in bit cells as Cells reads
// them: MFM, a clock cell before each bit, set only between two zeros.
class CellWriter {
public:
    explicit CellWriter(size_t bytes) { cells_.reserve(bytes * 2); }
    size_t bytes() const { return cells_.size() / 2; }
    void byte(uint8_t value)
    {
        uint16_t word = 0;
        for (int bit = 7; bit >= 0; --bit) {
            const unsigned data = value >> bit & 1u;
            word = static_cast<uint16_t>(word << 2 | (!previous_ && !data ? 2u : 0u) | data);
            previous_ = data;
        }
        put(word);
    }
    void repeat(int count, uint8_t value)
    {
        for (int i = 0; i < count; ++i)
            byte(value);
    }
    // A sync byte with a clock cell left out: &A1 (4489) or &C2 (5224).
    void sync(uint16_t word)
    {
        put(word);
        previous_ = word & 1u;
    }
    std::vector<uint8_t> take(size_t bytes)
    {
        // What is left of the revolution: gap.
        while (this->bytes() < bytes)
            byte(0x4E);
        cells_.resize(bytes * 2);
        return std::move(cells_);
    }

private:
    void put(uint16_t word)
    {
        cells_.push_back(static_cast<uint8_t>(word >> 8));
        cells_.push_back(static_cast<uint8_t>(word));
    }
    std::vector<uint8_t> cells_;
    unsigned previous_ = 0;
};

// A track laid down as updateLayout() places its fields, in `bytes` bytes
// of data (twice as many of cells). The gaps between sectors shrink if the
// sectors would not fit otherwise. A sector whose CRC was bad is written
// with a bad CRC; a weak sector, with its first copy.
std::vector<uint8_t> encodeTrack(const DiscTrack& track, size_t bytes)
{
    constexpr uint16_t kSyncA1 = 0x4489, kSyncC2 = 0x5224;
    int gap3 = track.gap3;
    size_t needed = 80 + 12 + 4 + 50;
    for (const DiscSector& sector : track.sectors)
        needed += 12 + 4 + 4 + 2 + 22 + 12 + 4 + static_cast<size_t>(sector.copySize()) + 2;
    if (!track.sectors.empty() && needed + track.sectors.size() * static_cast<size_t>(gap3) > bytes)
        gap3 = static_cast<int>(std::max<size_t>(1, (bytes > needed ? bytes - needed : 0) / track.sectors.size()));

    CellWriter out(bytes);
    if (track.formatted()) {
        out.repeat(80, 0x4E);
        out.repeat(12, 0x00);
        for (int i = 0; i < 3; ++i)
            out.sync(kSyncC2);
        out.byte(0xFC);
        out.repeat(50, 0x4E);
    }
    auto field = [&](uint8_t mark, std::span<const uint8_t> body, bool badCrc) {
        out.repeat(12, 0x00);
        uint16_t crc = 0xFFFF;
        for (int i = 0; i < 3; ++i) {
            out.sync(kSyncA1);
            crc = fieldCrc(crc, 0xA1);
        }
        out.byte(mark);
        crc = fieldCrc(crc, mark);
        for (const uint8_t value : body) {
            out.byte(value);
            crc = fieldCrc(crc, value);
        }
        if (badCrc)
            crc = static_cast<uint16_t>(~crc);
        out.byte(static_cast<uint8_t>(crc >> 8));
        out.byte(static_cast<uint8_t>(crc));
    };
    for (const DiscSector& sector : track.sectors) {
        const uint8_t id[4] = {sector.c, sector.h, sector.r, sector.n};
        const bool dataError = sector.st2 & 0x20;
        field(0xFE, id, (sector.st1 & 0x20) && !dataError);
        out.repeat(22, 0x4E);
        const size_t size = static_cast<size_t>(sector.copySize());
        field(sector.deleted() ? 0xF8 : 0xFB, std::span(sector.data).first(std::min(size, sector.data.size())), dataError);
        out.repeat(gap3, 0x4E);
    }
    return out.take(bytes);
}

bool sameTrack(const DiscTrack* a, const DiscTrack* b)
{
    const size_t count = a ? a->sectors.size() : 0;
    if (count != (b ? b->sectors.size() : 0))
        return false;
    for (size_t i = 0; i < count; ++i) {
        const DiscSector& x = a->sectors[i];
        const DiscSector& y = b->sectors[i];
        if (x.c != y.c || x.h != y.h || x.r != y.r || x.n != y.n || x.st1 != y.st1 || x.st2 != y.st2 || x.data != y.data)
            return false;
    }
    return true;
}

// An HFE track's place in its block of 512 bytes: the sides take turns,
// 256 bytes each, half the track's length for each side; the first cell
// of a byte is its lowest bit.
size_t hfeOffset(size_t i, int side)
{
    return (i / 256) * 512 + static_cast<size_t>(side) * 256 + i % 256;
}

uint8_t turned(uint8_t byte)
{
    uint8_t value = 0;
    for (int bit = 0; bit < 8; ++bit, byte >>= 1)
        value = static_cast<uint8_t>(value << 1 | (byte & 1));
    return value;
}

}  // namespace

std::optional<Disc> Disc::fromHfe(std::span<const uint8_t> file)
{
    constexpr size_t kBlock = 512;
    if (file.size() < 2 * kBlock || std::memcmp(file.data(), "HXCPICFE", 8) != 0)
        return std::nullopt;
    const int cylinders = file[9];
    const int sides = file[10];
    const size_t list = static_cast<size_t>(le16(&file[18])) * kBlock;
    // Its encoding byte: 0 is the PC's MFM, which is all a CPC's FDC
    // writes; &FF is "not said".
    if (file[8] != 0 || (file[11] != 0 && file[11] != 0xFF) || cylinders == 0 || cylinders > kMaxCylinders
        || sides < 1 || sides > 2 || list + static_cast<size_t>(cylinders) * 4 > file.size())
        return std::nullopt;

    Disc disc;
    disc.resize(cylinders, sides);
    for (int cylinder = 0; cylinder < cylinders; ++cylinder) {
        const uint8_t* entry = &file[list + static_cast<size_t>(cylinder) * 4];
        const size_t start = static_cast<size_t>(le16(entry)) * kBlock;
        const size_t perSide = le16(entry + 2) / 2;
        std::vector<uint8_t> cells[2];
        for (int side = 0; side < 2; ++side)
            for (size_t i = 0; i < perSide && start + hfeOffset(i, side) < file.size(); ++i)
                cells[side].push_back(turned(file[start + hfeOffset(i, side)]));
        for (int side = 0; side < sides; ++side)
            sectorsOf(Cells(std::move(cells[side])), disc.tracks_[static_cast<size_t>(cylinder * sides + side)]);
    }
    disc.modified = false;
    return disc;
}

std::optional<Disc> Disc::fromImage(std::span<const uint8_t> file)
{
    if (auto disc = fromDsk(file))
        return disc;
    return fromHfe(file);
}

std::vector<uint8_t> Disc::toHfe(std::span<const uint8_t> original) const
{
    constexpr size_t kBlock = 512;
    // Over the file it came from: only the tracks that differ from it are
    // written again, in the same places and at the same lengths, the
    // others left bit for bit as they were.
    if (const auto before = original.empty() ? std::nullopt : fromHfe(original);
        before && before->cylinders_ >= cylinders_ && before->sides_ == sides_) {
        std::vector<uint8_t> file(original.begin(), original.end());
        const size_t list = static_cast<size_t>(le16(&file[18])) * kBlock;
        for (int cylinder = 0; cylinder < cylinders_; ++cylinder) {
            const uint8_t* entry = &file[list + static_cast<size_t>(cylinder) * 4];
            const size_t start = static_cast<size_t>(le16(entry)) * kBlock;
            const size_t perSide = le16(entry + 2) / 2;
            for (int side = 0; side < sides_; ++side) {
                if (sameTrack(before->track(cylinder, side), track(cylinder, side)))
                    continue;
                const std::vector<uint8_t> cells = encodeTrack(*track(cylinder, side), perSide / 2);
                for (size_t i = 0; i < cells.size() && start + hfeOffset(i, side) < file.size(); ++i)
                    file[start + hfeOffset(i, side)] = turned(cells[i]);
            }
        }
        return file;
    }

    // A file of its own: a 3" disc's revolution at 250 kbit/s, 6250 bytes,
    // on each side.
    constexpr size_t kPerSide = 2 * DiscTrack::kLength;
    constexpr size_t kTrackBlocks = (kPerSide + 255) / 256;
    const size_t listBlocks = (static_cast<size_t>(cylinders_) * 4 + kBlock - 1) / kBlock;
    std::vector<uint8_t> file((1 + listBlocks + static_cast<size_t>(cylinders_) * kTrackBlocks) * kBlock, 0xFF);
    std::memset(file.data(), 0xFF, kBlock);
    std::memcpy(file.data(), "HXCPICFE", 8);
    file[8] = 0;                                     // format revision
    file[9] = static_cast<uint8_t>(cylinders_);
    file[10] = static_cast<uint8_t>(sides_);
    file[11] = 0;                                    // ISO/IBM MFM
    file[12] = 250;                                  // kbit/s
    file[13] = 0;
    file[14] = file[15] = 0;                         // RPM: not said
    file[16] = 0x06;                                 // an Amstrad CPC's drive
    file[17] = 1;
    file[18] = 1;                                    // the track list's block
    file[19] = 0;
    for (int cylinder = 0; cylinder < cylinders_; ++cylinder) {
        const size_t start = (1 + listBlocks + static_cast<size_t>(cylinder) * kTrackBlocks) * kBlock;
        uint8_t* entry = &file[kBlock + static_cast<size_t>(cylinder) * 4];
        entry[0] = static_cast<uint8_t>(start / kBlock);
        entry[1] = static_cast<uint8_t>(start / kBlock >> 8);
        entry[2] = static_cast<uint8_t>(kPerSide * 2);
        entry[3] = static_cast<uint8_t>(kPerSide * 2 >> 8);
        // Both halves are there even on a single-sided disc.
        for (int side = 0; side < 2; ++side) {
            const DiscTrack* from = track(cylinder, side);
            const std::vector<uint8_t> cells = encodeTrack(from ? *from : DiscTrack(), kPerSide / 2);
            for (size_t i = 0; i < cells.size(); ++i)
                file[start + hfeOffset(i, side)] = turned(cells[i]);
        }
    }
    return file;
}

std::vector<uint8_t> Disc::toDsk() const
{
    std::vector<uint8_t> file(kHeaderSize, 0);
    std::memcpy(file.data(), "EXTENDED CPC DSK File\r\nDisk-Info\r\n", 34);
    std::memcpy(&file[0x22], "TuxAPE", 6);
    file[0x30] = static_cast<uint8_t>(cylinders_);
    file[0x31] = static_cast<uint8_t>(sides_);

    for (size_t index = 0; index < tracks_.size(); ++index) {
        const DiscTrack& track = tracks_[index];
        if (!track.formatted())
            continue;
        const size_t start = file.size();
        file.resize(start + kHeaderSize, 0);
        std::memcpy(&file[start], "Track-Info\r\n", 12);
        file[start + 0x10] = static_cast<uint8_t>(index / static_cast<size_t>(sides_));
        file[start + 0x11] = static_cast<uint8_t>(index % static_cast<size_t>(sides_));
        file[start + 0x14] = track.sectors[0].n;
        file[start + 0x15] = static_cast<uint8_t>(track.sectors.size());
        file[start + 0x16] = track.gap3;
        file[start + 0x17] = track.filler;
        for (size_t i = 0; i < track.sectors.size(); ++i) {
            const DiscSector& sector = track.sectors[i];
            const size_t length = std::min<size_t>(sector.data.size(), 0xFFFF);
            uint8_t* info = &file[start + 0x18 + i * 8];
            info[0] = sector.c;
            info[1] = sector.h;
            info[2] = sector.r;
            info[3] = sector.n;
            info[4] = sector.st1;
            info[5] = sector.st2;
            info[6] = static_cast<uint8_t>(length);
            info[7] = static_cast<uint8_t>(length >> 8);
            file.insert(file.end(), sector.data.begin(), sector.data.begin() + static_cast<ptrdiff_t>(length));
        }
        // Track blocks are a whole number of 256-byte pages.
        file.resize(start + (file.size() - start + 255) / 256 * 256, 0);
        file[0x34 + index] = static_cast<uint8_t>((file.size() - start) / 256);
    }
    return file;
}

std::string Disc::describe() const
{
    int formatted = 0;
    for (const DiscTrack& track : tracks_)
        formatted += track.formatted();
    if (formatted == 0)
        return "Unformatted disc";

    char text[160];
    const DiscTrack* first = track(0, 0);
    if (first && first->formatted()) {
        uint8_t low = 0xFF, high = 0x00;
        for (const DiscSector& sector : first->sectors) {
            low = std::min(low, sector.r);
            high = std::max(high, sector.r);
        }
        const char* name = nullptr;
        for (const DiscFormat& format : kFormats) {
            if (format.firstSectorId == low && format.sectorsPerTrack == first->sectors.size()
                && format.sides == sides_ && format.tracks >= cylinders_ - 3 && format.tracks <= cylinders_) {
                name = format.name;
                break;
            }
        }
        std::snprintf(text, sizeof text, "%d tracks, %s, %zu sectors per track (#%02X-#%02X)%s%s", cylinders_,
                      sides_ == 2 ? "double sided" : "single sided", first->sectors.size(), low, high,
                      name ? "\nFormat: " : "", name ? name : "");
    } else {
        std::snprintf(text, sizeof text, "%d tracks, %s", cylinders_, sides_ == 2 ? "double sided" : "single sided");
    }
    return text;
}

}  // namespace tuxape

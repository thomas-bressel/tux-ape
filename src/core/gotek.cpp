#include "core/gotek.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "core/files.h"

namespace tuxape {

namespace {

// HXCSDFE.CFG (HxC2001, Rev. 1.0): a 512-byte header, the last images
// loaded, then the slots, 128 bytes each, drive A's image and drive B's.
constexpr size_t kNumberOfSlots = 0x16;
constexpr size_t kSlotIndex = 0x17;
constexpr size_t kUpdateCount = 0x18;
constexpr size_t kLoadLast = 0x1A;
constexpr size_t kSlots = 0x400;
constexpr size_t kSlotSize = 0x80;
// In a slot's entry: the 8.3 name, its attributes, its first cluster.
constexpr size_t kEntryCluster = 13;
constexpr size_t kEntrySize = 17;
constexpr size_t kEntryLongName = 21;  // 17 bytes, cut short

// Direct access: commands written to sector 0.
enum : uint8_t { CmdNop = 0, CmdSetLba = 1, CmdSetTrack = 2, CmdSetRpm = 3, CmdSelectImage = 4 };

uint32_t le32(const uint8_t* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

bool isImage(const std::string& name)
{
    std::string lower = name;
    for (char& c : lower)
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    return lower.size() > 4
           && (lower.ends_with(".hfe") || lower.ends_with(".dsk"));
}

}  // namespace

Gotek::Gotek(Fdc& fdc, int drive)
    : fdc_(fdc)
    , drive_(drive)
{
    Fdc::Drive& place = fdc_.drive(drive_);
    place.disc.reset();
    place.device = this;
    buildTrack();
}

Gotek::~Gotek()
{
    flush();
    Fdc::Drive& place = fdc_.drive(drive_);
    place.disc.reset();
    place.device = nullptr;
}

bool Gotek::insertKey(const std::filesystem::path& folder, std::string* error)
{
    // A folder that cannot be read leaves the key that was in.
    UsbKey key;
    if (!key.open(folder, error))
        return false;
    removeKey();
    key_ = std::move(key);
    powerOn();
    return true;
}

void Gotek::removeKey()
{
    flush();
    fdc_.drive(drive_).disc.reset();
    servedPath_.clear();
    servedFile_.clear();
    key_.close();
    config_.clear();
    images_.clear();
    slot_ = 0;
    directAccess_ = false;
}

void Gotek::powerOn()
{
    flush();
    directAccess_ = false;
    lbaBase_ = 0;
    writeEnabled_ = readDisabled_ = false;
    if (!key_.present())
        return;
    readConfig();
    int first = 0;
    if (mode_ == Mode::Slots && config_[kLoadLast] != 0xFF)
        first = config_[kSlotIndex];
    // A slot left empty since: the first.
    if (first >= slotCount() || images_[static_cast<size_t>(first)] < 0)
        first = 0;
    select(first, false);
}

int Gotek::entryIndex(const UsbKey::Entry* entry) const
{
    return entry ? static_cast<int>(entry - key_.entries().data()) : -1;
}

void Gotek::readConfig()
{
    config_.clear();
    images_.clear();
    const UsbKey::Entry* file = key_.findInRoot("HXCSDFE.CFG");
    configPath_ = file ? file->path : std::filesystem::path();
    if (file)
        if (auto bytes = readFile(file->path); bytes && bytes->size() >= kSlots && std::memcmp(bytes->data(), "HXCFECFG", 8) == 0)
            config_ = std::move(*bytes);

    if (!config_.empty() && config_[kNumberOfSlots] != 0) {
        mode_ = Mode::Slots;
        const int count = config_[kNumberOfSlots];
        images_.assign(static_cast<size_t>(count), -1);
        images_[0] = entryIndex(key_.findInRoot("AUTOBOOT.HFE"));
        for (int slot = 1; slot < count; ++slot) {
            const size_t at = kSlots + static_cast<size_t>(slot) * kSlotSize;
            if (at + kSlotSize > config_.size())
                break;
            // Drive A's image, or else B's: a Gotek is one drive.
            for (size_t which : {size_t{0}, size_t{0x40}}) {
                const uint8_t* entry = &config_[at + which];
                const uint32_t cluster = le32(entry + kEntryCluster);
                const uint32_t size = le32(entry + kEntrySize);
                const char* named = reinterpret_cast<const char*>(entry + kEntryLongName);
                const std::string longName(named, strnlen(named, 17));
                // The HxC Manager V3 leaves the 8.3 name out.
                const bool hasShort = entry[0] != 0 && entry[0] != ' ';
                if (cluster == 0 && !hasShort && longName.empty())
                    continue;
                // The file that starts at the cluster the slot names; if
                // the key was written since, the one with its name.
                const UsbKey::Entry* found = key_.atCluster(cluster);
                if (found && (found->directory || (hasShort && !std::equal(found->shortName.begin(), found->shortName.end(), entry))
                              || (!hasShort && found->size != size)))
                    found = nullptr;
                if (!found && hasShort)
                    found = key_.findShort(entry);
                if (!found && !longName.empty())
                    found = key_.findNamed(longName, size);
                if (found) {
                    images_[static_cast<size_t>(slot)] = entryIndex(found);
                    break;
                }
            }
        }
        return;
    }

    // Indexed: DSKA0000*, DSKA0001*... in the root.
    const auto& entries = key_.entries();
    std::vector<int> indexed;
    for (const int child : entries[0].children) {
        const std::string& name = entries[static_cast<size_t>(child)].name;
        if (entries[static_cast<size_t>(child)].directory || name.size() < 8 || (name.compare(0, 4, "DSKA") && name.compare(0, 4, "dska")))
            continue;
        if (!std::all_of(name.begin() + 4, name.begin() + 8, [](char c) { return c >= '0' && c <= '9'; }))
            continue;
        const int number = std::stoi(name.substr(4, 4));
        if (number >= static_cast<int>(indexed.size()))
            indexed.resize(static_cast<size_t>(number) + 1, -1);
        if (indexed[static_cast<size_t>(number)] < 0)
            indexed[static_cast<size_t>(number)] = child;
    }
    if (!indexed.empty()) {
        mode_ = Mode::Indexed;
        images_ = std::move(indexed);
        return;
    }
    // Or the images of the root, by name.
    mode_ = Mode::Names;
    for (const int child : entries[0].children)
        if (!entries[static_cast<size_t>(child)].directory && isImage(entries[static_cast<size_t>(child)].name))
            images_.push_back(child);
}

void Gotek::select(int slot, bool remember)
{
    if (slot < 0 || slot >= slotCount())
        return;
    slot_ = slot;
    serve(images_[static_cast<size_t>(slot)]);
    // The slot chosen is kept in the configuration, for the next power on.
    if (remember && mode_ == Mode::Slots && !configPath_.empty() && config_[kSlotIndex] != slot) {
        config_[kSlotIndex] = static_cast<uint8_t>(slot);
        const uint16_t count = static_cast<uint16_t>((config_[kUpdateCount] | config_[kUpdateCount + 1] << 8) + 1);
        config_[kUpdateCount] = static_cast<uint8_t>(count);
        config_[kUpdateCount + 1] = static_cast<uint8_t>(count >> 8);
        std::fstream file(configPath_, std::ios::binary | std::ios::in | std::ios::out);
        if (file) {
            file.seekp(static_cast<std::streamoff>(kSlotIndex));
            file.write(reinterpret_cast<const char*>(&config_[kSlotIndex]), 3);
        }
    }
}

void Gotek::serve(int entry)
{
    const std::filesystem::path path = entry >= 0 ? key_.entries()[static_cast<size_t>(entry)].path : std::filesystem::path();
    Fdc::Drive& place = fdc_.drive(drive_);
    if (path == servedPath_ && (place.disc || path.empty()))
        return;
    flush();
    place.disc.reset();
    servedPath_.clear();
    servedFile_.clear();
    if (path.empty())
        return;
    auto bytes = readFile(path);
    auto disc = bytes ? Disc::fromImage(*bytes) : std::nullopt;
    if (!disc)
        return;
    servedPath_ = path;
    servedHfe_ = bytes->size() >= 8 && std::memcmp(bytes->data(), "HXCPICFE", 8) == 0;
    if (servedHfe_)
        servedFile_ = std::move(*bytes);
    disc->modified = false;
    place.disc = std::make_unique<Disc>(std::move(*disc));
}

std::string Gotek::imageName() const
{
    return servedPath_.empty() ? std::string() : servedPath_.filename().string();
}

bool Gotek::flush()
{
    Disc* disc = fdc_.drive(drive_).disc.get();
    if (!disc || !disc->modified || servedPath_.empty())
        return true;
    const std::vector<uint8_t> bytes = servedHfe_ ? disc->toHfe(servedFile_) : disc->toDsk();
    // Over the file, in place: the key's FAT has its clusters where they
    // are, and an HFE written back keeps its size.
    std::fstream file(servedPath_, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
    if (!file || !file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        return false;
    if (servedHfe_)
        servedFile_ = bytes;
    disc->modified = false;
    return true;
}

void Gotek::pressLeft()
{
    for (int step = 1; step <= slotCount(); ++step) {
        const int slot = (slot_ - step + slotCount()) % slotCount();
        if (images_[static_cast<size_t>(slot)] >= 0) {
            select(slot, true);
            return;
        }
    }
}

void Gotek::pressRight()
{
    for (int step = 1; step <= slotCount(); ++step) {
        const int slot = (slot_ + step) % slotCount();
        if (images_[static_cast<size_t>(slot)] >= 0) {
            select(slot, true);
            return;
        }
    }
}

void Gotek::pressBoth()
{
    select(0, true);
}

std::string Gotek::display() const
{
    if (!key_.present())
        return "---";
    if (directAccess_)
        return "d-A";
    char digits[8];
    std::snprintf(digits, sizeof digits, "%03d", slot_ % 1000);
    return digits;
}

// ---- direct access --------------------------------------------------------------

void Gotek::buildTrack()
{
    // MFM at 250 kbit/s, side 0: C=255, H=0, sectors 0 and up of 512 bytes.
    track_ = DiscTrack();
    for (int r = 0; r <= dataSectors_; ++r) {
        DiscSector sector;
        sector.c = 255;
        sector.h = 0;
        sector.r = static_cast<uint8_t>(r);
        sector.n = 2;
        sector.data.assign(512, 0);
        track_.sectors.push_back(std::move(sector));
    }
    track_.gap3 = dataSectors_ <= 8 ? 84 : 32;
    track_.updateLayout();
}

DiscTrack* Gotek::ownTrack(int cylinder, int side)
{
    return directAccess_ && cylinder == 255 && side == 0 ? &track_ : nullptr;
}

void Gotek::headMoved(int cylinder)
{
    if (cylinder == 255 && key_.present()) {
        if (!directAccess_) {
            // The image is left: what was written on it goes to its file.
            flush();
            directAccess_ = true;
        }
    } else if (directAccess_) {
        leaveDirectAccess();
    }
}

void Gotek::leaveDirectAccess()
{
    directAccess_ = false;
    // The configuration may have been written: read again, the slot
    // served again if its image is another now.
    readConfig();
    if (slot_ >= slotCount())
        slot_ = 0;
    select(slot_, false);
}

void Gotek::reading(DiscSector& sector)
{
    sector.data.assign(512, 0);
    if (sector.r == 0) {
        // The state, as the status sector gives it.
        uint8_t* s = sector.data.data();
        std::memcpy(s, "HxCFEDA", 8);
        std::strncpy(reinterpret_cast<char*>(s + 8), kFirmware, 11);
        s[20] = static_cast<uint8_t>(lbaBase_);
        s[21] = static_cast<uint8_t>(lbaBase_ >> 8);
        s[22] = static_cast<uint8_t>(lbaBase_ >> 16);
        s[23] = static_cast<uint8_t>(lbaBase_ >> 24);
        s[24] = commands_;
        s[25] = ++reads_;
        s[26] = writes_;
        s[27] = lastStatus_;
        s[28] = writeEnabled_ ? 0 : 1;      // writes locked
        s[29] = 0;                          // buttons
        s[30] = key_.present() ? 0x00 : 0xFF;
        s[31] = 0;                          // not write protected
        s[32] = key_.present() ? 1 : 0;     // the medium is there
        s[33] = static_cast<uint8_t>(dataSectors_);
        s[34] = static_cast<uint8_t>(slot_);
        s[35] = static_cast<uint8_t>(slot_ >> 8);
        return;
    }
    if (!readDisabled_)
        key_.read(lbaBase_ + sector.r - 1u, sector.data.data());
}

void Gotek::written(const DiscSector& sector)
{
    if (sector.data.size() < 512)
        return;
    const uint8_t* d = sector.data.data();
    if (sector.r != 0) {
        if (writeEnabled_ && sector.r <= dataSectors_ && key_.write(lbaBase_ + sector.r - 1u, d))
            ++writes_;
        return;
    }
    ++commands_;
    lastStatus_ = 1;
    if (std::memcmp(d, "HxCFEDA", 7) != 0)
        return;
    const uint8_t* p = d + 9;
    switch (d[8]) {
    case CmdNop:
    case CmdSetRpm:
        lastStatus_ = 0;
        break;
    case CmdSetLba: {
        lbaBase_ = le32(p);
        writeEnabled_ = p[4] == 0xA5 || p[4] == 0x5A;
        readDisabled_ = p[4] == 0x5A;
        const int count = p[5] ? std::min<int>(p[5], 9) : 8;
        if (count != dataSectors_) {
            dataSectors_ = count;
            buildTrack();
        }
        lastStatus_ = 0;
        break;
    }
    case CmdSetTrack:
        // Where the head is to be taken to be; off track 255, the image
        // comes back.
        fdc_.drive(drive_).cylinder = p[drive_ & 1];
        lastStatus_ = 0;
        if (p[drive_ & 1] != 255)
            leaveDirectAccess();
        break;
    case CmdSelectImage: {
        const int slot = p[0] | p[1] << 8;
        if (slot < slotCount()) {
            select(slot, true);
            lastStatus_ = 0;
        }
        break;
    }
    default:
        break;
    }
}

}  // namespace tuxape

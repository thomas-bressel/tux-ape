#include "core/usbkey.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <fstream>
#include <set>

namespace tuxape {

namespace {

constexpr int kMaxEntries = 20000;  // a folder this big is no USB key's
constexpr int kMaxDepth = 8;
// FAT32 is told from FAT16 by its number of clusters: at least this many.
constexpr uint32_t kFat32Clusters = 65525 + 16;

void put16(uint8_t* p, uint32_t value)
{
    p[0] = static_cast<uint8_t>(value);
    p[1] = static_cast<uint8_t>(value >> 8);
}

void put32(uint8_t* p, uint32_t value)
{
    put16(p, value);
    put16(p + 2, value >> 16);
}

std::string lower(std::string text)
{
    for (char& c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return text;
}

// UTF-8 to UTF-16, for the long names; what is not UTF-8 is taken a byte
// at a time.
std::u16string utf16(const std::string& text)
{
    std::u16string out;
    for (size_t i = 0; i < text.size();) {
        const auto c = static_cast<uint8_t>(text[i]);
        uint32_t code = c;
        int more = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : c >= 0xC0 ? 1 : 0;
        if (more && i + static_cast<size_t>(more) < text.size()) {
            code = c & (0x3F >> more);
            for (int k = 1; k <= more; ++k)
                code = code << 6 | (static_cast<uint8_t>(text[i + static_cast<size_t>(k)]) & 0x3F);
        } else {
            more = 0;
        }
        i += 1 + static_cast<size_t>(more);
        if (code >= 0x10000) {
            code -= 0x10000;
            out.push_back(static_cast<char16_t>(0xD800 | code >> 10));
            out.push_back(static_cast<char16_t>(0xDC00 | (code & 0x3FF)));
        } else {
            out.push_back(static_cast<char16_t>(code));
        }
    }
    return out;
}

// A character as an 8.3 name may hold it, or 0 if it may not.
char shortChar(char c)
{
    if (c >= 'a' && c <= 'z')
        return static_cast<char>(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || std::strchr("!#$%&'()-@^_`{}~", c))
        return c;
    return 0;
}

uint8_t checksum(const std::array<uint8_t, 11>& name)
{
    uint8_t sum = 0;
    for (const uint8_t c : name)
        sum = static_cast<uint8_t>(((sum & 1) << 7) + (sum >> 1) + c);
    return sum;
}

}  // namespace

bool UsbKey::open(const std::filesystem::path& folder, std::string* error)
{
    close();
    std::error_code ec;
    if (!std::filesystem::is_directory(folder, ec)) {
        if (error)
            *error = "not a folder: " + folder.string();
        return false;
    }
    folder_ = folder;
    Entry root;
    root.path = folder;
    root.directory = true;
    entries_.push_back(std::move(root));
    scan(0, 0);
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].directory)
            name(static_cast<int>(i));
    // A folder's size depends on its names; the clusters, on the sizes.
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].directory)
            tabulate(static_cast<int>(i));
    uint32_t next = 2;
    allocate(0, next);
    for (size_t i = 0; i < entries_.size(); ++i)
        if (entries_[i].directory)
            tabulate(static_cast<int>(i));
    std::sort(extents_.begin(), extents_.end(), [](const Extent& a, const Extent& b) { return a.first < b.first; });

    usedClusters_ = next - 2;
    clusterCount_ = std::max(usedClusters_ + 1024, kFat32Clusters);
    fatSectors_ = ((clusterCount_ + 2) * 4 + kSectorSize - 1) / kSectorSize;
    totalSectors_ = kPartitionStart + kReserved + 2 * fatSectors_ + clusterCount_ * kSectorsPerCluster;
    return true;
}

void UsbKey::close()
{
    folder_.clear();
    entries_.clear();
    extents_.clear();
    written_.clear();
    clusterCount_ = fatSectors_ = totalSectors_ = usedClusters_ = 0;
}

void UsbKey::scan(int folder, int depth)
{
    struct Found {
        std::filesystem::path path;
        std::string name;
        bool directory;
        uint64_t size;
    };
    std::vector<Found> found;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(entries_[static_cast<size_t>(folder)].path, ec), end; !ec && it != end;
         it.increment(ec)) {
        const std::filesystem::directory_entry& item = *it;
        std::error_code ignored;
        if (item.is_symlink(ignored))
            continue;
        const bool directory = item.is_directory(ignored);
        if (!directory && !item.is_regular_file(ignored))
            continue;
        const uint64_t size = directory ? 0 : item.file_size(ignored);
        if (size > 0xFFFFFFFFu)
            continue;  // FAT32 has no room for it
        found.push_back({item.path(), item.path().filename().string(), directory, size});
    }
    std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return lower(a.name) < lower(b.name); });
    for (Found& item : found) {
        if (static_cast<int>(entries_.size()) >= kMaxEntries)
            break;
        Entry entry;
        entry.path = std::move(item.path);
        entry.name = std::move(item.name);
        entry.directory = item.directory;
        entry.size = static_cast<uint32_t>(item.size);
        entry.parent = folder;
        std::error_code ignored;
        const auto written = std::filesystem::last_write_time(entry.path, ignored);
        if (!ignored) {
            using namespace std::chrono;
            // As far from now on the system's clock as on the files' one:
            // clock_cast is not in every library TuxAPE is built with.
            const auto when = time_point_cast<seconds>(
                system_clock::now() + duration_cast<system_clock::duration>(written - std::filesystem::file_time_type::clock::now()));
            const auto day = floor<days>(when);
            const year_month_day date(day);
            const hh_mm_ss<seconds> clock(when - day);
            const int year = std::clamp(static_cast<int>(date.year()), 1980, 2107);
            entry.date = static_cast<uint16_t>((year - 1980) << 9 | static_cast<unsigned>(date.month()) << 5
                                               | static_cast<unsigned>(date.day()));
            entry.time = static_cast<uint16_t>(clock.hours().count() << 11 | clock.minutes().count() << 5
                                               | clock.seconds().count() / 2);
        }
        const int index = static_cast<int>(entries_.size());
        entries_.push_back(std::move(entry));
        entries_[static_cast<size_t>(folder)].children.push_back(index);
        if (item.directory && depth + 1 < kMaxDepth)
            scan(index, depth + 1);
    }
}

// The 8.3 names of a folder's files: the name itself if it is one, in
// capitals; otherwise its first letters, a ~ and a number, the long name
// beside it, as Windows makes them.
void UsbKey::name(int folder)
{
    std::set<std::array<uint8_t, 11>> taken;
    for (const int child : entries_[static_cast<size_t>(folder)].children) {
        Entry& entry = entries_[static_cast<size_t>(child)];
        std::string stem = entry.name, extension;
        while (!stem.empty() && stem.front() == '.')
            stem.erase(stem.begin());
        if (const size_t dot = stem.rfind('.'); dot != std::string::npos) {
            extension = stem.substr(dot + 1);
            stem.resize(dot);
        }
        auto squeeze = [](const std::string& part, bool& lossy) {
            std::string out;
            for (const char c : part) {
                if (c == ' ' || c == '.') {
                    lossy = true;
                    continue;
                }
                const char ok = shortChar(c);
                lossy = lossy || ok == 0 || ok != c;
                out.push_back(ok ? ok : '_');
            }
            return out;
        };
        bool lossy = false;
        std::string base = squeeze(stem, lossy), ext = squeeze(extension, lossy);
        if (base.empty())
            base = "_";
        lossy = lossy || base.size() > 8 || ext.size() > 3;
        ext.resize(std::min<size_t>(ext.size(), 3));
        auto make = [&](const std::string& b) {
            std::array<uint8_t, 11> name;
            name.fill(' ');
            std::copy_n(b.begin(), std::min<size_t>(b.size(), 8), name.begin());
            std::copy_n(ext.begin(), ext.size(), name.begin() + 8);
            if (name[0] == 0xE5)
                name[0] = 0x05;
            return name;
        };
        std::array<uint8_t, 11> chosen = make(base);
        if (lossy || taken.count(chosen)) {
            for (int n = 1; n < 1000000; ++n) {
                const std::string tail = "~" + std::to_string(n);
                chosen = make(base.substr(0, std::min(base.size(), 8 - tail.size())) + tail);
                if (!taken.count(chosen))
                    break;
            }
        }
        taken.insert(chosen);
        entry.shortName = chosen;
    }
}

void UsbKey::allocate(int folder, uint32_t& next)
{
    auto give = [&](int index) {
        Entry& entry = entries_[static_cast<size_t>(index)];
        entry.clusters = entry.directory ? std::max<uint32_t>(1, (static_cast<uint32_t>(entry.table.size()) + kClusterBytes - 1)
                                                                       / kClusterBytes)
                                         : (entry.size + kClusterBytes - 1) / kClusterBytes;
        entry.firstCluster = entry.clusters ? next : 0;
        if (entry.clusters)
            extents_.push_back({next, entry.clusters, index});
        next += entry.clusters;
    };
    if (folder == 0)
        give(0);
    for (const int child : entries_[static_cast<size_t>(folder)].children) {
        give(child);
        if (entries_[static_cast<size_t>(child)].directory)
            allocate(child, next);
    }
}

// A folder's directory: its own and its parent's entries in a subfolder,
// the volume's label in the root, then a long name's entries before each
// short one that needs them.
void UsbKey::tabulate(int folder)
{
    Entry& self = entries_[static_cast<size_t>(folder)];
    std::vector<uint8_t> table;
    auto entryOf = [&](const std::array<uint8_t, 11>& name, uint8_t attributes, uint32_t cluster, uint32_t size,
                       uint16_t date, uint16_t time) {
        uint8_t e[32] = {};
        std::copy(name.begin(), name.end(), e);
        e[11] = attributes;
        put16(e + 14, time);
        put16(e + 16, date);
        put16(e + 18, date);
        put16(e + 20, cluster >> 16);
        put16(e + 22, time);
        put16(e + 24, date);
        put16(e + 26, cluster);
        put32(e + 28, size);
        table.insert(table.end(), e, e + 32);
    };
    auto named = [](const char* text) {
        std::array<uint8_t, 11> name;
        name.fill(' ');
        std::copy_n(text, std::strlen(text), name.begin());
        return name;
    };
    if (folder == 0) {
        entryOf(named("TUXAPE KEY"), 0x08, 0, 0, self.date, self.time);
    } else {
        entryOf(named("."), 0x10, self.firstCluster, 0, self.date, self.time);
        const uint32_t up = self.parent > 0 ? entries_[static_cast<size_t>(self.parent)].firstCluster : 0;
        entryOf(named(".."), 0x10, up, 0, self.date, self.time);
    }
    for (const int child : self.children) {
        const Entry& entry = entries_[static_cast<size_t>(child)];
        // The long name, unless the 8.3 one says it all.
        std::string asShort;
        for (int i = 0; i < 8 && entry.shortName[static_cast<size_t>(i)] != ' '; ++i)
            asShort.push_back(static_cast<char>(entry.shortName[static_cast<size_t>(i)]));
        if (entry.shortName[8] != ' ') {
            asShort.push_back('.');
            for (int i = 8; i < 11 && entry.shortName[static_cast<size_t>(i)] != ' '; ++i)
                asShort.push_back(static_cast<char>(entry.shortName[static_cast<size_t>(i)]));
        }
        if (asShort != entry.name) {
            const std::u16string longName = utf16(entry.name).substr(0, 255);
            const int pieces = static_cast<int>((longName.size() + 12) / 13);
            const uint8_t sum = checksum(entry.shortName);
            for (int piece = pieces; piece >= 1; --piece) {
                uint8_t e[32] = {};
                e[0] = static_cast<uint8_t>(piece | (piece == pieces ? 0x40 : 0));
                e[11] = 0x0F;
                e[13] = sum;
                static constexpr int kPlaces[13] = {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30};
                for (int k = 0; k < 13; ++k) {
                    const size_t at = static_cast<size_t>((piece - 1) * 13 + k);
                    const uint16_t c = at < longName.size() ? longName[at] : at == longName.size() ? 0x0000 : 0xFFFF;
                    put16(e + kPlaces[k], c);
                }
                table.insert(table.end(), e, e + 32);
            }
        }
        entryOf(entry.shortName, entry.directory ? 0x10 : 0x20, entry.firstCluster, entry.directory ? 0 : entry.size,
                entry.date, entry.time);
    }
    self.table = std::move(table);
}

const UsbKey::Extent* UsbKey::extentOf(uint32_t cluster) const
{
    auto it = std::upper_bound(extents_.begin(), extents_.end(), cluster,
                               [](uint32_t c, const Extent& e) { return c < e.first; });
    if (it == extents_.begin())
        return nullptr;
    --it;
    return cluster < it->first + it->count ? &*it : nullptr;
}

void UsbKey::bootSector(uint8_t* out) const
{
    std::memset(out, 0, kSectorSize);
    const uint8_t jump[3] = {0xEB, 0x58, 0x90};
    std::memcpy(out, jump, 3);
    std::memcpy(out + 3, "TUXAPE  ", 8);
    put16(out + 11, kSectorSize);
    out[13] = kSectorsPerCluster;
    put16(out + 14, kReserved);
    out[16] = 2;            // FATs
    out[21] = 0xF8;         // a fixed disc
    put16(out + 24, 63);    // sectors a track, heads: what BIOSes made up
    put16(out + 26, 255);
    put32(out + 28, kPartitionStart);
    put32(out + 32, totalSectors_ - kPartitionStart);
    put32(out + 36, fatSectors_);
    put32(out + 44, 2);     // the root's cluster
    put16(out + 48, 1);     // FSInfo
    put16(out + 50, 6);     // the copy of this sector
    out[64] = 0x80;
    out[66] = 0x29;
    put32(out + 67, 0x54584150);
    std::memcpy(out + 71, "TUXAPE KEY ", 11);
    std::memcpy(out + 82, "FAT32   ", 8);
    out[510] = 0x55;
    out[511] = 0xAA;
}

bool UsbKey::read(uint32_t lba, uint8_t* out)
{
    if (lba >= totalSectors_)
        return false;
    if (const auto it = written_.find(lba); it != written_.end()) {
        std::memcpy(out, it->second.data(), kSectorSize);
        return true;
    }
    std::memset(out, 0, kSectorSize);
    if (lba == 0) {
        // One partition, FAT32 by LBA, a megabyte in.
        uint8_t* p = out + 0x1BE;
        p[1] = 0x20;
        p[2] = 0x21;
        p[4] = 0x0C;
        p[5] = 0xFE;
        p[6] = 0xFF;
        p[7] = 0xFF;
        put32(p + 8, kPartitionStart);
        put32(p + 12, totalSectors_ - kPartitionStart);
        put32(out + 0x1B8, 0x54584150);
        out[510] = 0x55;
        out[511] = 0xAA;
        return true;
    }
    if (lba < kPartitionStart)
        return true;
    const uint32_t v = lba - kPartitionStart;
    if (v == 0 || v == 6) {
        bootSector(out);
        return true;
    }
    if (v == 1 || v == 7) {
        put32(out, 0x41615252);
        put32(out + 484, 0x61417272);
        put32(out + 488, clusterCount_ - usedClusters_);
        put32(out + 492, 2 + usedClusters_);
        put32(out + 508, 0xAA550000);
        return true;
    }
    if (v < kReserved)
        return true;
    if (v < kReserved + 2 * fatSectors_) {
        // A sector of either FAT: each cluster leads to the next of its
        // file, the last to the end mark.
        const uint32_t first = ((v - kReserved) % fatSectors_) * (kSectorSize / 4);
        for (uint32_t i = 0; i < kSectorSize / 4; ++i) {
            const uint32_t cluster = first + i;
            uint32_t value = 0;
            if (cluster == 0)
                value = 0x0FFFFFF8;
            else if (cluster == 1)
                value = 0x0FFFFFFF;
            else if (const Extent* e = extentOf(cluster))
                value = cluster + 1 == e->first + e->count ? 0x0FFFFFFF : cluster + 1;
            put32(out + i * 4, value);
        }
        return true;
    }
    const uint32_t d = v - kReserved - 2 * fatSectors_;
    const uint32_t cluster = 2 + d / kSectorsPerCluster;
    const Extent* e = extentOf(cluster);
    if (!e)
        return true;
    const Entry& entry = entries_[static_cast<size_t>(e->entry)];
    const uint64_t offset = static_cast<uint64_t>(cluster - e->first) * kClusterBytes + (d % kSectorsPerCluster) * kSectorSize;
    if (entry.directory) {
        if (offset < entry.table.size())
            std::memcpy(out, entry.table.data() + offset, std::min<size_t>(kSectorSize, entry.table.size() - offset));
        return true;
    }
    if (offset >= entry.size)
        return true;
    std::ifstream file(entry.path, std::ios::binary);
    if (!file)
        return false;
    file.seekg(static_cast<std::streamoff>(offset));
    file.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(std::min<uint64_t>(kSectorSize, entry.size - offset)));
    return static_cast<bool>(file) || file.eof();
}

bool UsbKey::write(uint32_t lba, const uint8_t* in)
{
    if (lba >= totalSectors_)
        return false;
    const uint32_t data = kPartitionStart + kReserved + 2 * fatSectors_;
    if (lba >= data) {
        const uint32_t d = lba - data;
        const uint32_t cluster = 2 + d / kSectorsPerCluster;
        if (const Extent* e = extentOf(cluster); e && !entries_[static_cast<size_t>(e->entry)].directory) {
            const Entry& entry = entries_[static_cast<size_t>(e->entry)];
            const uint64_t offset = static_cast<uint64_t>(cluster - e->first) * kClusterBytes + (d % kSectorsPerCluster) * kSectorSize;
            if (offset >= entry.size)
                return true;  // past the file's end, in its last cluster: nothing of it
            std::fstream file(entry.path, std::ios::binary | std::ios::in | std::ios::out);
            if (!file)
                return false;
            file.seekp(static_cast<std::streamoff>(offset));
            file.write(reinterpret_cast<const char*>(in), static_cast<std::streamsize>(std::min<uint64_t>(kSectorSize, entry.size - offset)));
            return static_cast<bool>(file);
        }
    }
    std::array<uint8_t, kSectorSize>& kept = written_[lba];
    std::memcpy(kept.data(), in, kSectorSize);
    return true;
}

const UsbKey::Entry* UsbKey::atCluster(uint32_t cluster) const
{
    const Extent* e = cluster >= 2 ? extentOf(cluster) : nullptr;
    return e && e->first == cluster ? &entries_[static_cast<size_t>(e->entry)] : nullptr;
}

const UsbKey::Entry* UsbKey::findShort(const uint8_t* name) const
{
    for (size_t i = 1; i < entries_.size(); ++i)
        if (!entries_[i].directory && std::equal(entries_[i].shortName.begin(), entries_[i].shortName.end(), name))
            return &entries_[i];
    return nullptr;
}

const UsbKey::Entry* UsbKey::findInRoot(const std::string& name) const
{
    if (entries_.empty())
        return nullptr;
    for (const int child : entries_[0].children)
        if (!entries_[static_cast<size_t>(child)].directory && lower(entries_[static_cast<size_t>(child)].name) == lower(name))
            return &entries_[static_cast<size_t>(child)];
    return nullptr;
}

const UsbKey::Entry* UsbKey::findNamed(const std::string& start, uint32_t size) const
{
    const std::string wanted = lower(start);
    for (size_t i = 1; i < entries_.size(); ++i)
        if (!entries_[i].directory && (size == 0 || entries_[i].size == size) && lower(entries_[i].name).starts_with(wanted))
            return &entries_[i];
    return nullptr;
}

}  // namespace tuxape

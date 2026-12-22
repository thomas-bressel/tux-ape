#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace tuxape {

// A USB key as a Gotek's port sees it, made from a folder of the host's: a
// disc of 512-byte sectors with a partition table and one FAT32 volume on
// it, whose files and folders are those of the folder, long names and all.
// A program on the CPC that reads the key sector by sector (the HxC
// Manager, through the Gotek's "direct access") finds a key as Windows
// would have formatted it.
//
// Nothing is copied: the volume's structures are worked out when asked
// for, the files' contents read from the host's files. What the machine
// writes into a file goes into the host's file (within its length: a file
// does not grow); what it writes anywhere else (the FATs, a folder) is
// kept until the key comes out, and is not carried to the folder.
//
// The folder is looked at when the key goes in: files added to it later
// are seen the next time.
class UsbKey {
public:
    static constexpr int kSectorSize = 512;

    // A file or folder on the key.
    struct Entry {
        std::filesystem::path path;     // on the host
        std::string name;               // as on the host
        std::array<uint8_t, 11> shortName{};  // 8.3, as the directory holds it
        bool directory = false;
        uint32_t size = 0;              // bytes, for a file
        uint32_t firstCluster = 0;      // 0 for an empty file
        uint32_t clusters = 0;
        int parent = -1;                // its folder, in entries(); -1 for the root
        std::vector<int> children;      // a folder's, in the order they are listed
        std::vector<uint8_t> table;     // a folder's directory, made once
        uint16_t date = 0, time = 0;    // last written, as FAT has it
    };

    // False, with a reason, if the folder cannot be read.
    bool open(const std::filesystem::path& folder, std::string* error = nullptr);
    void close();
    bool present() const { return !entries_.empty(); }
    const std::filesystem::path& folder() const { return folder_; }
    uint32_t sectors() const { return totalSectors_; }

    // A sector of the key; false beyond its end or if the host's file
    // could not be read or written.
    bool read(uint32_t lba, uint8_t* out);
    bool write(uint32_t lba, const uint8_t* in);

    const std::vector<Entry>& entries() const { return entries_; }
    // The file or folder whose first cluster that is, or nullptr.
    const Entry* atCluster(uint32_t cluster) const;
    // The first file with that 8.3 name, in any folder.
    const Entry* findShort(const uint8_t* name) const;
    // A file of the root, by name, the case not minded.
    const Entry* findInRoot(const std::string& name) const;
    // The first file, in any folder, whose name starts with `start` (the
    // case not minded) and, unless it is 0, whose size is `size`.
    const Entry* findNamed(const std::string& start, uint32_t size) const;

private:
    static constexpr uint32_t kPartitionStart = 2048;
    static constexpr uint32_t kReserved = 32;
    static constexpr uint32_t kSectorsPerCluster = 8;
    static constexpr uint32_t kClusterBytes = kSectorsPerCluster * kSectorSize;

    std::filesystem::path folder_;
    std::vector<Entry> entries_;  // the root first
    struct Extent {
        uint32_t first, count;
        int entry;
    };
    std::vector<Extent> extents_;  // by first cluster
    uint32_t clusterCount_ = 0, fatSectors_ = 0, totalSectors_ = 0, usedClusters_ = 0;
    std::unordered_map<uint32_t, std::array<uint8_t, kSectorSize>> written_;  // outside the files

    void scan(int folder, int depth);
    void name(int folder);
    void allocate(int folder, uint32_t& next);
    void tabulate(int folder);
    const Extent* extentOf(uint32_t cluster) const;
    void bootSector(uint8_t* out) const;
};

}  // namespace tuxape

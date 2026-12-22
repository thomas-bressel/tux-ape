#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/fdc.h"
#include "core/usbkey.h"

namespace tuxape {

// A Gotek floppy drive emulator with HxC2001's firmware, in place of one of
// the CPC's drives: a USB key (a folder of the host's, see UsbKey) holds the
// disc images, HFE or DSK, and the drive serves one at a time, as a 3"
// drive would its disc. Its two buttons choose which, its three digits
// show the number.
//
// As the firmware has it:
// - With an HXCSDFE.CFG on the key that lists slots, the images are those
//   of the slots, slot 0 being AUTOBOOT.HFE: the HxC Manager, which is run
//   on the CPC (RUN"HXC") to fill the slots. At power on the slot last
//   chosen is served (the file says which), unless the file says not to,
//   when it is slot 0.
// - Without one, the files called DSKA0000..., DSKA0001... ("indexed"
//   mode), or else the key's images in the order of their names.
// - "Direct access": when the head is sent to track 255, the drive shows a
//   track of nine sectors there instead, through which a program reads and
//   writes the key's sectors (HxC2001's "Direct Access mode", Rev. 1.2).
//   Sector 0 takes commands and gives the drive's state, sectors 1 to 8
//   are eight sectors of the key from a base the program sets. The HxC
//   Manager reads the key's FAT32 that way and writes HXCSDFE.CFG. When the
//   head leaves track 255, the drive goes back to its image, the file read
//   again.
// - What the machine writes on an image goes back to its file (flush()),
//   an HFE file in place, as the firmware writes it.
//
// Not documented, so taken as the usual: a button steps to the previous or
// next slot that has an image, going round; both together, slot 0. The
// display shows the slot's number on three digits, "d-A" in direct access,
// "---" without a key.
class Gotek : public DriveDevice {
public:
    // In place of the drive `drive` of `fdc` (0 for A:), whose disc goes.
    Gotek(Fdc& fdc, int drive);
    // Out of it, what it served written back first.
    ~Gotek() override;
    Gotek(const Gotek&) = delete;
    Gotek& operator=(const Gotek&) = delete;

    int drive() const { return drive_; }

    // The key in its port, then the drive as just switched on with it. A
    // folder that cannot be read leaves the key that was in.
    bool insertKey(const std::filesystem::path& folder, std::string* error = nullptr);
    void removeKey();
    bool keyPresent() const { return key_.present(); }
    const std::filesystem::path& keyFolder() const { return key_.folder(); }

    // Switched on with the machine: the key's configuration read again,
    // the image it names served.
    void powerOn();

    // The buttons.
    void pressLeft();
    void pressRight();
    void pressBoth();
    // What the three digits show.
    std::string display() const;
    // The slot (or index) served, and how many there are.
    int slot() const { return slot_; }
    int slotCount() const { return static_cast<int>(images_.size()); }
    // The image served, as the key names it, and its file; empty for none.
    std::string imageName() const;
    const std::filesystem::path& servedPath() const { return servedPath_; }
    bool directAccess() const { return directAccess_; }

    // The image served written back to its file if the machine changed
    // it; false if that failed.
    bool flush();

    // DriveDevice.
    bool ready() const override { return key_.present(); }
    int lastCylinder() const override { return 255; }
    DiscTrack* ownTrack(int cylinder, int side) override;
    void headMoved(int cylinder) override;
    void reading(DiscSector& sector) override;
    void written(const DiscSector& sector) override;

    // What the status sector gives as the firmware's version.
    static constexpr const char* kFirmware = "v3.1.0.4a";

private:
    Fdc& fdc_;
    int drive_;
    UsbKey key_;

    // The configuration file, as last read; empty without one.
    std::vector<uint8_t> config_;
    std::filesystem::path configPath_;
    enum class Mode { Slots, Indexed, Names } mode_ = Mode::Names;
    // For each slot or index, the key's entry of its image, or -1.
    std::vector<int> images_;
    int slot_ = 0;

    // The image served.
    std::filesystem::path servedPath_;
    std::vector<uint8_t> servedFile_;  // as read, for an HFE written back over it
    bool servedHfe_ = false;

    // Direct access.
    bool directAccess_ = false;
    DiscTrack track_;
    uint32_t lbaBase_ = 0;
    int dataSectors_ = 8;
    bool writeEnabled_ = false;
    bool readDisabled_ = false;
    uint8_t commands_ = 0, reads_ = 0, writes_ = 0, lastStatus_ = 0;

    void readConfig();
    int entryIndex(const UsbKey::Entry* entry) const;
    void select(int slot, bool remember);
    void serve(int entry);
    void buildTrack();
    void leaveDirectAccess();
};

}  // namespace tuxape

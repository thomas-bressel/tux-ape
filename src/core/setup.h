#pragma once

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>

#include <array>
#include <string_view>
#include <vector>

#include "core/keytables.h"
#include "core/memory.h"
#include "core/dandanator.h"
#include "core/xmem.h"

namespace tuxape {

class Cpc;

enum class CpcModel { Cpc464, Cpc664, Cpc6128, Plus464, Plus6128 };

// The cards that go on the expansion port. A MotherX4 board gives four
// places for them; which place a card is in makes no difference to the
// machine.
enum class Card : uint8_t {
    None,
    Xmem,   // ACME's X-MEM: 512K of RAM and 32 ROMs in flash memory (see xmem.h)
    Xmass,  // ACME's X-MASS: an IDE disc of 512 MB (see ide.h)
    Dandanator,  // the CPC Dandanator mini: 512K of flash in 32 slots (see dandanator.h)
};
constexpr int kCardPlaces = 4;

// What is fitted to the machine: the choices of WinAPE's Memory settings.
struct MachineConfig {
    RamExpansion ram = RamExpansion::Internal;
    bool siliconDisc = false;
    // ROM images, by name as in WinAPE.ini. A name without a folder is
    // looked for in the ROM folder, with or without its ".ROM" and whatever
    // the case of its letters; anything else is the path of a file. Empty:
    // nothing in that place.
    std::string lowerRom;
    std::array<std::string, Memory::kRomSlots> upperRoms;
    bool rom32 = false;           // a ROM board of 32 slots, not 16
    bool disableAllRoms = false;  // fit none of the ROMs named above
    bool onlyLower0And7 = false;  // fit only the firmware, slot 0 and slot 7
    // A Plus machine, which takes both of WinAPE's switches, "Enable Plus
    // Features" and "Enable Cartridge": the cartridge (a CPR file, looked
    // for like a ROM image, or a path) is its firmware, and the ASIC's
    // features are there. The ROMs named above are then those of an
    // expansion board.
    std::string cartridge;
    bool cartridgeEnabled = false;
    bool plus = false;
    // TuxAPE's own, as ACE-DL: a cartridge of more than 512K, in slots
    // (see Memory::setCartridge); without it, its first 512K.
    bool largeCartridges = false;
    // TuxAPE's own: a C4CPC in the cartridge port (see c4cpc.h), in place
    // of the cartridge named above: its micro SD card, a folder, and the
    // slot its switches choose.
    bool c4cpc = false;
    std::string c4cpcCard;
    int c4cpcSwitches = 15;
    bool isPlus() const { return plus && cartridgeEnabled && (!cartridge.empty() || c4cpc); }
    // WinAPE's "Enable Multiface" and its ROM, looked for like the others;
    // with none named, "multiface2" is.
    std::string multifaceRom;
    bool multifaceEnabled = false;
    // TuxAPE's own: the cards on the expansion port, and what each needs.
    std::array<Card, kCardPlaces> cards = {};
    bool hasCard(Card card) const { return std::find(cards.begin(), cards.end(), card) != cards.end(); }
    // The X-MEM's switches, and the file its flash memory is kept in: 512K
    // as they are in the chip. Without a name it is not kept, and starts
    // erased.
    Xmem::Switches xmem;
    std::string xmemFlash;
    // The file that is the X-MASS's disc. Without a name the card has no
    // disc, and is as good as out.
    std::string xmassDisc;
    // The file the Dandanator's flash is kept in (.des, .rom: 512K as in the
    // chip), and what the machine starts on, as its two buttons say.
    std::string dandanatorFile;
    Dandanator::Boot dandanatorBoot = Dandanator::Boot::Cartridge;

    bool operator==(const MachineConfig&) const = default;
};

// The machines of WinAPE's profiles "CPC464", "CPC664" (as its help
// describes it) and "CPC6128".
MachineConfig stockMachine(CpcModel model);
// The model a configuration comes closest to, going by its firmware ROM.
CpcModel modelOf(const MachineConfig& config);
// The keyboard a model has: the Plus machines have the 6128's.
KeyboardModel keyboardModel(CpcModel model);

// Folder holding the ROM images: $TUXAPE_ROM_DIR if set, otherwise the
// "roms" folder next to the sources, the machines' own in roms/system/.
std::filesystem::path defaultRomDir();
// The user's own ROM folder, with folders of its own inside it, where a
// ROM not found in the first is looked for by its name: $TUXAPE_USER_ROM_DIR
// if set, otherwise the "roms" folder next to the sources. The two may be
// the same: dist/ has only roms/.
std::filesystem::path userRomDir();
// Folder holding the profiles (TuxAPE's .tpf, and WinAPE's .wpf it reads):
// $TUXAPE_PROFILE_DIR if set; otherwise the "profile" folder beside the ROM
// folder that $TUXAPE_ROM_DIR gives (WinAPE's "Profile" if that is what is
// there); otherwise the "profile" folder next to the sources, TuxAPE's own.
std::filesystem::path defaultProfileDir();

// The ROM images of a folder and of the folders in it, as WinAPE lists
// them: file names without their ".ROM", in alphabetical order.
std::vector<std::string> romNames(const std::filesystem::path& romDir);
// The file a ROM name stands for; an empty path if there is none. Upper
// and lower case are alike in a name, and so are a space, a dash and an
// underscore: "ParaDOS 1-2+" is PARADOS_1-2+.ROM.
std::filesystem::path findRom(std::string_view name, const std::filesystem::path& romDir);
// A ROM image as the machine has it. One kept as a file on a CPC disc, to
// be burnt from there, has AMSDOS's 128 bytes ahead of it: they are left
// out. Nothing if the file cannot be read.
std::optional<std::vector<uint8_t>> readRom(const std::filesystem::path& file);

// Fits the RAM and the ROM images. The machine is not reset: as in WinAPE,
// the firmware only finds out about new ROMs at the next reset. A ROM image
// that cannot be read leaves its place empty; the function then returns
// false, with the names of all such images in `error`.
bool applyMachine(Cpc& cpc, const MachineConfig& config, const std::filesystem::path& romDir, std::string* error);
// Writes to their files what the cards keep, where it has changed since it
// was read or last written: an X-MEM's flash memory. applyMachine does so
// itself before it takes a card out or gives it another file. False if a
// file could not be written.
bool saveCards(Cpc& cpc);

// Fits a stock machine, then cold-resets it. ROM files use WinAPE's names
// (OS6128.ROM, BASIC1-1.ROM, AMSDOS.ROM...).
// Returns false and fills `error` if a ROM image cannot be read.
bool setupStockMachine(Cpc& cpc, CpcModel model, const std::filesystem::path& romDir, std::string* error);

}  // namespace tuxape

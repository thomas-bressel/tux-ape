#pragma once

#include <cstdint>
#include <filesystem>
#include <span>
#include <string>
#include <vector>

namespace tuxape {

// The C4CPC: a cartridge for the Plus and the GX4000 that has 512K of RAM
// in place of a ROM, filled from a micro SD card by its microcontroller
// (an AVR). At power on, or when its reset button is pressed, the AVR
// loads the cartridge of the slot its four switches choose: the one CPR
// (or BIN) file of the card's folder _C4CPC/0 to _C4CPC/F. Switch n is bit
// n-1 of the slot's number. As it comes, slot 0 holds a BASIC cartridge
// and slot F the menu, CprSelect, with which the card is browsed and any
// cartridge on it started.
//
// The cartridge port has no write line: a program speaks to the AVR by
// reading. A byte is the low half of an address of &3Fxx read four times,
// in the cartridge's pages &15, &0A, &15 and &0A one after the other
// (CprSelect selects them as upper ROM, &DF95 and &DF8A, and reads &FFxx).
// The AVR answers in page &1F: its state at &3FFF (bit 7 once it has
// taken the byte; &80 done, &8C a parameter wanted, &8D busy), what it
// gives at &0000 and up. Worked out from CprSelect V1.2 (2016) and from
// the AVR's commands over USB in the card's Tools/Python3/C4Cpc.py.
class C4cpc {
public:
    static constexpr int kSlots = 16;
    static constexpr int kPageSize = 0x4000;
    static constexpr int kPages = 32;

    C4cpc();

    // The micro SD card: a folder of the host's. False, with a reason, if
    // it cannot be read.
    bool insertCard(const std::filesystem::path& folder, std::string* error = nullptr);
    void removeCard();
    const std::filesystem::path& card() const { return card_; }

    // The four switches, as the slot they choose (0 to 15).
    void setSwitches(int slot) { switches_ = slot & (kSlots - 1); }
    int switches() const { return switches_; }
    // The cartridge in a slot's folder, or an empty path.
    std::filesystem::path slotFile(int slot) const;

    // Power on, or its reset button: the switches' cartridge in its RAM.
    void powerOn();
    // Its 512K, as the cartridge port shows them.
    std::span<const uint8_t> memory() const { return ram_; }
    // The cartridge loaded last, by its file's name.
    const std::string& loaded() const { return loaded_; }

    // The Z80 has read the cartridge's page `page` at `offset` (0 to
    // &3FFF). `memory` is the cartridge's RAM as the machine reads it,
    // where the AVR answers.
    void read(int page, uint16_t offset, std::span<uint8_t> memory);
    // The AVR has put another cartridge in the RAM and restarts the
    // machine on it: true once, when it has.
    bool takeRestart();

private:
    std::filesystem::path card_;
    int switches_ = 15;
    std::vector<uint8_t> ram_;
    std::string loaded_;
    bool restart_ = false;

    // The four reads of a byte, as far as they have come.
    int knockStep_ = 0;
    uint8_t knockValue_ = 0;

    // The command being received.
    int command_ = -1;
    std::vector<uint8_t> parameters_;

    // The folder being browsed, from the card's root ("/_C4CPC/F"), and
    // what it holds: folders first, then cartridges, by name. They are
    // given in blocks of up to 250, one every 247.
    std::string folder_ = "/";
    struct Entry {
        std::string name;
        bool directory = false;
    };
    std::vector<Entry> entries_;
    int block_ = 0;
    uint8_t filter_ = 0xFF;

    void received(uint8_t byte, std::span<uint8_t> memory);
    void answer(std::span<uint8_t> memory, uint8_t status);
    bool load(const std::filesystem::path& file);
    std::filesystem::path onCard(const std::string& path) const;
    void readFolder();
    void giveBlock(std::span<uint8_t> memory);
};

}  // namespace tuxape

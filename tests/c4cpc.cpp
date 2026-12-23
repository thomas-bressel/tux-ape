// The C4CPC: its switches' cartridge loaded from its card, and its
// microcontroller spoken to as CprSelect speaks to it (a byte in four reads
// of pages &15 and &0A, the answers in page &1F): the firmware's version,
// the folder, its listing in blocks, a folder entered, a cartridge started.
//
//   c4cpc [folder]   with c4cpc/CprSelect_v102.cpr in the folder and the ROM
//                    images, the real menu is run on a 6128 Plus: it enters
//                    a folder and starts the cartridge in it.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include "check.h"
#include "core/autotype.h"
#include "core/c4cpc.h"
#include "core/cpc.h"
#include "core/files.h"
#include "core/setup.h"

namespace {

using namespace tuxape;
namespace fs = std::filesystem;

struct Folder {
    fs::path path;
    explicit Folder(const char* name)
        : path(fs::temp_directory_path()
               / (std::string("tuxape-c4cpc-") + name + "-"
                  + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        fs::create_directories(path);
    }
    ~Folder() { fs::remove_all(path); }
};

// A CPR of `pages` pages, each filled with its number plus `seed`, with
// `code` at the start of page 0.
std::vector<uint8_t> cpr(int pages, int seed, const std::vector<uint8_t>& code = {})
{
    std::vector<uint8_t> file = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'A', 'M', 'S', '!'};
    for (int page = 0; page < pages; ++page) {
        const char id[5] = {'c', 'b', static_cast<char>('0' + page / 10), static_cast<char>('0' + page % 10), 0};
        file.insert(file.end(), id, id + 4);
        file.insert(file.end(), {0x00, 0x40, 0x00, 0x00});
        std::vector<uint8_t> data(0x4000, static_cast<uint8_t>(page + seed));
        if (page == 0)
            std::copy(code.begin(), code.end(), data.begin());
        file.insert(file.end(), data.begin(), data.end());
    }
    const uint32_t size = static_cast<uint32_t>(file.size() - 8);
    for (int i = 0; i < 4; ++i)
        file[4 + static_cast<size_t>(i)] = static_cast<uint8_t>(size >> (8 * i));
    return file;
}

// The C4CPC and the cartridge's memory as the machine would read it.
struct Bench {
    C4cpc c4cpc;
    std::vector<uint8_t> memory = std::vector<uint8_t>(32 * 0x4000, 0xFF);
    const uint8_t* status() const { return &memory[0x1F * 0x4000]; }
    uint8_t answer() const { return status()[0x3FFF]; }
    void send(uint8_t byte)
    {
        for (const int page : {0x15, 0x0A, 0x15, 0x0A})
            c4cpc.read(page, static_cast<uint16_t>(0x3F00 | byte), memory);
    }
    void text(const std::string& s)
    {
        for (const char c : s)
            send(static_cast<uint8_t>(c));
        send(0);
    }
    std::string name(int entry) const { return reinterpret_cast<const char*>(status() + entry * 64 + 9); }
    int count() const { return status()[0x3F7B]; }
    int total() const { return status()[0x3F7C] | status()[0x3F7D] << 8; }
    int flags() const { return status()[0x3F7A]; }
};

void testProtocol()
{
    Folder card("card");
    const fs::path slots = card.path / "_C4CPC";
    fs::create_directories(slots / "0");
    fs::create_directories(slots / "F" / "Games" / "More");
    writeFile(slots / "0" / "basic.cpr", cpr(2, 0x10));
    writeFile(slots / "F" / "menu.cpr", cpr(1, 0x20));
    writeFile(slots / "F" / "Games" / "Alpha.cpr", cpr(3, 0x30));
    writeFile(slots / "F" / "Games" / "Beta.bin", std::vector<uint8_t>(0x4000, 0x44));
    writeFile(slots / "F" / "Games" / "notes.txt", std::vector<uint8_t>(10, 'x'));

    Bench bench;
    C4cpc& c4cpc = bench.c4cpc;
    CHECK(!c4cpc.insertCard(card.path / "nothing"));
    CHECK(c4cpc.insertCard(card.path));
    // The switches choose the slot loaded at power on.
    c4cpc.setSwitches(0);
    c4cpc.powerOn();
    CHECK(c4cpc.loaded() == "basic.cpr");
    CHECK_EQ(c4cpc.memory()[0x4000], 0x11);
    CHECK(c4cpc.slotFile(5).empty());
    c4cpc.setSwitches(15);
    c4cpc.powerOn();
    CHECK(c4cpc.loaded() == "menu.cpr");
    CHECK_EQ(c4cpc.memory()[0], 0x20);
    CHECK_EQ(c4cpc.memory()[0x4000], 0xFF);  // the rest of its RAM left as it was

    // A byte is four reads; one read elsewhere between them and it is not.
    bench.send(0x00);
    CHECK_EQ(bench.answer(), 0x80);
    bench.memory[0x1F * 0x4000 + 0x3FFF] = 0;
    for (const int page : {0x15, 0x0A, 0x03, 0x15, 0x0A})
        c4cpc.read(page, 0x3F00, bench.memory);
    CHECK_EQ(bench.answer(), 0);

    bench.send(0x08);
    CHECK(std::strcmp(reinterpret_cast<const char*>(bench.status()), "1_00_03") == 0);
    bench.send(0x40);
    CHECK_EQ(bench.status()[0x3FFE], 0);  // the end of a command: not &C7
    bench.send(0x0A);
    CHECK(std::strcmp(reinterpret_cast<const char*>(bench.status()), "/_C4CPC/F") == 0);
    bench.send(0x97);
    CHECK_EQ(bench.answer(), 0x8C);
    bench.text("/_C4CPC/F/");
    CHECK_EQ(bench.answer(), 0x80);
    bench.send(0x07);
    bench.send(0xF7);
    bench.send(0x4E);
    bench.send(0x01);
    CHECK_EQ(bench.answer(), 0x80);
    // Folders first, then cartridges; not other files.
    CHECK_EQ(bench.count(), 2);
    CHECK(bench.name(0) == "Games" && bench.status()[8] == 0x10);
    CHECK(bench.name(1) == "menu.cpr" && bench.status()[64 + 8] == 0x20);
    CHECK_EQ(bench.status()[0x3E81], 1);
    CHECK_EQ(bench.flags(), 0x04);  // a folder above, nothing before or after

    // Into a folder, a cartridge started: the machine is to restart.
    bench.send(0x81);
    CHECK_EQ(bench.answer(), 0x8C);
    bench.send(0);
    CHECK_EQ(bench.answer(), 0x80);
    CHECK(!c4cpc.takeRestart());
    bench.send(0x01);
    CHECK_EQ(bench.count(), 3);
    CHECK(bench.name(0) == "More" && bench.name(1) == "Alpha.cpr" && bench.name(2) == "Beta.bin");
    bench.send(0x81);
    bench.send(1);
    CHECK_EQ(bench.answer(), 0x81);
    CHECK(c4cpc.takeRestart());
    CHECK(!c4cpc.takeRestart());
    CHECK(c4cpc.loaded() == "Alpha.cpr");
    CHECK_EQ(c4cpc.memory()[0], 0x30);
    CHECK_EQ(c4cpc.memory()[2 * 0x4000], 0x32);
    // A BIN file from its start.
    bench.send(0x81);
    bench.send(2);
    CHECK(c4cpc.takeRestart() && c4cpc.memory()[0] == 0x44);
    // Up a folder.
    bench.send(0x09);
    bench.send(0x01);
    CHECK(bench.name(0) == "Games");
    bench.send(0x09);
    bench.send(0x09);
    bench.send(0x09);
    bench.send(0x01);
    CHECK_EQ(bench.flags() & 0x04, 0);  // the root: nothing above
    CHECK(bench.name(0) == "_C4CPC");

    // A folder of 300: blocks of 250, one every 247.
    Folder many("many");
    fs::create_directories(many.path / "_C4CPC" / "F");
    for (int i = 0; i < 300; ++i) {
        char name[32];
        std::snprintf(name, sizeof name, "game%03d.cpr", i);
        writeFile(many.path / "_C4CPC" / "F" / name, std::vector<uint8_t>(16, 0));
    }
    Bench big;
    CHECK(big.c4cpc.insertCard(many.path));
    big.c4cpc.powerOn();
    big.send(0x01);
    CHECK_EQ(big.count(), 250);
    CHECK_EQ(big.total(), 300);
    CHECK_EQ(big.flags() & 3, 0x01);  // more after
    big.send(0x02);
    CHECK_EQ(big.answer(), 0x80);
    CHECK_EQ(big.count(), 53);
    CHECK(big.name(0) == "game247.cpr");
    CHECK_EQ(big.flags() & 3, 0x02);  // more before
    big.send(0x02);
    CHECK_EQ(big.answer(), 0x8F);
    big.send(0x03);
    CHECK(big.name(0) == "game000.cpr");
}

// The real menu, on a 6128 Plus: the second fire button (the CPC's main
// one, a Plus pad's button 1) enters Games, then starts the cartridge in
// it, which writes &AA at &8000 and stops.
bool testMenu(const fs::path& roms)
{
    const auto menu = readFile(roms / "c4cpc" / "CprSelect_v102.cpr");
    Cpc cpc;
    if (!menu || !setupStockMachine(cpc, CpcModel::Plus6128, defaultRomDir(), nullptr)) {
        std::printf("CprSelect or the ROM images not found: the menu was not run\n");
        return false;
    }
    Folder card("menu");
    fs::create_directories(card.path / "_C4CPC" / "F" / "Games");
    writeFile(card.path / "_C4CPC" / "F" / "CprSelect_v102.cpr", *menu);
    writeFile(card.path / "_C4CPC" / "F" / "Games" / "Marker.cpr",
              cpr(1, 0, {0xF3, 0x3E, 0xAA, 0x32, 0x00, 0x80, 0x18, 0xFE}));
    cpc.fitC4cpc(true);
    CHECK(cpc.c4cpc()->insertCard(card.path));
    cpc.c4cpc()->setSwitches(15);
    cpc.startC4cpc();
    CHECK(cpc.c4cpc()->loaded() == "CprSelect_v102.cpr");
    AutoType keys(cpc.keyboard());
    auto run = [&](const char* text, int seconds) {
        if (text)
            keys.type(text);
        for (int frame = 0; frame < 50 * seconds; ++frame) {
            keys.frame();
            cpc.runFrame();
        }
    };
    run(nullptr, 4);
    run("~FIRE2~", 3);
    run("~FIRE2~", 3);
    CHECK(cpc.c4cpc()->loaded() == "Marker.cpr");
    CHECK_EQ(cpc.memory().read(0x8000), 0xAA);
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    testProtocol();
    const bool menu = argc > 1 && testMenu(argv[1]);
    const int result = checkSummary("c4cpc");
    return result != 0 || argc < 2 ? result : menu ? 0 : 77;
}

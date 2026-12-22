// A Gotek with HxC's firmware: the USB key made from a folder is a FAT32
// key sector for sector, the slots of HXCSDFE.CFG are served and chosen
// with the buttons, "direct access" on track 255 reads and writes the key,
// and an image written by the machine goes back to its file.
//
//   gotek [folder]   with hxc/AUTOBOOT.HFE in the folder (the HxC Manager,
//                    from a key of the user's) and the ROM images, the
//                    manager itself is run: it lists the key, puts an
//                    image in a slot, the drive serves it.

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <tuple>
#include <vector>

#include "check.h"
#include "core/autotype.h"
#include "core/cpc.h"
#include "core/disc.h"
#include "core/discfiles.h"
#include "core/files.h"
#include "core/gotek.h"
#include "core/screen_text.h"
#include "core/setup.h"
#include "core/usbkey.h"

namespace {

using namespace tuxape;
namespace fs = std::filesystem;

uint32_t le32(const uint8_t* p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24;
}

// A folder of its own for each part, gone at the end.
struct Folder {
    fs::path path;
    explicit Folder(const char* name)
        : path(fs::temp_directory_path() / (std::string("tuxape-gotek-") + name + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
    {
        fs::remove_all(path);
        fs::create_directories(path);
    }
    ~Folder() { fs::remove_all(path); }
};

std::vector<uint8_t> pattern(size_t size, int seed)
{
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0; i < size; ++i)
        bytes[i] = static_cast<uint8_t>(i * 13 + static_cast<size_t>(seed) * 71 + (i >> 9));
    return bytes;
}

// A disc with one file on it, as a DSK file or an HFE one.
std::vector<uint8_t> discWith(const char* file, uint8_t fill, bool hfe)
{
    Disc disc;
    disc.format(defaultDiscFormat());
    DiscFiles files(disc);
    AmsdosHeader header;
    header.type = 2;
    header.loadAddress = 0x4000;
    header.length = 1000;
    std::vector<uint8_t> bytes = makeAmsdosHeader(file, header);
    bytes.insert(bytes.end(), 1000, fill);
    files.write(file, bytes);
    return hfe ? disc.toHfe() : disc.toDsk();
}

// A FAT32 volume read as an 8-bit program reads it, sector by sector.
struct Reader {
    UsbKey& key;
    uint32_t start = 0, fatStart = 0, dataStart = 0, perCluster = 0;
    explicit Reader(UsbKey& k)
        : key(k)
    {
        uint8_t s[512];
        key.read(0, s);
        start = le32(s + 0x1C6);
        key.read(start, s);
        perCluster = s[13];
        fatStart = start + (s[14] | s[15] << 8);
        dataStart = fatStart + s[16] * le32(s + 36);
    }
    uint32_t next(uint32_t cluster)
    {
        uint8_t s[512];
        key.read(fatStart + cluster / 128, s);
        return le32(s + (cluster % 128) * 4) & 0x0FFFFFFF;
    }
    std::vector<uint8_t> chain(uint32_t cluster, size_t size)
    {
        std::vector<uint8_t> out;
        while (cluster >= 2 && cluster < 0x0FFFFFF8 && out.size() < size) {
            for (uint32_t i = 0; i < perCluster; ++i) {
                uint8_t s[512];
                key.read(dataStart + (cluster - 2) * perCluster + i, s);
                out.insert(out.end(), s, s + 512);
            }
            cluster = next(cluster);
        }
        out.resize(std::min(out.size(), size));
        return out;
    }
    // A folder's names, long ones put together: name -> (cluster, size).
    std::map<std::string, std::pair<uint32_t, uint32_t>> list(uint32_t cluster)
    {
        std::map<std::string, std::pair<uint32_t, uint32_t>> names;
        const std::vector<uint8_t> table = chain(cluster, 1 << 20);
        std::string longName;
        for (size_t at = 0; at + 32 <= table.size() && table[at] != 0; at += 32) {
            const uint8_t* e = &table[at];
            if (e[11] == 0x0F) {
                std::string piece;
                for (const int place : {1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30}) {
                    const uint16_t c = static_cast<uint16_t>(e[place] | e[place + 1] << 8);
                    if (c == 0 || c == 0xFFFF)
                        break;
                    piece.push_back(static_cast<char>(c));
                }
                longName = piece + longName;
                continue;
            }
            if (e[11] & 0x08)
                continue;
            std::string name = longName;
            if (name.empty()) {
                for (int i = 0; i < 8 && e[i] != ' '; ++i)
                    name.push_back(static_cast<char>(e[i]));
                if (e[8] != ' ')
                    name += "." + std::string(reinterpret_cast<const char*>(e + 8), 3);
                while (!name.empty() && name.back() == ' ')
                    name.pop_back();
            }
            longName.clear();
            names[name] = {static_cast<uint32_t>(e[26] | e[27] << 8 | e[20] << 16 | e[21] << 24), le32(e + 28)};
        }
        return names;
    }
};

void testKey()
{
    Folder folder("key");
    const std::vector<uint8_t> hello = pattern(1000, 1), longOne = pattern(9000, 2), inner = pattern(5000, 3);
    writeFile(folder.path / "HELLO.TXT", hello);
    writeFile(folder.path / "a long name file.dsk", longOne);
    fs::create_directories(folder.path / "Sub");
    writeFile(folder.path / "Sub" / "inner.hfe", inner);

    UsbKey key;
    CHECK(key.open(folder.path));
    uint8_t s[512];
    // A partition table, one FAT32 partition by LBA.
    CHECK(key.read(0, s));
    CHECK(s[510] == 0x55 && s[511] == 0xAA);
    CHECK_EQ(s[0x1C2], 0x0C);
    Reader reader(key);
    CHECK_EQ(reader.start, 2048u);
    CHECK(key.read(reader.start, s));
    CHECK(std::memcmp(s + 82, "FAT32   ", 8) == 0);
    CHECK_EQ(s[11] | s[12] << 8, 512);
    CHECK_EQ(le32(s + 44), 2u);
    // Clusters enough for FAT32 to be told from FAT16.
    CHECK((key.sectors() - reader.dataStart) / reader.perCluster >= 65525u);

    auto root = reader.list(2);
    CHECK(root.count("HELLO.TXT") && root.count("a long name file.dsk") && root.count("Sub"));
    CHECK(reader.chain(root["a long name file.dsk"].first, root["a long name file.dsk"].second) == longOne);
    CHECK(reader.chain(root["HELLO.TXT"].first, 1000) == hello);
    auto sub = reader.list(root["Sub"].first);
    CHECK(sub.count("inner.hfe") && sub.count(".") && sub.count(".."));
    CHECK(reader.chain(sub["inner.hfe"].first, 5000) == inner);
    const UsbKey::Entry* found = key.findInRoot("hello.txt");
    CHECK(found && found->firstCluster == root["HELLO.TXT"].first);
    CHECK(key.atCluster(sub["inner.hfe"].first) && key.atCluster(sub["inner.hfe"].first)->name == "inner.hfe");

    // A sector written into a file goes into the host's file; one written
    // elsewhere stays with the key, the files untouched.
    const uint32_t first = reader.dataStart + (root["HELLO.TXT"].first - 2) * reader.perCluster;
    std::vector<uint8_t> sector(512, 0xA5);
    CHECK(key.write(first, sector.data()));
    std::vector<uint8_t> expected = hello;
    std::fill_n(expected.begin(), 512, 0xA5);
    CHECK(readFile(folder.path / "HELLO.TXT") == expected);
    CHECK(key.write(reader.fatStart + 3, sector.data()));
    CHECK(key.read(reader.fatStart + 3, s) && s[100] == 0xA5);
    CHECK(readFile(folder.path / "a long name file.dsk") == longOne);
    CHECK(!key.read(key.sectors(), s));
}

// The configuration file with slots, as the HxC Manager V3 writes them:
// the cluster, the size and the long name, the 8.3 name left out.
std::vector<uint8_t> config(int slots, int index, const std::vector<std::tuple<int, uint32_t, uint32_t, std::string>>& entries)
{
    std::vector<uint8_t> cfg(8192, 0);
    std::memcpy(cfg.data(), "HXCFECFGV1.0", 12);
    cfg[0x16] = static_cast<uint8_t>(slots);
    cfg[0x17] = static_cast<uint8_t>(index);
    for (const auto& [slot, cluster, size, name] : entries) {
        uint8_t* e = &cfg[0x400 + static_cast<size_t>(slot) * 0x80];
        for (int i = 0; i < 4; ++i) {
            e[13 + i] = static_cast<uint8_t>(cluster >> (8 * i));
            e[17 + i] = static_cast<uint8_t>(size >> (8 * i));
        }
        std::memcpy(e + 21, name.data(), std::min<size_t>(name.size(), 16));
    }
    return cfg;
}

const DiscSector* firstSector(Fdc& fdc)
{
    const Disc* disc = fdc.drive(0).disc.get();
    const DiscTrack* track = disc ? disc->track(0, 0) : nullptr;
    return track && !track->sectors.empty() ? &track->sectors[0] : nullptr;
}

void testFirmware()
{
    Folder folder("firmware");
    writeFile(folder.path / "AUTOBOOT.HFE", discWith("HXC", 0x10, true));
    const std::vector<uint8_t> game = discWith("GAME.BIN", 0x20, false);
    const std::vector<uint8_t> other = discWith("OTHER.BIN", 0x30, true);
    writeFile(folder.path / "GAME.DSK", game);
    writeFile(folder.path / "Other game.hfe", other);
    // The clusters the key gives its files: a configuration of the same
    // size first, so that the key is laid out the same.
    writeFile(folder.path / "HXCSDFE.CFG", config(4, 0, {}));
    UsbKey probe;
    CHECK(probe.open(folder.path));
    const uint32_t gameCluster = probe.findInRoot("GAME.DSK")->firstCluster;
    // Slot 1: GAME.DSK by its cluster. Slot 3: the HFE by its name only,
    // its cluster wrong (the key was written since). Slot 2 empty.
    writeFile(folder.path / "HXCSDFE.CFG", config(4, 1, {{1, gameCluster, static_cast<uint32_t>(game.size()), "GAME.DSK"},
                                                         {3, 9999, static_cast<uint32_t>(other.size()), "Other game.hfe"}}));

    Fdc fdc;
    fdc.drive(0).disc = std::make_unique<Disc>();
    {
        Gotek gotek(fdc, 0);
        CHECK(!fdc.drive(0).disc);  // the 3" drive's disc went with it
        CHECK(gotek.display() == "---");
        CHECK(gotek.insertKey(folder.path));
        // At power on, the slot last chosen.
        CHECK_EQ(gotek.slotCount(), 4);
        CHECK(gotek.display() == "001");
        CHECK(gotek.imageName() == "GAME.DSK");
        CHECK(firstSector(fdc) != nullptr);
        // The buttons go round the slots that have an image.
        gotek.pressRight();
        CHECK(gotek.display() == "003");
        CHECK(gotek.imageName() == "Other game.hfe");
        gotek.pressRight();
        CHECK(gotek.display() == "000");
        CHECK(gotek.imageName() == "AUTOBOOT.HFE");
        gotek.pressLeft();
        CHECK(gotek.display() == "003");
        // The slot chosen is kept in the file.
        CHECK_EQ((*readFile(folder.path / "HXCSDFE.CFG"))[0x17], 3);
        gotek.pressBoth();
        CHECK(gotek.display() == "000");

        // Direct access: the head on track 255, the drive's own track.
        gotek.headMoved(255);
        CHECK(gotek.directAccess());
        CHECK(gotek.display() == "d-A");
        DiscTrack* track = gotek.ownTrack(255, 0);
        CHECK(track && track->sectors.size() == 9 && track->sectors[3].c == 255 && track->sectors[3].r == 3);
        CHECK(!gotek.ownTrack(255, 1) && !gotek.ownTrack(254, 0));
        if (!track)
            return;
        auto command = [&](uint8_t code, std::initializer_list<uint8_t> parameters) {
            DiscSector sector = track->sectors[0];
            sector.data.assign(512, 0);
            std::memcpy(sector.data.data(), "HxCFEDA", 8);
            sector.data[8] = code;
            size_t i = 9;
            for (const uint8_t p : parameters)
                sector.data[i++] = p;
            gotek.written(sector);
        };
        // The key's boot sector, at 2048, through sector 1.
        command(1, {0x00, 0x08, 0x00, 0x00, 0xA5, 0});
        DiscSector& status = track->sectors[0];
        gotek.reading(status);
        CHECK(std::memcmp(status.data.data(), "HxCFEDA", 8) == 0);
        CHECK(std::strcmp(reinterpret_cast<const char*>(status.data.data() + 8), Gotek::kFirmware) == 0);
        CHECK_EQ(le32(status.data.data() + 20), 2048u);
        CHECK_EQ(status.data[24], 1);  // commands
        CHECK_EQ(status.data[27], 0);  // the last one went well
        CHECK_EQ(status.data[33], 8);  // data sectors
        gotek.reading(track->sectors[1]);
        CHECK(std::memcmp(track->sectors[1].data.data() + 82, "FAT32   ", 8) == 0);
        // A sector of GAME.DSK written through it reaches the file.
        Reader reader(probe);
        const uint32_t lba = reader.dataStart + (gameCluster - 2) * reader.perCluster;
        command(1, {static_cast<uint8_t>(lba), static_cast<uint8_t>(lba >> 8), static_cast<uint8_t>(lba >> 16),
                    static_cast<uint8_t>(lba >> 24), 0xA5, 0});
        DiscSector data = track->sectors[2];
        data.data = pattern(512, 9);
        gotek.written(data);
        CHECK(std::equal(data.data.begin(), data.data.end(), readFile(folder.path / "GAME.DSK")->begin() + 512));
        // Without A5 or 5A, writes do not go through.
        command(1, {static_cast<uint8_t>(lba), static_cast<uint8_t>(lba >> 8), static_cast<uint8_t>(lba >> 16),
                    static_cast<uint8_t>(lba >> 24), 0x00, 0});
        data.data = pattern(512, 10);
        gotek.written(data);
        CHECK(!std::equal(data.data.begin(), data.data.end(), readFile(folder.path / "GAME.DSK")->begin() + 512));
        // A wrong signature is refused.
        DiscSector bad = track->sectors[0];
        bad.data.assign(512, 0);
        gotek.written(bad);
        gotek.reading(status);
        CHECK_EQ(status.data[27], 1);
        // Choosing an image from the CPC.
        command(4, {1, 0});
        CHECK_EQ(gotek.slot(), 1);
        // The head taken off track 255: the image again.
        command(2, {0, 0});
        CHECK(!gotek.directAccess());
        CHECK_EQ(fdc.drive(0).cylinder, 0);
        CHECK(gotek.display() == "001");
        CHECK(gotek.imageName() == "GAME.DSK");

        // What the machine writes on the image goes back to its file.
        DiscSector* sector = fdc.drive(0).disc->track(5, 0) ? &fdc.drive(0).disc->track(5, 0)->sectors[0] : nullptr;
        CHECK(sector != nullptr);
        if (sector) {
            sector->data.assign(512, 0x77);
            fdc.drive(0).disc->modified = true;
        }
        CHECK(gotek.flush());
        const auto back = Disc::fromDsk(*readFile(folder.path / "GAME.DSK"));
        CHECK(back && back->track(5, 0)->sectors[0].data == std::vector<uint8_t>(512, 0x77));
        // An HFE image, in place: its size kept.
        gotek.pressRight();
        CHECK(gotek.imageName() == "Other game.hfe");
        fdc.drive(0).disc->track(7, 0)->sectors[2].data.assign(512, 0x66);
        fdc.drive(0).disc->modified = true;
        CHECK(gotek.flush());
        const auto hfe = readFile(folder.path / "Other game.hfe");
        CHECK_EQ(hfe->size(), other.size());
        const auto read = Disc::fromHfe(*hfe);
        CHECK(read && read->track(7, 0)->sectors[2].data == std::vector<uint8_t>(512, 0x66));
    }
    // Taken out: a 3" drive again.
    CHECK(fdc.drive(0).device == nullptr);

    // Without a configuration: the DSKA files by their numbers.
    Folder indexed("indexed");
    writeFile(indexed.path / "DSKA0000.HFE", discWith("ZERO", 1, true));
    writeFile(indexed.path / "DSKA0002_second.dsk", discWith("TWO", 2, false));
    writeFile(indexed.path / "notes.txt", pattern(10, 1));
    Fdc other2;
    Gotek gotek(other2, 1);
    CHECK(gotek.insertKey(indexed.path));
    CHECK_EQ(gotek.slotCount(), 3);
    CHECK(gotek.imageName() == "DSKA0000.HFE");
    gotek.pressRight();
    CHECK(gotek.display() == "002");
    CHECK(gotek.imageName() == "DSKA0002_second.dsk");
    CHECK(other2.drive(1).disc != nullptr);
    gotek.removeKey();
    CHECK(!other2.drive(1).disc);
    CHECK(gotek.display() == "---");
}

// The HxC Manager itself, on a 6128 whose drive A is the Gotek: it lists
// the key, an image is put in slot 1 and saved, and the drive's button
// then serves it.
bool testManager(const fs::path& roms)
{
    const auto manager = readFile(roms / "hxc" / "AUTOBOOT.HFE");
    const auto cfg = readFile(roms / "hxc" / "HXCSDFE.CFG");
    Cpc cpc;
    if (!manager || !cfg || !setupStockMachine(cpc, CpcModel::Cpc6128, defaultRomDir(), nullptr)) {
        std::printf("the HxC Manager or the ROM images not found: it was not run\n");
        return false;
    }
    Folder folder("manager");
    writeFile(folder.path / "AUTOBOOT.HFE", *manager);
    writeFile(folder.path / "HXCSDFE.CFG", *cfg);
    writeFile(folder.path / "TESTDISC.HFE", discWith("PICKED.BIN", 0x44, true));
    cpc.fitGotek(0);
    CHECK(cpc.gotek()->insertKey(folder.path));
    CHECK(cpc.gotek()->imageName() == "AUTOBOOT.HFE");
    AutoType keys(cpc.keyboard());
    auto run = [&](const char* text, int seconds) {
        if (text)
            keys.type(text);
        bool sawDirectAccess = false;
        for (int frame = 0; frame < 50 * seconds; ++frame) {
            keys.frame();
            cpc.runFrame();
            sawDirectAccess = sawDirectAccess || cpc.gotek()->directAccess();
        }
        return sawDirectAccess;
    };
    run(nullptr, 3);
    CHECK(run("run\"hxc\n", 15));
    // Down to TESTDISC.HFE, into slot 1; ESC, and Y to save.
    run("~DOWN~~RETURN~", 8);
    run("~ESC~", 4);
    run("y", 6);
    CHECK(!cpc.gotek()->directAccess());
    CHECK_EQ(cpc.fdc().drive(0).cylinder, 0);
    const auto written = readFile(folder.path / "HXCSDFE.CFG");
    CHECK(written && std::strncmp(reinterpret_cast<const char*>(&(*written)[0x480 + 21]), "TESTDISC.HFE", 12) == 0);
    cpc.gotek()->pressRight();
    CHECK(cpc.gotek()->display() == "001");
    CHECK(cpc.gotek()->imageName() == "TESTDISC.HFE");
    run("cat\n", 5);
    CHECK(readScreenText(cpc).find("PICKED") != std::string::npos);
    return true;
}

}  // namespace

int main(int argc, char* argv[])
{
    testKey();
    testFirmware();
    const bool manager = argc > 1 && testManager(argv[1]);
    const int result = checkSummary("gotek");
    return result != 0 || argc < 2 ? result : manager ? 0 : 77;
}

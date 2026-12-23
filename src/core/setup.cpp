#include "core/setup.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include "core/cartridge.h"
#include "core/cpc.h"
#include "core/discfiles.h"
#include "core/files.h"

namespace tuxape {

std::filesystem::path defaultRomDir()
{
    if (const char* dir = std::getenv("TUXAPE_ROM_DIR"); dir && *dir)
        return dir;
    return TUXAPE_DEV_ROM_DIR;
}

std::filesystem::path userRomDir()
{
    if (const char* dir = std::getenv("TUXAPE_USER_ROM_DIR"); dir && *dir)
        return dir;
    return TUXAPE_DEV_USER_ROM_DIR;
}

std::filesystem::path defaultProfileDir()
{
    if (const char* dir = std::getenv("TUXAPE_PROFILE_DIR"); dir && *dir)
        return dir;
    // A ROM folder given: the profiles beside it, in profile/, or in
    // WinAPE's Profile/ if that is what is there.
    if (const char* dir = std::getenv("TUXAPE_ROM_DIR"); dir && *dir) {
        const std::filesystem::path parent = std::filesystem::path(dir).parent_path();
        std::error_code ignored;
        return std::filesystem::is_directory(parent / "profile", ignored) || !std::filesystem::is_directory(parent / "Profile", ignored)
                   ? parent / "profile"
                   : parent / "Profile";
    }
    return TUXAPE_DEV_PROFILE_DIR;
}

namespace {

std::string lowered(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

bool isRomFile(const std::filesystem::path& path)
{
    return lowered(path.extension().string()) == ".rom";
}

// A ROM's name as names are compared: upper and lower case alike, and a
// space, a dash or an underscore alike between its parts. WinAPE's
// profiles ask for "ParaDOS 1-2+", which roms/ has as PARADOS_1-2+.ROM.
std::string comparable(std::string_view name)
{
    std::string out = lowered(name);
    for (char& c : out)
        if (c == ' ' || c == '-')
            c = '_';
    return out;
}

}  // namespace

MachineConfig stockMachine(CpcModel model)
{
    MachineConfig config;
    switch (model) {
    case CpcModel::Cpc464:
        config.ram = RamExpansion::None;
        config.lowerRom = "OS464";
        config.upperRoms[0] = "BASIC1-0";
        break;
    case CpcModel::Cpc664:
        config.ram = RamExpansion::None;
        config.lowerRom = "OS664";
        config.upperRoms[0] = "BASIC664";
        config.upperRoms[7] = "AMSDOS";
        break;
    case CpcModel::Cpc6128:
        config.ram = RamExpansion::Internal;
        config.lowerRom = "OS6128";
        config.upperRoms[0] = "BASIC1-1";
        config.upperRoms[7] = "AMSDOS";
        break;
    case CpcModel::Plus464:
        config.ram = RamExpansion::None;
        config.cartridge = "CPC_PLUS.CPR";
        config.cartridgeEnabled = config.plus = true;
        break;
    case CpcModel::Plus6128:
        config.ram = RamExpansion::Internal;
        config.cartridge = "CPC_PLUS.CPR";
        config.cartridgeEnabled = config.plus = true;
        break;
    }
    return config;
}

CpcModel modelOf(const MachineConfig& config)
{
    if (config.isPlus())
        return config.ram == RamExpansion::None ? CpcModel::Plus464 : CpcModel::Plus6128;
    const std::string firmware = lowered(std::filesystem::path(config.lowerRom).stem().string());
    if (firmware.find("464") != std::string::npos)
        return CpcModel::Cpc464;
    if (firmware.find("664") != std::string::npos)
        return CpcModel::Cpc664;
    return CpcModel::Cpc6128;
}

KeyboardModel keyboardModel(CpcModel model)
{
    switch (model) {
    case CpcModel::Cpc464: return KeyboardModel::Cpc464;
    case CpcModel::Cpc664: return KeyboardModel::Cpc664;
    case CpcModel::Cpc6128:
    case CpcModel::Plus464:
    case CpcModel::Plus6128: break;
    }
    return KeyboardModel::Cpc6128;
}

std::vector<std::string> romNames(const std::filesystem::path& romDir)
{
    std::vector<std::string> names;
    std::error_code ignored;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(romDir, ignored))
        if (entry.is_regular_file(ignored) && isRomFile(entry.path()))
            names.push_back(entry.path().stem().string());
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        const std::string la = lowered(a), lb = lowered(b);
        return la != lb ? la < lb : a < b;
    });
    return names;
}

std::filesystem::path findRom(std::string_view name, const std::filesystem::path& romDir)
{
    if (name.empty())
        return {};
    std::error_code ignored;
    const std::filesystem::path given(name);
    if (given.has_parent_path() || name.find('\\') != std::string_view::npos)
        return std::filesystem::is_regular_file(given, ignored) ? given : std::filesystem::path();

    // WinAPE.ini comes from a file system that does not tell upper case
    // from lower: "cpc_plus" there is CPC_PLUS.ROM here.
    const std::string wanted = comparable(name);
    std::filesystem::path found;
    // The ROM folder and the folders in it: roms/ has the machines' own in
    // system/.
    for (const auto& entry : std::filesystem::recursive_directory_iterator(romDir, ignored)) {
        if (!entry.is_regular_file(ignored))
            continue;
        const std::filesystem::path& file = entry.path();
        if (comparable(file.filename().string()) == wanted)
            return file;  // the name as given, extension and all
        if (isRomFile(file) && comparable(file.stem().string()) == wanted)
            found = file;
    }
    if (!found.empty())
        return found;
    // Not there: the user's own folder, and the folders in it.
    for (const auto& entry : std::filesystem::recursive_directory_iterator(userRomDir(), ignored)) {
        if (!entry.is_regular_file(ignored))
            continue;
        const std::filesystem::path& file = entry.path();
        if (comparable(file.filename().string()) == wanted)
            return file;
        if (found.empty() && isRomFile(file) && comparable(file.stem().string()) == wanted)
            found = file;
    }
    return found;
}

std::optional<std::vector<uint8_t>> readRom(const std::filesystem::path& file)
{
    auto image = readFile(file);
    // The header says how long the file after it is: taken for one only
    // when that is so.
    constexpr size_t kHeader = 128;
    if (image)
        if (const auto header = amsdosHeader(*image);
            header && static_cast<size_t>(header->length) == image->size() - kHeader)
            image->erase(image->begin(), image->begin() + kHeader);
    return image;
}

bool applyMachine(Cpc& cpc, const MachineConfig& config, const std::filesystem::path& romDir, std::string* error)
{
    std::string missing;
    auto load = [&](const std::string& name) -> std::vector<uint8_t> {
        if (name.empty())
            return {};
        const std::filesystem::path file = findRom(name, romDir);
        auto image = file.empty() ? std::nullopt : readRom(file);
        if (!image) {
            if (!missing.empty())
                missing += ", ";
            missing += file.empty() ? name : file.string();
            return {};
        }
        return std::move(*image);
    };

    // The X-MEM first: its RAM is fitted with the rest. What its flash
    // memory holds is read from its file when the card is put in, or given
    // another file; what it held before goes to the file it had.
    const bool xmem = config.hasCard(Card::Xmem);
    if (cpc.xmem() && (!xmem || cpc.xmemFile() != config.xmemFlash))
        saveCards(cpc);
    if (xmem && (!cpc.xmem() || cpc.xmemFile() != config.xmemFlash)) {
        cpc.fitXmem(true, config.xmemFlash);
        const auto flash = config.xmemFlash.empty() ? std::nullopt : readFile(config.xmemFlash);
        cpc.xmem()->setFlash(flash ? std::span<const uint8_t>(*flash) : std::span<const uint8_t>());
    } else if (!xmem) {
        cpc.fitXmem(false);
    }
    if (xmem)
        cpc.xmem()->setSwitches(config.xmem);
    const uint8_t cardBanks = xmem ? cpc.xmem()->ramBanks() : 0;
    // The Dandanator the same way: its flash read from its file when it is
    // put in or given another, kept in the one it had before.
    const bool dandanator = config.hasCard(Card::Dandanator);
    if (cpc.dandanator() && (!dandanator || cpc.dandanatorFile() != config.dandanatorFile))
        saveCards(cpc);
    if (dandanator && (!cpc.dandanator() || cpc.dandanatorFile() != config.dandanatorFile)) {
        cpc.fitDandanator(true, config.dandanatorFile);
        const auto flash = config.dandanatorFile.empty() ? std::nullopt : readFile(config.dandanatorFile);
        cpc.dandanator()->setFlash(flash ? std::span<const uint8_t>(*flash) : std::span<const uint8_t>());
    } else if (!dandanator) {
        cpc.fitDandanator(false);
    }
    // With no cartridge chosen, its flash is blank: the machine would loop
    // on RST &38 for ever. It starts on its own ROMs instead.
    if (dandanator)
        cpc.dandanator()->setBoot(config.dandanatorFile.empty() ? Dandanator::Boot::Machine : config.dandanatorBoot);
    cpc.fitIde(config.hasCard(Card::Xmass) ? config.xmassDisc : std::string());

    Memory& memory = cpc.memory();
    if (memory.ramExpansion() != config.ram || memory.siliconDisc() != config.siliconDisc
        || memory.cardBanks() != cardBanks)
        memory.setRam(config.ram, config.siliconDisc, cardBanks);
    memory.setRomSlotLimit(config.rom32 ? 32 : 16);
    memory.setLowerRom(config.disableAllRoms ? std::vector<uint8_t>() : load(config.lowerRom));
    for (int slot = 0; slot < Memory::kRomSlots; ++slot) {
        const bool fitted = !config.disableAllRoms && (config.rom32 || slot < 16)
                            && (!config.onlyLower0And7 || slot == 0 || slot == 7);
        std::vector<uint8_t> image = fitted ? load(config.upperRoms[static_cast<size_t>(slot)]) : std::vector<uint8_t>();
        // A file of 32K is a firmware followed by its BASIC: named for the
        // lower ROM it gives the first, named for a slot the second.
        if (image.size() == 2 * Memory::kBankSize)
            image.erase(image.begin(), image.begin() + Memory::kBankSize);
        memory.setUpperRom(slot, image);
    }

    // The Multiface II.
    cpc.setMultiface(config.multifaceEnabled ? load(config.multifaceRom.empty() ? "multiface2" : config.multifaceRom)
                                             : std::vector<uint8_t>());

    // A Plus: the cartridge. The 464 Plus has no disc drive, and so no
    // AMSDOS in its ROM 7.
    std::optional<Cartridge> cartridge;
    if (config.isPlus() && config.c4cpc) {
        // A C4CPC: its RAM is the cartridge, what its switches choose
        // loaded when it is put in or its card changes, and at power on.
        const bool fresh = !cpc.c4cpc() || cpc.c4cpc()->card() != std::filesystem::path(config.c4cpcCard);
        cpc.fitC4cpc(true);
        C4cpc& c4cpc = *cpc.c4cpc();
        c4cpc.setSwitches(config.c4cpcSwitches);
        if (fresh) {
            c4cpc.removeCard();
            if (!config.c4cpcCard.empty() && !c4cpc.insertCard(config.c4cpcCard))
                missing += (missing.empty() ? "" : ", ") + config.c4cpcCard;
            c4cpc.powerOn();
            cartridge.emplace();
            cartridge->data.assign(c4cpc.memory().begin(), c4cpc.memory().end());
        }
    } else {
        cpc.fitC4cpc(false);
    }
    if (config.isPlus() && !config.c4cpc) {
        std::filesystem::path file = findRom(config.cartridge, romDir);
        if (file.empty())
            file = findRom(config.cartridge + ".cpr", romDir);
        const auto image = file.empty() ? std::nullopt : readFile(file);
        cartridge = image ? Cartridge::parseCpr(*image) : std::nullopt;
        if (!cartridge)
            missing += (missing.empty() ? "" : ", ") + (file.empty() ? config.cartridge : file.string());
    }
    // On both Plus machines the ASIC shows the cartridge's AMSDOS as ROM 7:
    // the system cartridge's own code, its menu and Burnin' Rubber's start,
    // is called there (&C072), on the 464 Plus too. That machine has no disc
    // controller (CPCWiki: its board is the 6128 Plus's, with the
    // components left out); a disc interface plugged into it uses that
    // AMSDOS.
    if (!(config.isPlus() && config.c4cpc) || cartridge)
        cpc.setCartridge(cartridge ? &*cartridge : nullptr, true, config.largeCartridges && !config.c4cpc);
    cpc.setDiscInterface(!(config.isPlus() && config.ram == RamExpansion::None));

    if (missing.empty())
        return true;
    if (error)
        *error = "cannot read ROM image " + missing;
    return false;
}

bool saveCards(Cpc& cpc)
{
    const auto keep = [](const std::string& name, std::span<const uint8_t> flash) {
        std::error_code ignored;
        const std::filesystem::path file(name);
        if (file.has_parent_path())
            std::filesystem::create_directories(file.parent_path(), ignored);
        return writeFile(file, flash);
    };
    bool ok = true;
    if (Xmem* xmem = cpc.xmem(); xmem && xmem->changed() && !cpc.xmemFile().empty()) {
        if (keep(cpc.xmemFile(), xmem->flash()))
            xmem->clearChanged();
        else
            ok = false;
    }
    // What a Gotek's image was given, to its file on the key.
    if (Gotek* gotek = cpc.gotek(); gotek && !gotek->flush())
        ok = false;
    // A Dandanator's flash written by the machine (a romset's own writer).
    if (Dandanator* cart = cpc.dandanator(); cart && cart->changed() && !cpc.dandanatorFile().empty()) {
        if (keep(cpc.dandanatorFile(), cart->flash()))
            cart->clearChanged();
        else
            ok = false;
    }
    return ok;
}

bool setupStockMachine(Cpc& cpc, CpcModel model, const std::filesystem::path& romDir, std::string* error)
{
    if (!applyMachine(cpc, stockMachine(model), romDir, error))
        return false;
    if (model == CpcModel::Plus464 || model == CpcModel::Plus6128)
        cpc.crtc().setType(CrtcType::AsicPlus);
    cpc.coldReset();
    return true;
}

}  // namespace tuxape

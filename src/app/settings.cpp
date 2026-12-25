#include "settings.h"

#include <algorithm>
#include <cstdlib>

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

#include "core/files.h"
#include "core/inifile.h"
#include "core/keymap.h"
#include "programfolder.h"

namespace {

QString g_file;

constexpr const char* kConfiguration = "Configuration";
constexpr const char* kDrives = "Drives";
constexpr const char* kRoms = "ROMS";
constexpr const char* kExpansions = "Expansions";
constexpr const char* kDmp2000 = "DMP2000";

std::string upperKey(int slot)
{
    return "Upper(" + std::to_string(slot) + ")";
}

// The window's options have the same key names for full screen, with "FS"
// after them.
void readWindowOptions(const tuxape::IniFile& ini, const std::string& suffix, Settings::WindowOptions& options)
{
    options.halfSize = ini.getBool(kConfiguration, "Half Size" + suffix, options.halfSize);
    options.renderBothLines = ini.getBool(kConfiguration, "Render Both" + suffix, options.renderBothLines);
    options.hideMouse = ini.getBool(kConfiguration, "Hide Mouse" + suffix, options.hideMouse);
    options.hidePanel = ini.getBool(kConfiguration, "Hide Panel" + suffix, options.hidePanel);
    options.hideMenus = ini.getBool(kConfiguration, "Hide Menus" + suffix, options.hideMenus);
    options.noRightClick = ini.getBool(kConfiguration, "No Right Click" + suffix, options.noRightClick);
}

void writeWindowOptions(tuxape::IniFile& ini, const std::string& suffix, const Settings::WindowOptions& options)
{
    ini.setBool(kConfiguration, "Half Size" + suffix, options.halfSize);
    ini.setBool(kConfiguration, "Render Both" + suffix, options.renderBothLines);
    ini.setBool(kConfiguration, "Hide Mouse" + suffix, options.hideMouse);
    ini.setBool(kConfiguration, "Hide Panel" + suffix, options.hidePanel);
    ini.setBool(kConfiguration, "Hide Menus" + suffix, options.hideMenus);
    ini.setBool(kConfiguration, "No Right Click" + suffix, options.noRightClick);
}

}  // namespace

QString Settings::file()
{
    if (!g_file.isEmpty())
        return g_file;
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/TuxAPE/TuxAPE.ini";
}

void Settings::setFile(const QString& path)
{
    g_file = path;
}

void Settings::load()
{
    *this = Settings();
    tuxape::IniFile ini;
    if (ini.load(file().toStdString()))
        read(ini);
}

bool Settings::save() const
{
    const QString path = file();
    // What the file holds that this version does not know about is kept.
    tuxape::IniFile ini;
    ini.load(path.toStdString());
    write(ini);
    QDir().mkpath(QFileInfo(path).absolutePath());
    return ini.save(path.toStdString());
}

void Settings::read(const tuxape::IniFile& ini)
{
    crtcType = std::clamp(ini.getInt(kConfiguration, "CRTC Type", crtcType), 0, 4);
    speedPercent = std::clamp(ini.getInt(kConfiguration, "Emulation Speed", speedPercent), 5, 1000);
    turbo = ini.getBool(kConfiguration, "Turbo Mode", turbo);
    plusPpi = ini.getBool(kConfiguration, "Plus PPI", plusPpi);
    // As in WinAPE.ini: the number of frames, or 0 for "show every frame at
    // the chosen speed".
    if (ini.has(kConfiguration, "Frame Skip")) {
        const int skip = ini.getInt(kConfiguration, "Frame Skip", 0);
        displayEvery = skip > 0;
        if (displayEvery)
            displayEveryFrames = std::min(skip, 50);
    }
    fastDisc = ini.getBool(kDrives, "Fast Disc", fastDisc);
    fourDrives = ini.getBool(kDrives, "Four Drives Enabled", fourDrives);
    gotekDrive = std::clamp(ini.getInt(kDrives, "Gotek Drive", gotekDrive), -1, 3);
    if (ini.has(kDrives, "Gotek Key"))
        gotekKey = QString::fromStdString(ini.get(kDrives, "Gotek Key"));

    // "Extended RAM" counts the choices of the Memory page from the top.
    machine.ram = static_cast<tuxape::RamExpansion>(
        std::clamp(ini.getInt(kConfiguration, "Extended RAM", static_cast<int>(machine.ram)), 0, 3));
    machine.siliconDisc = ini.getBool(kConfiguration, "Silicon Disc", machine.siliconDisc);
    // A file that names the firmware ROM, even to say there is none, names
    // them all: a slot it leaves out is empty.
    if (ini.has(kRoms, "Lower")) {
        machine.lowerRom = ini.get(kRoms, "Lower");
        for (int slot = 0; slot < tuxape::Memory::kRomSlots; ++slot)
            machine.upperRoms[static_cast<size_t>(slot)] = ini.get(kRoms, upperKey(slot));
    }
    if (ini.has(kRoms, "Cartridge"))
        machine.cartridge = ini.get(kRoms, "Cartridge");
    machine.cartridgeEnabled = ini.getBool(kRoms, "Cartridge Enabled", machine.cartridgeEnabled);
    machine.largeCartridges = ini.getBool(kRoms, "Large Cartridges", machine.largeCartridges);
    machine.c4cpc = ini.getBool(kRoms, "C4CPC", machine.c4cpc);
    if (ini.has(kRoms, "C4CPC Card"))
        machine.c4cpcCard = ini.get(kRoms, "C4CPC Card");
    machine.c4cpcSwitches = std::clamp(ini.getInt(kRoms, "C4CPC Switches", machine.c4cpcSwitches), 0, 15);
    if (ini.has(kRoms, "Multiface"))
        machine.multifaceRom = ini.get(kRoms, "Multiface");
    machine.multifaceEnabled = ini.getBool(kRoms, "Multiface Enabled", machine.multifaceEnabled);
    machine.plus = ini.getBool(kConfiguration, "Enable Plus", machine.plus);
    machine.rom32 = ini.getBool(kRoms, "Enable 32 ROMs", machine.rom32);
    machine.disableAllRoms = ini.getBool(kRoms, "Disable All", machine.disableAllRoms);
    machine.onlyLower0And7 = ini.getBool(kRoms, "Enable L07", machine.onlyLower0And7);
    // TuxAPE's own: the cards, and the X-MEM's switches as its board
    // names their positions. The cards go with the ROMs, which an X-MEM
    // stands for: a file that names the ROMs and no card (one of WinAPE's
    // profiles, say) is a machine with nothing on its expansion port. A
    // card's own settings stay as they were, for when it is back.
    for (int place = 0; place < tuxape::kCardPlaces; ++place) {
        const std::string key = "Card" + std::to_string(place + 1);
        if (ini.has(kExpansions, key))
            machine.cards[static_cast<size_t>(place)] = cardNamed(QString::fromStdString(ini.get(kExpansions, key)));
        else if (ini.has(kRoms, "Lower"))
            machine.cards[static_cast<size_t>(place)] = tuxape::Card::None;
    }
    const auto position = [&](const char* key, const char* on, bool now) {
        return ini.has(kExpansions, key) ? ini.get(kExpansions, key) == on : now;
    };
    machine.xmem.ram6128 = position("X-MEM CPC", "6128", machine.xmem.ram6128);
    machine.xmem.bootRom = position("X-MEM BOOT", "ROM", machine.xmem.bootRom);
    machine.xmem.romFree = position("X-MEM ROM", "FREE", machine.xmem.romFree);
    machine.xmem.readRom = position("X-MEM READ ROM", "YES", machine.xmem.readRom);
    if (ini.has(kExpansions, "X-MEM Flash"))
        machine.xmemFlash = ini.get(kExpansions, "X-MEM Flash");
    if (ini.has(kExpansions, "X-MASS Disc"))
        machine.xmassDisc = ini.get(kExpansions, "X-MASS Disc");
    // The Dandanator: its cartridge's file, and the button held as the
    // machine starts (none, the left one for slot 31, the middle one for
    // the machine's own ROMs).
    if (ini.has(kExpansions, "Dandanator File"))
        machine.dandanatorFile = ini.get(kExpansions, "Dandanator File");
    if (ini.has(kExpansions, "Dandanator Boot")) {
        const std::string boot = ini.get(kExpansions, "Dandanator Boot");
        machine.dandanatorBoot = boot == "Slot 31"   ? tuxape::Dandanator::Boot::Slot31
                                 : boot == "Machine" ? tuxape::Dandanator::Boot::Machine
                                                     : tuxape::Dandanator::Boot::Cartridge;
    }

    monitorType = std::clamp(ini.getInt(kConfiguration, "Monitor Type", monitorType), 0, 2);
    brightness = std::clamp(ini.getInt(kConfiguration, "Monitor Brightness", brightness), -100, 100);
    verticalHold = std::clamp(ini.getInt(kConfiguration, "VHOLD Position", verticalHold), -32, 32);
    linearPalette = ini.getBool(kConfiguration, "Linear Palette", linearPalette);
    palEmulation = ini.getBool(kConfiguration, "PAL Emulation", palEmulation);
    crtShader = ini.getBool(kConfiguration, "CRT Shader", crtShader);
    wholeRaster = ini.getBool(kConfiguration, "Whole Raster", wholeRaster);
    const auto percent = [&](const char* key, int& value) {
        value = std::clamp(ini.getInt(kConfiguration, key, value), 0, CrtLook::kMost);
    };
    percent("CRT Curvature", crtLook.curvature);
    percent("CRT Scan Lines", crtLook.scanLines);
    percent("CRT Mask", crtLook.mask);
    percent("CRT Glow", crtLook.glow);
    percent("CRT Blur", crtLook.blur);
    percent("CRT Fringe", crtLook.fringe);
    crtLook.quality = static_cast<CrtLook::Quality>(
        std::clamp(ini.getInt(kConfiguration, "CRT Quality", static_cast<int>(crtLook.quality)), 0, 2));
    displaySync = ini.getBool(kConfiguration, "Display Sync", displaySync);
    welcomePicture = ini.getBool(kConfiguration, "Welcome Picture", welcomePicture);
    driveLed = ini.getBool(kConfiguration, "On Screen Drive LED", driveLed);
    showDriveCylinders = ini.getBool(kConfiguration, "Show Drive Cylinders", showDriveCylinders);
    keysOnScreen = ini.getBool(kConfiguration, "Keys On Screen", keysOnScreen);
    keysCorner = std::clamp(ini.getInt(kConfiguration, "Keys Corner", keysCorner), 0, 3);
    keysLarge = ini.getBool(kConfiguration, "Keys Large", keysLarge);
    readWindowOptions(ini, "", windowed);
    readWindowOptions(ini, " FS", fullScreen);

    // WinAPE's "Sound Mode": 0 none, 1 the PC speaker (there is none here:
    // silence), 2 the sound card.
    soundOn = ini.getInt(kConfiguration, "Sound Mode", soundOn ? 2 : 0) == 2;
    soundRate = ini.getInt(kConfiguration, "Sound Rate", soundRate) < 33000 ? 22050 : 44100;
    sound16Bit = ini.getInt(kConfiguration, "Sound Bits", sound16Bit ? 16 : 8) > 8;
    soundStereo = ini.getBool(kConfiguration, "Sound Stereo", soundStereo);
    soundVolume = std::clamp(ini.getInt(kConfiguration, "Sound Volume", soundVolume), 0, 15);
    noiseVolume = std::clamp(ini.getInt(kConfiguration, "Noise Volume", noiseVolume), 0, 15);
    keyboardSounds = ini.getBool(kConfiguration, "Keyboard Sound", keyboardSounds);
    tapeSounds = ini.getBool(kConfiguration, "Tape Sound", tapeSounds);
    discSounds = ini.getBool(kConfiguration, "Disc Sound", discSounds);
    // Kept with the DMP2000 at first, then with the other sounds.
    printerSounds = ini.getBool(kConfiguration, "Printer Sound", ini.getBool(kDmp2000, "Sounds", printerSounds));
    screenshotOnFlyback = ini.getBool(kConfiguration, "Save On Flyback", screenshotOnFlyback);
    amDrum = ini.getBool(kConfiguration, "AmDrum Enabled", amDrum);
    printerMode = std::clamp(ini.getInt(kConfiguration, "Printer", printerMode), 0, static_cast<int>(PrinterAssembler));
    if (ini.has(kConfiguration, "Printer File"))
        printerFile = QString::fromStdString(ini.get(kConfiguration, "Printer File"));
    dmp2000Ds1 = ini.getInt(kDmp2000, "DS1", dmp2000Ds1) & 0xFF;
    dmp2000Ds2 = ini.getInt(kDmp2000, "DS2", dmp2000Ds2) & 0x3FF;
    dmp2000Paper = std::clamp(ini.getInt(kDmp2000, "Paper", dmp2000Paper), 0, static_cast<int>(Dmp2000FanFold12));
    dmp2000Lever = std::clamp(ini.getInt(kDmp2000, "Lever", dmp2000Lever), 1, 5);
    // Written like WinAPE's "0.4": frames, with one decimal.
    if (ini.has(kConfiguration, "Sound Frame Delay")) {
        // Read by hand: the C library would want a comma where the user's
        // language has one.
        const std::string delay = ini.get(kConfiguration, "Sound Frame Delay");
        const size_t point = delay.find('.');
        const int whole = std::atoi(delay.substr(0, point).c_str());
        const int tenth = point != std::string::npos && point + 1 < delay.size() && delay[point + 1] >= '0'
                              && delay[point + 1] <= '9'
                              ? delay[point + 1] - '0'
                              : 0;
        soundBufferSync = std::clamp(whole * 10 + tenth, 0, 20);
    }

    joystick = ini.getBool(kConfiguration, "Joystick Enabled", joystick);
    amxMouse = ini.getBool(kConfiguration, "AMX Mouse Enabled", amxMouse);
    if (ini.has(kConfiguration, "Keyboard File"))
        keyboardFile = QString::fromStdString(ini.get(kConfiguration, "Keyboard File"));

    screenshotHalfSize = ini.getBool("Screenshots", "Half Size", screenshotHalfSize);
    screenshotHalfHeight = ini.getBool("Screenshots", "Half Height", screenshotHalfHeight);
    if (ini.has("Screenshots", "Path"))
        screenshotFolder = QString::fromStdString(ini.get("Screenshots", "Path"));

    if (ini.has("Assembler", "Library Path"))
        assemblerLibraryPath = QString::fromStdString(ini.get("Assembler", "Library Path"));
    assemblerPushPc = ini.getBool("Assembler", "Push PC On Run", assemblerPushPc);
    assemblerHideOutput = ini.getBool("Assembler", "Hide Output", assemblerHideOutput);
    // "open, maximized, x, y, width, height, screen": the screen's name last,
    // whatever it holds. A profile has none: it leaves them as they are.
    if (!ini.keys("Windows").empty())
        windowPlaces.clear();
    for (const std::string& key : ini.keys("Windows")) {
        const QStringList parts = QString::fromStdString(ini.get("Windows", key)).split(',');
        if (parts.size() < 7)
            continue;
        WindowPlace place;
        place.open = parts[0].trimmed() == "1";
        place.maximized = parts[1].trimmed() == "1";
        place.offset = QPoint(parts[2].trimmed().toInt(), parts[3].trimmed().toInt());
        place.size = QSize(parts[4].trimmed().toInt(), parts[5].trimmed().toInt());
        place.screen = parts.mid(6).join(',').trimmed();
        if (place.known())
            windowPlaces.insert(QString::fromStdString(key), place);
    }
    debuggerHideOnRun = ini.getBool("Debugger", "Hide On Run", debuggerHideOnRun);
    debuggerRealTime = ini.getBool("Debugger", "Real Time", debuggerRealTime);

    if (!ini.keys("Library").empty()) {
        libraryFolders.clear();
        for (int n = 1; ini.has("Library", "Folder" + std::to_string(n)); ++n)
            libraryFolders << QString::fromStdString(ini.get("Library", "Folder" + std::to_string(n)));
    }
    libraryThumbnailView = ini.getBool("Library", "Thumbnail View", libraryThumbnailView);
    libraryThumbnailSize = ini.getInt("Library", "Thumbnail Size", libraryThumbnailSize);
    darkTheme = ini.getBool("Interface", "Dark Theme", darkTheme);
    language = QString::fromStdString(ini.get("Interface", "Language", language.toStdString()));
    windowsThroughX11 = ini.getBool("Interface", "Windows Through X11", windowsThroughX11);
    if (!ini.keys("Plugins").empty()) {
        disabledPlugins.clear();
        for (int n = 1; ini.has("Plugins", "Disabled" + std::to_string(n)); ++n)
            disabledPlugins << QString::fromStdString(ini.get("Plugins", "Disabled" + std::to_string(n)));
        trustedAuthors.clear();
        for (int n = 1; ini.has("Plugins", "Trusted Author" + std::to_string(n)); ++n)
            trustedAuthors << QString::fromStdString(ini.get("Plugins", "Trusted Author" + std::to_string(n)));
        // "id digest" each.
        allowedPlugins.clear();
        for (int n = 1; ini.has("Plugins", "Allowed" + std::to_string(n)); ++n) {
            const QString line = QString::fromStdString(ini.get("Plugins", "Allowed" + std::to_string(n)));
            const int space = line.indexOf(' ');
            if (space > 0)
                allowedPlugins.insert(line.left(space), line.mid(space + 1).trimmed());
        }
        pluginConsentAsked = ini.has("Plugins", "Allowed");
    }
}

void Settings::write(tuxape::IniFile& ini, unsigned parts) const
{
    if (parts & CrtcPart)
        ini.setInt(kConfiguration, "CRTC Type", crtcType);
    if (parts & SpeedPart) {
        ini.setInt(kConfiguration, "Emulation Speed", speedPercent);
        ini.setBool(kConfiguration, "Turbo Mode", turbo);
        ini.setBool(kConfiguration, "Plus PPI", plusPpi);
        ini.setInt(kConfiguration, "Frame Skip", displayEvery ? displayEveryFrames : 0);
    }
    if (parts & FastDiscPart) {
        ini.setBool(kDrives, "Fast Disc", fastDisc);
        ini.setBool(kDrives, "Four Drives Enabled", fourDrives);
    }
    if (parts & RamPart) {
        ini.setInt(kConfiguration, "Extended RAM", static_cast<int>(machine.ram));
        ini.setBool(kConfiguration, "Silicon Disc", machine.siliconDisc);
    }
    if (parts & RomsPart) {
        ini.set(kRoms, "Lower", machine.lowerRom);
        for (int slot = 0; slot < tuxape::Memory::kRomSlots; ++slot)
            ini.set(kRoms, upperKey(slot), machine.upperRoms[static_cast<size_t>(slot)]);
        ini.set(kRoms, "Cartridge", machine.cartridge);
        ini.setBool(kRoms, "Cartridge Enabled", machine.cartridgeEnabled);
        ini.setBool(kRoms, "Large Cartridges", machine.largeCartridges);
        ini.setBool(kRoms, "C4CPC", machine.c4cpc);
        ini.set(kRoms, "C4CPC Card", machine.c4cpcCard);
        ini.setInt(kRoms, "C4CPC Switches", machine.c4cpcSwitches);
        ini.set(kRoms, "Multiface", machine.multifaceRom);
        ini.setBool(kRoms, "Multiface Enabled", machine.multifaceEnabled);
        ini.setBool(kConfiguration, "Enable Plus", machine.plus);
        ini.setBool(kRoms, "Enable 32 ROMs", machine.rom32);
        ini.setBool(kRoms, "Disable All", machine.disableAllRoms);
        ini.setBool(kRoms, "Enable L07", machine.onlyLower0And7);
        for (int place = 0; place < tuxape::kCardPlaces; ++place)
            ini.set(kExpansions, "Card" + std::to_string(place + 1),
                    cardName(machine.cards[static_cast<size_t>(place)]).toStdString());
        ini.set(kExpansions, "X-MEM CPC", machine.xmem.ram6128 ? "6128" : "464");
        ini.set(kExpansions, "X-MEM BOOT", machine.xmem.bootRom ? "ROM" : "CPC");
        ini.set(kExpansions, "X-MEM ROM", machine.xmem.romFree ? "FREE" : "LOCK");
        ini.set(kExpansions, "X-MEM READ ROM", machine.xmem.readRom ? "YES" : "NO");
        ini.set(kExpansions, "X-MEM Flash", machine.xmemFlash);
        ini.set(kExpansions, "X-MASS Disc", machine.xmassDisc);
        ini.set(kExpansions, "Dandanator File", machine.dandanatorFile);
        ini.set(kExpansions, "Dandanator Boot",
                machine.dandanatorBoot == tuxape::Dandanator::Boot::Slot31    ? "Slot 31"
                : machine.dandanatorBoot == tuxape::Dandanator::Boot::Machine ? "Machine"
                                                                              : "Cartridge");
    }
    if (parts & MonitorPart) {
        ini.setInt(kConfiguration, "Monitor Type", monitorType);
        ini.setInt(kConfiguration, "Monitor Brightness", brightness);
        ini.setInt(kConfiguration, "VHOLD Position", verticalHold);
        ini.setBool(kConfiguration, "Linear Palette", linearPalette);
        ini.setBool(kConfiguration, "PAL Emulation", palEmulation);
        ini.setBool(kConfiguration, "CRT Shader", crtShader);
        ini.setBool(kConfiguration, "Whole Raster", wholeRaster);
        ini.setInt(kConfiguration, "CRT Curvature", crtLook.curvature);
        ini.setInt(kConfiguration, "CRT Scan Lines", crtLook.scanLines);
        ini.setInt(kConfiguration, "CRT Mask", crtLook.mask);
        ini.setInt(kConfiguration, "CRT Glow", crtLook.glow);
        ini.setInt(kConfiguration, "CRT Blur", crtLook.blur);
        ini.setInt(kConfiguration, "CRT Fringe", crtLook.fringe);
        ini.setInt(kConfiguration, "CRT Quality", static_cast<int>(crtLook.quality));
        ini.setBool(kConfiguration, "Display Sync", displaySync);
        ini.setBool(kConfiguration, "Welcome Picture", welcomePicture);
        ini.setBool(kConfiguration, "On Screen Drive LED", driveLed);
        ini.setBool(kConfiguration, "Show Drive Cylinders", showDriveCylinders);
        ini.setBool(kConfiguration, "Keys On Screen", keysOnScreen);
        ini.setInt(kConfiguration, "Keys Corner", keysCorner);
        ini.setBool(kConfiguration, "Keys Large", keysLarge);
    }
    if (parts & WindowedPart)
        writeWindowOptions(ini, "", windowed);
    if (parts & FullScreenPart)
        writeWindowOptions(ini, " FS", fullScreen);
    if (parts & SoundPart) {
        ini.setInt(kConfiguration, "Sound Mode", soundOn ? 2 : 0);
        ini.setInt(kConfiguration, "Sound Rate", soundRate);
        ini.setInt(kConfiguration, "Sound Bits", sound16Bit ? 16 : 8);
        ini.setBool(kConfiguration, "Sound Stereo", soundStereo);
        ini.setInt(kConfiguration, "Sound Volume", soundVolume);
        ini.setInt(kConfiguration, "Noise Volume", noiseVolume);
        ini.setBool(kConfiguration, "Keyboard Sound", keyboardSounds);
        ini.setBool(kConfiguration, "Tape Sound", tapeSounds);
        ini.setBool(kConfiguration, "Disc Sound", discSounds);
        ini.setBool(kConfiguration, "Printer Sound", printerSounds);
        ini.setBool(kConfiguration, "Save On Flyback", screenshotOnFlyback);
        ini.setBool(kConfiguration, "AmDrum Enabled", amDrum);
        ini.setInt(kConfiguration, "Printer", printerMode);
        ini.set(kConfiguration, "Printer File", printerFile.toStdString());
        ini.setInt(kDmp2000, "DS1", dmp2000Ds1);
        ini.setInt(kDmp2000, "DS2", dmp2000Ds2);
        ini.setInt(kDmp2000, "Paper", dmp2000Paper);
        ini.setInt(kDmp2000, "Lever", dmp2000Lever);
        ini.set(kConfiguration, "Sound Frame Delay",
                std::to_string(soundBufferSync / 10) + "." + std::to_string(soundBufferSync % 10));
    }
    if (parts & InputPart) {
        ini.setBool(kConfiguration, "Joystick Enabled", joystick);
        ini.setBool(kConfiguration, "AMX Mouse Enabled", amxMouse);
        ini.set(kConfiguration, "Keyboard File", keyboardFile.toStdString());
    }
    // Not part of any profile: only the settings file itself has these.
    if (parts == AllParts) {
        ini.setInt(kDrives, "Gotek Drive", gotekDrive);
        ini.set(kDrives, "Gotek Key", gotekKey.toStdString());
        ini.setBool("Screenshots", "Half Size", screenshotHalfSize);
        ini.setBool("Screenshots", "Half Height", screenshotHalfHeight);
        ini.set("Screenshots", "Path", screenshotFolder.toStdString());
        ini.set("Assembler", "Library Path", assemblerLibraryPath.toStdString());
        ini.setBool("Assembler", "Push PC On Run", assemblerPushPc);
        ini.setBool("Assembler", "Hide Output", assemblerHideOutput);
        for (const std::string& key : ini.keys("Windows"))
            ini.remove("Windows", key);
        for (auto it = windowPlaces.cbegin(); it != windowPlaces.cend(); ++it) {
            const WindowPlace& place = it.value();
            ini.set("Windows", it.key().toStdString(),
                    QString("%1,%2,%3,%4,%5,%6,%7")
                        .arg(place.open ? 1 : 0)
                        .arg(place.maximized ? 1 : 0)
                        .arg(place.offset.x())
                        .arg(place.offset.y())
                        .arg(place.size.width())
                        .arg(place.size.height())
                        .arg(place.screen)
                        .toStdString());
        }
        ini.setBool("Debugger", "Hide On Run", debuggerHideOnRun);
        ini.setBool("Debugger", "Real Time", debuggerRealTime);
        for (const std::string& key : ini.keys("Library"))
            ini.remove("Library", key);
        ini.setInt("Library", "Folders", static_cast<int>(libraryFolders.size()));
        for (qsizetype n = 0; n < libraryFolders.size(); ++n)
            ini.set("Library", "Folder" + std::to_string(n + 1), libraryFolders[n].toStdString());
        ini.setBool("Library", "Thumbnail View", libraryThumbnailView);
        ini.setInt("Library", "Thumbnail Size", libraryThumbnailSize);
        ini.setBool("Interface", "Dark Theme", darkTheme);
        ini.set("Interface", "Language", language.toStdString());
        ini.setBool("Interface", "Windows Through X11", windowsThroughX11);
        for (const std::string& key : ini.keys("Plugins"))
            ini.remove("Plugins", key);
        ini.setInt("Plugins", "Disabled", static_cast<int>(disabledPlugins.size()));
        for (qsizetype n = 0; n < disabledPlugins.size(); ++n)
            ini.set("Plugins", "Disabled" + std::to_string(n + 1), disabledPlugins[n].toStdString());
        ini.setInt("Plugins", "Trusted Authors", static_cast<int>(trustedAuthors.size()));
        for (qsizetype n = 0; n < trustedAuthors.size(); ++n)
            ini.set("Plugins", "Trusted Author" + std::to_string(n + 1), trustedAuthors[n].toStdString());
        if (pluginConsentAsked) {
            ini.setInt("Plugins", "Allowed", static_cast<int>(allowedPlugins.size()));
            int n = 0;
            for (auto it = allowedPlugins.cbegin(); it != allowedPlugins.cend(); ++it)
                ini.set("Plugins", "Allowed" + std::to_string(++n), (it.key() + ' ' + it.value()).toStdString());
        }
    }
}

bool Settings::loadProfile(const QString& path)
{
    tuxape::IniFile ini;
    if (!ini.load(path.toStdString()))
        return false;
    read(ini);
    return true;
}

bool Settings::saveProfile(const QString& path, unsigned parts) const
{
    tuxape::IniFile ini;
    write(ini, parts);
    return ini.save(path.toStdString());
}

bool Settings::profileUsable(const QString& path)
{
    tuxape::IniFile ini;
    return ini.load(path.toStdString());
}

QString Settings::profileFolder()
{
    return QString::fromStdString(tuxape::defaultProfileDir().string());
}

// A folder of the user's (see userFolder: beside the program, as
// tools/make-dist.sh makes them, or ~/TuxAPE once installed), if it is
// there; else the folder of the settings file.
static QString besideOrSettings(const QString& folder, const QString& name)
{
    const QDir beside(userFolder());
    if (beside.exists(folder))
        return beside.filePath(folder) + "/" + name;
    return QFileInfo(Settings::file()).absolutePath() + "/" + name;
}

// The profiles the user saves are the user's work: beside the program, with
// WinAPE's, when the folder is there.
bool Settings::windowsThroughX11Wanted()
{
    tuxape::IniFile ini;
    return ini.load(file().toStdString()) && ini.getBool("Interface", "Windows Through X11", false);
}

bool Settings::windowsThroughX11Possible()
{
#ifdef __linux__
    return !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && !qEnvironmentVariableIsEmpty("DISPLAY");
#else
    return false;
#endif
}

QString Settings::userProfileFolder()
{
    const QDir beside(userFolder());
    for (const char* folder : {"profile", "Profile"})
        if (beside.exists(folder))
            return beside.filePath(folder);
    return QFileInfo(file()).absolutePath() + "/Profile";
}

QString Settings::cardName(tuxape::Card card)
{
    switch (card) {
    case tuxape::Card::Xmem: return QStringLiteral("X-MEM");
    case tuxape::Card::Xmass: return QStringLiteral("X-MASS");
    case tuxape::Card::Dandanator: return QStringLiteral("Dandanator");
    case tuxape::Card::None: break;
    }
    return QString();
}

tuxape::Card Settings::cardNamed(const QString& name)
{
    for (const tuxape::Card card : {tuxape::Card::Xmem, tuxape::Card::Xmass, tuxape::Card::Dandanator})
        if (name.compare(cardName(card), Qt::CaseInsensitive) == 0)
            return card;
    return tuxape::Card::None;
}

// What a card keeps is the user's data, to be saved with the discs: in the
// "img" folder beside the program when it is there.
QString Settings::xmemFlashFile()
{
    return besideOrSettings("img", "xmem.flash");
}

QString Settings::saveStatesFolder()
{
    // A folder made by tools/make-dist.sh has its ROMs beside the program;
    // installed, the user's folder has its savestates.
    const QDir beside(userFolder());
    if (beside.exists("savestates") || beside.exists("ROM") || beside.exists("roms"))
        return beside.filePath("savestates");
    return QFileInfo(file()).absolutePath() + "/savestates";
}

QString Settings::xmassDiscFile()
{
    return besideOrSettings("img", "xmass.img");
}

QString Settings::keyMapFile()
{
    return QFileInfo(file()).absolutePath() + "/TuxAPE.kbd";
}

bool Settings::loadKeyMap(tuxape::KeyMap& map)
{
    const auto data = tuxape::readFile(keyMapFile().toStdString());
    return data && map.load(*data);
}

bool Settings::saveKeyMap(const tuxape::KeyMap& map)
{
    QDir().mkpath(QFileInfo(keyMapFile()).absolutePath());
    return tuxape::writeFile(keyMapFile().toStdString(), map.save());
}

tuxape::Dmp2000::Paper Settings::dmp2000PaperSize() const
{
    if (dmp2000Paper == Dmp2000A4)
        return tuxape::Dmp2000::a4();
    return tuxape::Dmp2000::fanFold(dmp2000Paper == Dmp2000FanFold12);
}

#pragma once

#include <QMap>
#include <QPoint>
#include <QSize>
#include <QString>
#include <QStringList>

#include "core/dmp2000.h"
#include "core/setup.h"
#include "crtlook.h"

namespace tuxape {
class IniFile;
class KeyMap;
}

// What the user chose in the Setup window, kept from one run to the next in
// TuxAPE.ini. The file has the format of WinAPE.ini and uses its section and
// key names wherever WinAPE has the same setting.
struct Settings {
    int crtcType = 0;             // 0 to 4, numbered as in WinAPE
    bool fastDisc = false;
    bool fourDrives = false;      // drives C: and D: as well
    int gotekDrive = -1;          // a Gotek with HxC's firmware in place of drive 0 (A:) to 3, or -1
    QString gotekKey;             // the folder that is its USB key
    int speedPercent = 100;       // 5 to 1000
    bool turbo = false;           // every instruction in a microsecond
    bool plusPpi = false;         // the PPI as a Plus has it, on any machine
    bool displayEvery = false;    // run flat out and show one picture in...
    int displayEveryFrames = 50;  // ...this many (1 to 50)
    // RAM and ROMs: a CPC6128 until the user says otherwise.
    tuxape::MachineConfig machine = tuxape::stockMachine(tuxape::CpcModel::Cpc6128);

    // The Display page. The defaults are WinAPE's.
    int monitorType = 0;        // 0 colour, 1 green, 2 greyscale
    int brightness = 0;         // -100 to 100
    int verticalHold = 0;       // lines the picture is moved by, -32 to 32
    bool linearPalette = true;
    bool palEmulation = false;        // pixels run into their neighbours, every other line dimmed
    bool crtShader = true;            // the picture as a CTM644 shows it, drawn by the graphics card
    CrtLook crtLook;                  // and how that is set
    bool wholeRaster = true;          // without the shader: the whole raster, what the monitor's case hides too
    bool displaySync = true;          // a frame to each picture of a screen that shows fifty a second
    bool welcomePicture = true;       // shown for a moment as the program starts
    bool screenshotOnFlyback = true;  // a screenshot is of a whole frame, not of the one being drawn
    bool driveLed = false;            // a light on the picture while a drive is at work
    bool showDriveCylinders = false;  // with the cylinder its head is on
    bool keysOnScreen = false;        // the CPC keys being pressed, on the picture: for a stream
    int keysCorner = 3;               // which corner: 0 top left, 1 top right, 2 bottom left, 3 bottom right
    bool keysLarge = false;           // the larger of the two sizes
    // What the window shows around the picture, and how the picture is
    // drawn: one set of choices for the window, one for full screen.
    struct WindowOptions {
        bool halfSize = false;
        bool renderBothLines = true;
        bool hideMouse = false;  // WinAPE hides it; here the pointer stays unless asked
        bool hidePanel = false;
        bool hideMenus = false;
        bool noRightClick = false;
        bool operator==(const WindowOptions&) const = default;
    };
    WindowOptions windowed;
    WindowOptions fullScreen{false, true, false, true, true, false};

    // The Sound page.
    bool soundOn = true;        // WinAPE's "DirectSound", as against "None"
    int soundRate = 44100;      // or 22050
    bool sound16Bit = true;
    bool soundStereo = true;
    int soundVolume = 7;        // 0 to 15
    bool tapeSounds = true;     // the tape is heard while it loads
    bool discSounds = true;     // the drives are heard: motor and head
    bool printerSounds = true;  // the DMP2000 is heard: needles, motors, beeper
    bool keyboardSounds = true;   // the CPC's keys heard as they are typed on
    int noiseVolume = 15;       // the drives', printer's and keyboard's noises: 0 to 15, 10 as made
    bool amDrum = true;         // the AmDrum sound converter, on ports &FFxx

    // The Other page: what is on the printer's port.
    enum PrinterMode { PrinterDisabled, PrinterDigiblaster, PrinterHost, PrinterFile, PrinterAssembler };
    int printerMode = PrinterDisabled;
    QString printerFile;        // where printing goes, with PrinterFile
    // The DMP2000 (PrinterHost): its DIP switches as they are set, bit n - 1
    // for switch n on (see core/dmp2000.h); its paper (an A4 sheet, fan fold
    // of 11 inches or of 12); its paper thickness lever, from 1 (the thinnest
    // paper, struck hardest) to 5. Its sounds are on the Sound page.
    enum Dmp2000Paper { Dmp2000A4, Dmp2000FanFold11, Dmp2000FanFold12 };
    int dmp2000Ds1 = 0;
    int dmp2000Ds2 = 1 << 5;    // DS2-6: the beeper
    int dmp2000Paper = Dmp2000A4;
    int dmp2000Lever = 1;
    tuxape::Dmp2000::Switches dmp2000Switches() const { return tuxape::Dmp2000::Switches::fromBanks(dmp2000Ds1, dmp2000Ds2); }
    tuxape::Dmp2000::Paper dmp2000PaperSize() const;
    double dmp2000Impression() const { return 1.0 - 0.2 * (dmp2000Lever - 1); }
    int soundBufferSync = 0;    // tenths of a frame of extra sound kept in hand, 0 to 20

    // The Input page. The keyboard layout itself is kept in a file of its
    // own, in WinAPE's .kbd format.
    bool joystick = true;       // the host's joystick or game pad is the CPC's
    bool amxMouse = false;      // the host's mouse is an AMX mouse on the joystick's port
    QString keyboardFile;       // the layout last loaded or saved, for the record

    // Screenshots: the choices of the Save Screenshot window and where the
    // last one went.
    bool screenshotHalfSize = false;
    bool screenshotHalfHeight = false;
    QString screenshotFolder;

    // The folders the Library window finds its programs in.
    QStringList libraryFolders;
    // And whether it shows them as their pictures, not as a list.
    bool libraryThumbnailView = false;
    int libraryThumbnailSize = 360;  // the side of a picture's box there
    // TuxAPE's own: the dark look of its windows, in place of the light one.
    bool darkTheme = false;
    QString language = "en";  // the windows' language: "en", "fr"... (language.h)
    // The plugins of the plugins folder that are not to be loaded, by the
    // names of their folders.
    QStringList disabledPlugins;
    // Who is let in (PluginManager::setTrust): the authors the user trusts,
    // "<key in base64> <name>", and the plugins they let in, by id, with
    // the digest of their files then. Whether TuxAPE has asked yet: those
    // installed before it did are let in as they are.
    QStringList trustedAuthors;
    QMap<QString, QString> allowedPlugins;
    bool pluginConsentAsked = false;

    // The assembler's options: where files named by read and incbin are
    // looked for (folders between semicolons), whether Run pushes the
    // program counter first, and whether the output window stays away
    // when all went well.
    QString assemblerLibraryPath;
    bool assemblerPushPc = true;
    bool assemblerHideOutput = false;

    // TuxAPE's own: where a window was when it was last closed or TuxAPE
    // left, and whether it was open then. The screen is known by its name
    // ("DP-8"); the place is the window's top left corner, frame included,
    // from the screen's own top left; the size is the window's, frame left
    // out, and the one it has when not maximized.
    struct WindowPlace {
        bool open = false;
        bool maximized = false;
        QString screen;
        QPoint offset;
        QSize size;
        bool known() const { return size.width() > 0 && size.height() > 0; }
        bool operator==(const WindowPlace&) const = default;
    };
    // By the window's name: "Main", "Debugger", "Registers", "Asic",
    // "Graphics", "Assembler", "Library".
    QMap<QString, WindowPlace> windowPlaces;
    // Under Wayland, the system places the windows, and TuxAPE cannot put
    // them back where they were. Through XWayland it can: the program then
    // starts as an X11 one. From the next start.
    bool windowsThroughX11 = false;
    // That setting as the settings file has it, read before the
    // application is made, when it has to be known.
    static bool windowsThroughX11Wanted();
    // Whether the setting means anything here: a Wayland session with
    // XWayland at hand.
    static bool windowsThroughX11Possible();
    // Whether it is offered at all. Withdrawn for now: on GNOME's Wayland,
    // TuxAPE drawn through XWayland made every window slow (the Library's
    // most of all). Its box is not shown and what the settings file says
    // of it is not followed; the code stays, to be offered again.
    static constexpr bool kWindowsThroughX11Offered = false;
    // The debugger's own boxes: whether it goes away while the machine
    // runs, and whether it follows the machine as it runs.
    bool debuggerHideOnRun = false;
    bool debuggerRealTime = false;

    // Values out of range are brought back into it; a missing file or key
    // leaves the default.
    void load();
    bool save() const;

    // The settings as an INI file holds them. Reading replaces what the
    // file speaks of and leaves the rest; writing can be limited to some
    // parts, which is what a profile is.
    enum Part : unsigned {
        CrtcPart = 1,
        SpeedPart = 2,
        FastDiscPart = 4,
        RamPart = 8,
        RomsPart = 16,
        MonitorPart = 32,
        WindowedPart = 64,
        FullScreenPart = 128,
        SoundPart = 256,
        InputPart = 512,
        AllParts = 1023,
    };
    void read(const tuxape::IniFile& ini);
    void write(tuxape::IniFile& ini, unsigned parts = AllParts) const;

    // Profiles: TuxAPE's .tpf files, and WinAPE's .wpf, of the same form:
    // each a part of the settings. Loading one changes the settings it
    // holds.
    bool loadProfile(const QString& path);
    bool saveProfile(const QString& path, unsigned parts) const;
    static bool profileUsable(const QString& path);
    // Where profiles are looked for: the folder of those that come with
    // the program, and the user's own, beside the settings file.
    static QString profileFolder();
    static QString userProfileFolder();

    // The keyboard layout in use, kept beside the settings file. Loading
    // leaves the layout alone if there is no such file yet.
    static QString keyMapFile();
    static bool loadKeyMap(tuxape::KeyMap& map);
    static bool saveKeyMap(const tuxape::KeyMap& map);

    // The cards on the expansion port are part of the machine (see
    // tuxape::MachineConfig), kept under "Expansions". A card is known in
    // the file by its name. In a profile they are part of RomsPart: saved
    // with the ROMs and read with them, a profile that names the ROMs and
    // no card taking the cards out.
    static QString cardName(tuxape::Card card);
    static tuxape::Card cardNamed(const QString& name);
    // Where an X-MEM's flash memory is kept unless another file is chosen,
    // and the file that is an X-MASS's disc: beside the settings file.
    static QString xmemFlashFile();
    static QString xmassDiscFile();
    // Where F5 keeps the machine's states: "savestates" beside the program
    // in a folder made by tools/make-dist.sh, else beside the settings
    // file.
    static QString saveStatesFolder();

    bool operator==(const Settings&) const = default;

    // The file read and written: TuxAPE.ini in the user's configuration
    // folder, unless a test has pointed it elsewhere.
    static QString file();
    static void setFile(const QString& path);
};

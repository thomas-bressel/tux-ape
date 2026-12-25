#pragma once

#include <map>
#include <optional>
#include <utility>
#include <vector>

#include <QByteArray>
#include <QDialog>
#include <QImage>

#include <QList>

#include "core/keymap.h"
#include "settings.h"

class PluginManager;
struct PluginInfo;
class QAbstractButton;
class QCheckBox;
class QGroupBox;
class QToolButton;
class QLineEdit;
class QComboBox;
class QPushButton;
class QLabel;
class QRadioButton;
class QSlider;
class QSpinBox;
class QTableWidget;
class QTabWidget;
class QTreeWidget;

// WinAPE's Setup window: a profile selector above six pages of settings
// (General, Display, Sound, Memory, Input, Other). The pages and controls
// carry the object names of WinAPE's own form (cbCRTCType, ckFastDisc...).
// What TuxAPE cannot do yet is shown greyed out. A seventh page is TuxAPE's
// own: Plugins.
class SetupDialog : public QDialog {
    Q_OBJECT

public:
    enum Page { General, Display, Sound, Memory, Input, Other, Plugins, Expansions };

    explicit SetupDialog(const Settings& settings, QWidget* parent = nullptr);

    void showPage(Page page);
    // The settings as the window now shows them.
    Settings settings() const;
    void setSettings(const Settings& settings);

    // Profiles. Loading one changes, on the pages, the settings it holds;
    // nothing reaches the machine before OK. False if the file cannot be
    // read or written.
    bool loadProfile(const QString& path);
    bool saveProfile(const QString& path, unsigned parts) const;

    // The picture the Display page shows a piece of, in the colours of the
    // monitor chosen there. It must have been made with the settings the
    // window was opened with.
    void setPreview(const QImage& frame);

signals:
    // The shader's box or one of its sliders has moved, or the whole
    // raster's box: for the picture to show it at once, before OK.
    void shaderChanged(bool on, const CrtLook& look);

public:

    // The keyboard layout the Input page shows and changes.
    void setKeyMap(const tuxape::KeyMap& map);
    const tuxape::KeyMap& keyMap() const { return keyMap_; }
    // Clicks a key of the Input page's CPC keyboard, for its PC keys to be
    // shown; -1 for none.
    void selectCpcKey(int key);
    int selectedCpcKey() const { return selectedKey_; }
    // Reads or writes the layout as a .kbd file. False if it cannot be done.
    bool loadKeyboard(const QString& path);
    bool saveKeyboard(const QString& path);

    // The ROM named in a row of the Memory page's list: row 0 is the
    // firmware ROM, row 1 upper ROM 0, and so on. Empty for none.
    QString rom(int row) const;
    void setRom(int row, const QString& name);
    // Asks for the file of a row's ROM ("Select File..."). No file, no
    // change.
    void chooseRom(int row);
    // What the list shows for a row without a ROM.
    static QString emptyRomText(int row);

    // The Expansions page, TuxAPE's own: the cards on the expansion port,
    // in the four places of a MotherX4 board, and what each card has to
    // set. A card is in one place at the most: put in another, it leaves
    // the one it was in.
    tuxape::Card card(int place) const;
    void setCard(int place, tuxape::Card card);
    // The X-MEM's switches, and the file its flash memory is kept in.
    tuxape::Xmem::Switches xmemSwitches() const;
    void setXmemSwitches(const tuxape::Xmem::Switches& switches);
    QString xmemFlash() const { return xmemFlash_; }
    void setXmemFlash(const QString& file);
    // What that flash memory holds, as its file has it: a line for the
    // lower ROM and one for each of ROMs 0 to 31 but 7, "5: UNIDOS  1.40
    // (background)" or "5: (empty)". The button "ROMs..." shows them.
    QStringList xmemRoms() const;
    void showXmemRoms();
    // A ROM put in a place of that flash memory from here, as a programmer
    // would, or a place erased: 0 to 31, 7 being the lower ROM's. It shows
    // at once in the lists; it is in the card, and in its file, once the
    // window is accepted (see xmemEdits). False for a file that cannot be
    // read.
    bool loadXmemRom(int place, const QString& file);
    void eraseXmemRom(int place);
    // What has been asked for so far: the 16K of each place changed, none
    // for one erased.
    std::map<int, QByteArray> xmemEdits() const { return xmemEdits_; }
    // Whether a row of the Memory page's list of ROMs is the X-MEM's for
    // the time being: with the card in a place and READ ROM on YES, ROMs 1
    // to 31 but 7 are, and with BOOT on ROM the lower ROM and ROM 0 too.
    // Such a row is greyed, shows what the card holds there ("X-MEM:
    // UNIDOS  1.40") and cannot be changed; the name it had is kept for
    // when the card is out.
    bool xmemTakesRow(int row) const;
    QString xmemRowText(int row) const;
    // The file that is the X-MASS's disc.
    QString xmassDisc() const { return xmassDisc_; }
    void setXmassDisc(const QString& file);
    // The Dandanator's cartridge (a .des or .rom file), and what the machine
    // starts on, as its two buttons say.
    QString dandanatorFile() const { return dandanatorFile_; }
    void setDandanatorFile(const QString& file);
    tuxape::Dandanator::Boot dandanatorBoot() const;
    void setDandanatorBoot(tuxape::Dandanator::Boot boot);
    // A line for each of its 32 slots: empty, a ROM's name, or in use.
    QStringList dandanatorSlots() const;

    // The Plugins page: the plugins of the plugins folder, each with a box
    // to tick for it to be loaded, and the buttons that install one from
    // the .zip archive it comes in and remove one. The page stays empty
    // until it is told whose plugins they are.
    void setPlugins(PluginManager* plugins);
    // The plugin chosen in the list, by its id; empty for none.
    QString selectedPlugin() const;
    void selectPlugin(const QString& id);
    // What the page's buttons do once the user has agreed: the plugin an
    // archive holds is installed, or the one of that id removed. That is
    // done at once, not at OK. False, with the reason, if it could not be.
    bool installPlugin(const QString& archive, QString* error = nullptr);
    bool removePlugin(const QString& id, QString* error = nullptr);
    // The user's word given on a plugin that is not signed by an author
    // TuxAPE trusts: its author trusted from now on if it is signed, or
    // else the plugin let in as its files are.
    void letIn(const PluginInfo& info);

protected:
    // An archive dropped on the Plugins page is installed.
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    PluginManager* plugins_ = nullptr;
    QStringList disabledPlugins_;  // those whose box is not ticked
    QTreeWidget* pluginList_ = nullptr;
    QPushButton* installPlugin_ = nullptr;
    QPushButton* removePlugin_ = nullptr;
    QPushButton* letInPlugin_ = nullptr;
    QGroupBox* pluginBox_ = nullptr;
    QLabel* pluginInfo_ = nullptr;
    QWidget* createPluginsPage();
    void fillPlugins();
    void showPluginInfo();
    // Shows what an archive holds and installs it if the user agrees.
    void askInstallPlugin(const QString& archive);
    // What the user is told of a plugin's signature, and what they are
    // asked when it is not one TuxAPE trusts; false if they do not agree.
    QString signatureText(const PluginInfo& info) const;
    bool askConsent(const PluginInfo& info, const QString& file, bool installing);

    QComboBox* profile_ = nullptr;
    QTabWidget* tabs_ = nullptr;
    QComboBox* crtcType_ = nullptr;
    QCheckBox* fastDisc_ = nullptr;
    QCheckBox* enablePlus_ = nullptr;
    QSlider* speed_ = nullptr;
    QLabel* speedLabel_ = nullptr;
    QCheckBox* displayEvery_ = nullptr;
    QSpinBox* displayEveryFrames_ = nullptr;

    Settings opened_;  // what the window was opened with
    QImage previewFrame_;
    QLabel* preview_ = nullptr;
    QRadioButton* monitor_[3] = {};
    QSlider* verticalHold_ = nullptr;
    QLabel* verticalHoldLabel_ = nullptr;
    QSlider* brightness_ = nullptr;
    QLabel* brightnessLabel_ = nullptr;
    QCheckBox* linearPalette_ = nullptr;
    QCheckBox* pal_ = nullptr;
    QCheckBox* crtShader_ = nullptr;
    QCheckBox* wholeRaster_ = nullptr;
    QSlider* crtSliders_[6] = {};
    QComboBox* crtQuality_ = nullptr;
    QCheckBox* displaySync_ = nullptr;
    QCheckBox* welcome_ = nullptr;
    QCheckBox* throughX11_ = nullptr;
    CrtLook chosenLook() const;
    void setLook(const CrtLook& look);
    QCheckBox* turbo_ = nullptr;
    QCheckBox* plusPpi_ = nullptr;
    QCheckBox* tapeSounds_ = nullptr;
    QCheckBox* discSounds_ = nullptr;
    QCheckBox* printerSounds_ = nullptr;
    QCheckBox* keyboardSounds_ = nullptr;
    QSlider* noiseVolume_ = nullptr;
    QLabel* noiseVolumeLabel_ = nullptr;
    QCheckBox* flyback_ = nullptr;
    QCheckBox* amDrum_ = nullptr;
    QCheckBox* fourDrives_ = nullptr;
    QCheckBox* amxMouse_ = nullptr;
    // The Other page: what is on the printer's port, by Settings::PrinterMode.
    QRadioButton* printer_[5] = {};
    QLineEdit* printerFile_ = nullptr;
    Settings dmp2000_;  // the DMP2000's settings, as its window left them
    QCheckBox* driveLed_ = nullptr;
    QCheckBox* showTrack_ = nullptr;
    QCheckBox* keysOnScreen_ = nullptr;
    QComboBox* keysCorner_ = nullptr;
    QRadioButton* keysSize_[2] = {};  // small, large
    // Half size, both lines, hide mouse, hide panel, hide menus, no
    // right-click menu: for the window, then for full screen.
    QCheckBox* windowOptions_[2][6] = {};

    QRadioButton* soundOutput_[3] = {};  // none, PC speaker, sound card
    QRadioButton* soundRate_[2] = {};    // 22 kHz, 44 kHz
    QRadioButton* soundBits_[2] = {};    // 8, 16
    QRadioButton* soundChannels_[2] = {};  // mono, stereo
    QSlider* soundVolume_ = nullptr;
    QLabel* soundVolumeLabel_ = nullptr;
    QSlider* soundBufferSync_ = nullptr;
    QLabel* soundBufferSyncLabel_ = nullptr;

    tuxape::KeyMap keyMap_;
    QString keyboardFile_;
    int selectedKey_ = -1;
    QList<QAbstractButton*> keyButtons_;
    // The Input page's keyboard: the machine's model's, in its firmware's
    // language, which can be chosen there.
    QWidget* keyboard_ = nullptr;
    QLabel* keyboardModel_ = nullptr;
    QComboBox* keyboardLanguage_ = nullptr;
    QLabel* keyboardFirmware_ = nullptr;
    tuxape::MachineConfig keyboardMachine() const;
    void updateKeyboard();
    void chooseKeyboardLanguage(int index);
    void drawKeyboard(tuxape::KeyboardModel model, const tuxape::KeyTables& tables);
    std::optional<std::pair<tuxape::KeyboardModel, tuxape::KeyTables>> keyboardDrawn_;
    static QString languageName(tuxape::KeyboardLanguage language);
    QComboBox* keyCombos_[2][3] = {};  // Num Lock off then on; first, second, third key
    QCheckBox* joystick_ = nullptr;
    QPushButton* loadKeys_ = nullptr;
    QPushButton* saveKeys_ = nullptr;

    QRadioButton* ram_[4] = {};
    QCheckBox* siliconDisc_ = nullptr;
    QCheckBox* enableCartridge_ = nullptr;
    QCheckBox* largeCartridges_ = nullptr;
    QLabel* cartridgeFile_ = nullptr;
    QString cartridge_;  // a file of the ROM folder by its name, or a path
    void setCartridge(const QString& cartridge);
    void chooseCartridge();
    QCheckBox* enableMultiface_ = nullptr;
    QLabel* multifaceFile_ = nullptr;
    QString multifaceRom_;
    void setMultifaceRom(const QString& rom);
    void chooseMultifaceRom();
    QLabel* totalRam_ = nullptr;
    QTableWidget* roms_ = nullptr;
    QCheckBox* rom32_ = nullptr;
    QCheckBox* disableRoms_ = nullptr;
    QCheckBox* onlyLower0And7_ = nullptr;
    // The names of all 33 ROMs, shown or not.
    QString romNames_[1 + tuxape::Memory::kRomSlots];
    QString romFolder_;  // where a ROM's file was last taken

    QWidget* createGeneralPage();
    QWidget* createDisplayPage();
    QWidget* createSoundPage();
    QWidget* createInputPage();
    QWidget* createOtherPage();
    void showKeyBindings();
    void updateSoundOptions();
    QWidget* createMemoryPage();
    void updatePreview();
    int chosenMonitor() const;
    void fillProfiles();
    void profileChosen(int index);
    void saveProfileAs();
    void updateTiming();
    void updateTotalRam();
    void updateRomRows();
    tuxape::RamExpansion chosenRam() const;

    QWidget* createExpansionsPage();
    void updateCards();
    QString chooseCardFile(const QString& title, const QString& now, const QString& kinds);
    void chooseXmemFlash();
    QComboBox* cards_[tuxape::kCardPlaces] = {};
    QGroupBox* xmemBox_ = nullptr;
    // Each switch is two buttons; the second is the one kept here.
    QRadioButton* xmem6128_ = nullptr;
    QRadioButton* xmemBootRom_ = nullptr;
    QRadioButton* xmemFree_ = nullptr;
    QRadioButton* xmemReadYes_ = nullptr;
    QLabel* xmemFile_ = nullptr;
    QString xmemFlash_;
    QStringList xmemPlaces_;  // what each of the flash's 32 places holds, in short
    std::map<int, QByteArray> xmemEdits_;
    std::vector<uint8_t> xmemImage() const;
    void readXmemPlaces();
    QLabel* romsNote_ = nullptr;
    void updateRomOwners();
    void chooseXmassDisc();
    QGroupBox* xmassBox_ = nullptr;
    QLabel* xmassFile_ = nullptr;
    QString xmassDisc_;
    void chooseDandanatorFile();
    void showDandanatorSlots();
    QGroupBox* dandanatorBox_ = nullptr;
    QLabel* dandanatorLabel_ = nullptr;
    QString dandanatorFile_;
    QRadioButton* dandanatorBoot_[3] = {};
    // Each card's frame folds under a title of its own: open while the card
    // is in a place, closed when it is taken out, and as the user likes.
    QToolButton* folds_[3] = {};
    int foldFitted_[3] = {-1, -1, -1};
    void setUnfolded(int which, bool open);
};

// The DMP2000's settings (Settings, Other, Printer, "DMP2000..."): its
// paper, its paper thickness lever, and its DIP switches, each under its
// name on the printer. Its sounds are on the Sound page.
class Dmp2000Dialog : public QDialog {
    Q_OBJECT

public:
    explicit Dmp2000Dialog(const Settings& settings, QWidget* parent = nullptr);
    // What is set, into the DMP2000's part of `settings`.
    void store(Settings& settings) const;

private:
    QComboBox* paper_ = nullptr;
    QSpinBox* lever_ = nullptr;
    QComboBox* country_ = nullptr;      // DS1-1 to 3
    std::vector<std::pair<QCheckBox*, int>> switches_;  // each with its bit: DS1 0-7, DS2 8-17
    int unshown_ = 0;                   // the switches not shown, as they were
};

// Which settings go into a profile: WinAPE's "Select Profile Settings"
// window, a tree of the settings with a box to tick for each.
class ProfilePartsDialog : public QDialog {
    Q_OBJECT

public:
    explicit ProfilePartsDialog(QWidget* parent = nullptr);

    // The settings ticked, as Settings::Part bits.
    unsigned parts() const;

private:
    QTreeWidget* tree_ = nullptr;
};

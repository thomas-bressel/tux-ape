#pragma once

#include <functional>
#include <span>
#include <vector>

#include <QKeySequence>
#include <QHash>
#include <QList>
#include <QMainWindow>
#include <QPointer>

#include "discmanager.h"
#include "settings.h"

class DiscManager;
namespace tuxape {
struct WinApeSession;
}
class Emulator;
class QAction;
class QFrame;
class QLabel;
class QMenu;
class QToolButton;
class AssemblerDialog;
class PrinterWindow;
class QDialog;
class BreakpointsDialog;
class TimersDialog;
class DebuggerDialog;
class GraphicsDialog;
class PluginManager;
class RegistersDialog;
class AsicDialog;
class C4cpcDialog;
class FdcDialog;
class ScreenWidget;
class TapeDialog;
enum class IconId;

// The emulator window, laid out like WinAPE's: the menus, the emulated
// screen, and the control panel with its buttons, drive lights and timing
// read-out along the bottom.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(Emulator* emulator, QWidget* parent = nullptr);
    ~MainWindow() override;

    ScreenWidget* screen() const { return screen_; }
    DiscManager* discs() const { return discs_; }
    // The debugger's window, once the machine has been paused; else null.
    DebuggerDialog* debugger() const { return debugger_; }
    AssemblerDialog* assembler() const { return assembler_; }
    RegistersDialog* registers() const { return registers_; }
    AsicDialog* asicRegisters() const { return asicRegisters_; }
    FdcDialog* discController() const { return discController_; }
    BreakpointsDialog* breakpoints() const { return breakpoints_; }
    TimersDialog* timers() const { return timers_; }
    GraphicsDialog* graphics() const { return graphics_; }

    // Puts a disc image in a drive, reporting problems to the user.
    // Returns false if it could not be done.
    bool insertDiscFile(int drive, const QString& path);
    // Reads or writes a snapshot of the machine, reporting problems to the
    // user. Return false if it could not be done.
    bool loadSnapshotFile(const QString& path);
    bool saveSnapshotFile(const QString& path);
    // TuxAPE's own: F5 keeps the machine's state as it is now, F6 takes it
    // back there. One state for each program, named after it: the Plus's
    // cartridge, the disc in A:, the tape, the snapshot loaded, or
    // "quicksave" for none; in Settings::saveStatesFolder(). It holds the
    // memory the machine has, 64K, 128K or more, and a Plus's ASIC; the
    // cartridge stays the one that is in.
    QString quickStatePath() const;
    bool quickSaveState();
    bool quickLoadState();
    // Settings > Language: the windows in another language. TuxAPE starts
    // again for that, the machine as it is: what the next TuxAPE is to be
    // started with is in restartArguments(), once the window has closed.
    void changeLanguage(const QString& code);
    // The arguments that give the next TuxAPE the machine as it is now:
    // its state (written to a file for it), the discs in the drives, the
    // tape. Empty if the state could not be written.
    QStringList startAgainArguments();
    QStringList restartArguments() const { return restartArguments_; }
    // What the arguments of startAgainArguments() ask for, the discs and
    // tape put in first: the state is loaded, then its file deleted.
    bool resumeFrom(const QString& stateFile);
    // Puts a tape (a CDT file) in the deck, rewound and with Play pressed:
    // it runs when the CPC starts the motor.
    bool insertTapeFile(const QString& path);
    // Record: what the machine writes to tape from now on goes into a CDT
    // file, written when the recording is stopped; the deck then holds it,
    // ready to be loaded. Stopping gives false if the file could not be
    // written, or if nothing was written to the tape, which leaves no file.
    bool recordTape(const QString& path);
    bool stopTapeRecording();
    QString tapeRecording() const { return tapeRecording_; }  // the file, while recording
    // Records a session to a file, from the machine's present state or
    // from a cold reset, until stopSessionRecording(); and plays one back.
    // Problems are reported to the user.
    void startSessionRecording(const QString& path, bool fromColdReset);
    bool stopSessionRecording();
    bool playSessionFile(const QString& path);
    // `folder`, when the session comes from a file: where it is, for the
    // discs a session of WinAPE's names to be looked for beside it first.
    bool playSessionData(std::span<const uint8_t> data, const QString& name, const QString& folder = QString());
    bool playWinApeSession(const tuxape::WinApeSession& session, const QString& name, const QString& folder);
    // Plugs a cartridge (a CPR file) in. The machine becomes a Plus if it
    // was not one, and starts afresh, as one does when its cartridge is
    // changed.
    bool insertCartridgeFile(const QString& path);
    // Puts a Dandanator cartridge (a .des or .rom file) in the expansion
    // port, in a free place if it has none there, and starts the machine on
    // it. An empty string if done; else why not.
    QString insertDandanatorFile(const QString& path);
    // The file of the program in the machine: of the discs in the drives,
    // the tape in the deck and the cartridge of a Plus, the one put in
    // last; if that one has gone, a disc before a tape, a tape before a
    // cartridge. The machine's own cartridge, out of the ROM folder, is no
    // program. Empty if there is none.
    QString programInMachine() const;

    // Puts the user's settings into effect. The window starts with the
    // defaults; it is for the application to load the saved ones.
    void applySettings(const Settings& settings);
    const Settings& settings() const { return settings_; }

    // TuxAPE's own: the windows where they were when TuxAPE last left
    // (Settings::windowPlaces). The main window first, before it is shown;
    // then those that were open, open again. Each goes on the screen it
    // was on, or, if that screen is not there, on the main window's; and
    // always whole on a screen there is, made smaller if it must be. Where
    // the windowing system places windows itself (Wayland), they keep
    // their size and the system chooses where they go.
    void placeMainWindow();
    void reopenWindows();

    // TuxAPE's own: the plugins of the plugins folder (see plugin.h). Those
    // loaded have their entries in the Plugins menu, which shows when there
    // is one, and their buttons on the control panel. Loading them is for
    // the application to ask for, once the settings say which are wanted.
    PluginManager* plugins() const { return plugins_; }
    void loadPlugins();
    QMenu* pluginsMenu() const { return pluginsMenu_; }

protected:
    void closeEvent(QCloseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    // What a plugin is given of the window (PluginHost), for as long as it
    // is loaded.
    class PluginLink;

    Emulator* emulator_;
    DiscManager* discs_;
    PluginManager* plugins_ = nullptr;
    QMenu* pluginsMenu_ = nullptr;
    QAction* pluginsEnd_ = nullptr;      // the line the plugins' entries come above
    QWidget* pluginButtons_ = nullptr;   // their buttons on the control panel
    // Their entries of Find Graphics' menu: kept here for the window to
    // have them when it is first shown.
    QList<QPointer<QAction>> pluginTilesActions_;
    void updatePluginsMenu();
    ScreenWidget* screen_ = nullptr;
    QWidget* controlPanel_ = nullptr;
    QLabel* statusLabel_ = nullptr;
    // A Gotek's front, with the drive lights when there is one.
    QWidget* gotekBox_ = nullptr;
    QLabel* gotekLabel_ = nullptr;
    class GotekPanel* gotekPanel_ = nullptr;
    DiscManager::GotekState gotekShown_;
    QFrame* driveLed_[DiscManager::kDrives] = {};
    QWidget* driveLedBox_[DiscManager::kDrives] = {};  // a light with its letter
    QMenu* driveMenu_[DiscManager::kDrives] = {};
    int litDrive_ = -1;
    QString discFolder_;  // where the last disc image was opened
    QString snapshotFolder_;  // where the last snapshot was read or written
    QString snapshotPath_;    // the file "Update Snapshot" writes to
    Settings settings_;
    QString autoTypeText_;  // what the Auto-Type window held last
    // The windows whose places are kept, by their names in windowPlaces.
    QHash<QObject*, QString> placeNames_;
    void placeWindow(QWidget* window, const QString& name);
    void notePlace(QWidget* window, bool open);
    void keepWhole(QWidget* window);

    QAction* runAction_ = nullptr;
    QAction* pauseAction_ = nullptr;
    QAction* resumeAction_ = nullptr;  // the Pause key, paused
    QAction* debuggerAction_ = nullptr;
    QAction* stepAction_ = nullptr;
    QAction* stepOverAction_ = nullptr;
    DebuggerDialog* debugger_ = nullptr;
    AssemblerDialog* assembler_ = nullptr;
    PrinterWindow* printer_ = nullptr;  // while a DMP2000 is on the printer's port
    RegistersDialog* registers_ = nullptr;
    AsicDialog* asicRegisters_ = nullptr;
    FdcDialog* discController_ = nullptr;
    C4cpcDialog* c4cpcDialog_ = nullptr;
    BreakpointsDialog* breakpoints_ = nullptr;
    TimersDialog* timers_ = nullptr;
    GraphicsDialog* graphics_ = nullptr;
    QAction* fullScreenAction_ = nullptr;
    QAction* pasteAction_ = nullptr;
    QAction* driveSetupAction_ = nullptr;
    QAction* swapAction_ = nullptr;
    QAction* loadSnapshotAction_ = nullptr;
    QAction* saveSnapshotAction_ = nullptr;
    QAction* updateSnapshotAction_ = nullptr;
    QAction* setupAction_ = nullptr;
    QAction* libraryAction_ = nullptr;
    QAction* assemblerAction_ = nullptr;
    QAction* helpAction_ = nullptr;
    QAction* amxMouseAction_ = nullptr;
    QAction* darkThemeAction_ = nullptr;
    QStringList restartArguments_;  // for the TuxAPE that comes next, if any
    QDialog* help_ = nullptr;
    QAction* registersAction_ = nullptr;
    QAction* cartridgeAction_ = nullptr;
    QAction* recordWavAction_ = nullptr;
    QAction* recordYmAction_ = nullptr;
    QAction* printerAction_ = nullptr;
    QAction* recordAviAction_ = nullptr;
    QAction* recordSessionAction_ = nullptr;
    QAction* playSessionAction_ = nullptr;
    QString sessionPath_;  // the file the session being recorded goes to
    QString recordingFolder_;
    QAction* tapeControlAction_ = nullptr;
    QAction* rewindTapeAction_ = nullptr;
    QAction* removeTapeAction_ = nullptr;
    QAction* playTapeAction_ = nullptr;
    QAction* recordTapeAction_ = nullptr;
    QAction* thumbnailAction_ = nullptr;
    QAction* multifaceAction_ = nullptr;
    QString lastProgram_;  // the disc, tape or cartridge last put in the machine
    QString tapeRecording_;
    TapeDialog* tapeDialog_ = nullptr;
    QString tapePath_;    // the file the tape in the deck came from
    QString tapeFolder_;  // where the last tape image was opened
    QString cartridgeFolder_;
    QString librarySearch_;    // what the Library window was last searching for
    int libraryFilters_ = 0;  // the Library's filter buttons that were down
    QString libraryCategory_;  // and the tab it was on
    int librarySortColumn_ = 0;  // and the order of its list
    Qt::SortOrder librarySortOrder_ = Qt::AscendingOrder;
    struct DriveActions {
        QAction* edit = nullptr;
        QAction* format = nullptr;
        QAction* flip = nullptr;
        QAction* remove = nullptr;
    } driveActions_[DiscManager::kDrives];

    // Adds a menu entry. Entries given no handler stand for WinAPE functions
    // that are not written yet; they show greyed out.
    QAction* addItem(QMenu* menu, const QString& text, const QKeySequence& shortcut = {},
                     std::function<void()> handler = nullptr);
    QToolButton* addButton(IconId icon, const QString& hint, QAction* action);

    void createMenus();
    void createControlPanel();
    void showContextMenu(const QPoint& pos);

    void setPaused(bool paused);
    // The machine paused by itself, on a breakpoint or at the end of a step.
    void machineStopped();
    void showDebugger();
    void showAssembler();
    void showPrinter();
    // The DMP2000's window, there while one is on the printer's port.
    void updatePrinterWindow(bool dmp2000);
    void printToAssembler();
    void showRegisters();
    void showAsicRegisters();
    void showDiscController();
    // The C4CPC: its window; in the cartridge port or out, with its card
    // and switches (kept in the settings); its card chosen.
    void showC4cpc();
    void setC4cpc(bool fitted, QString card, int switches);
    void chooseC4cpcCard();
    void showBreakpoints();
    void showDataAreas();
    void showTimers();
    void showHelp();
    QString helpText() const;
    void showGraphics();
    void updateDebugActions();
    // Shows the Setup window on one of its pages (SetupDialog::Page).
    void showSetup(int page);
    void setSpeed(int percent);
    void toggleFullScreen();
    // What surrounds the picture and how it is drawn, from the settings
    // for the window or for full screen, whichever it is now.
    void applyWindowOptions();
    void paste();
    void updateStats(int speedPercent, int framesPerSecond);

    // Disc drives.
    void chooseDisc(int drive);
    void newBlankDisc(int drive);
    void formatDisc(int drive);
    void removeDisc(int drive);
    void flipDisc(int drive);
    void swapDiscs();
    void driveSetup();
    // A Gotek in place of a drive, and the folder that is its USB key.
    void useGotek(int drive);
    void chooseGotekKey();
    void updateGotek();
    // Deals with unsaved changes before a disc leaves its drive. Returns
    // false if the user chose to cancel.
    bool saveBeforeLeaving(int drive);
    // Snapshots.
    void chooseSnapshot();
    void saveSnapshotAs();
    // The machine stands still while `ask` asks something of the user, and
    // goes on afterwards if it was running.
    void whilePaused(const std::function<void()>& ask);
    std::vector<uint8_t> snapshotBytes();
    // Screenshots and Auto-Type.
    void saveScreenshot();
    void thumbnailFromScreen();
    void autoType();
    void showLibrary();
    void chooseCartridge();
    void editDisc(int drive);
    // File > Record WAV and Record YM: a file is asked for and the
    // recording starts; chosen again, the entry ends it.
    void toggleWavRecording();
    void toggleYmRecording();
    void toggleAviRecording();
    // File > Record Session and Playback Session, each ended by choosing
    // its entry again.
    void toggleSessionRecording();
    void toggleSessionPlayback();
    // The cassette deck.
    void chooseTape();
    void removeTape();
    void pressRecord();
    bool finishTapeRecording(bool intoDeck);
    void showTapeControl();
    void updateTapeActions();
    // A snapshot or a tape given as what its file holds; `name` is what the
    // user is told it is.
    bool loadSnapshotData(std::span<const uint8_t> data, const QString& name);
    bool insertTapeData(std::span<const uint8_t> data, const QString& name);
    void updateDiscActions();
    void updateDriveLights();
    void report(const QString& error);
};

#include "mainwindow.h"

#include <functional>
#include <algorithm>
#include <cstring>
#include <QTextBrowser>
#include <QTextCursor>
#include <QActionGroup>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QMimeData>
#include <QPointer>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>

#include "assemblerdialog.h"
#include "help.h"
#include "breakpointsdialog.h"
#include "debuggerdialog.h"
#include "graphicsdialog.h"
#include "programfolder.h"
#include "printerwindow.h"
#include "registersdialog.h"
#include "asicdialog.h"
#include "c4cpcdialog.h"
#include "fdcdialog.h"
#include "discdialogs.h"
#include "disceditordialog.h"
#include "discmanager.h"
#include "gotekpanel.h"
#include "emulator.h"
#include "icons.h"
#include "language.h"
#include "librarydialog.h"
#include "pluginmanager.h"
#include "screenwidget.h"
#include "setupdialog.h"
#include "tapedialog.h"
#include "theme.h"
#include "tooldialogs.h"

#include "core/version.h"
#include "core/cartridge.h"
#include "core/discfiles.h"
#include "core/files.h"
#include "core/session.h"
#include "core/setup.h"
#include "core/snapshot.h"
#include "core/winape_session.h"

namespace {

constexpr int kPanelHeight = 30;
constexpr int kButtonSize = 26;

// The drives' lights. Their edge is of the text's colour, to show on any
// window; lit and unlit differ by far more than their hue.
const char kLedOff[] = "background-color: #500000; border: 1px solid palette(window-text);";
const char kLedOn[] = "background-color: #ff2020; border: 1px solid palette(window-text);";

QString discFilter()
{
    return MainWindow::tr("Disc files (*.dsk *.hfe);;All files (*)");
}

QString snapshotFilter()
{
    return MainWindow::tr("Snapshot files (*.sna);;All files (*)");
}

QChar driveLetter(int drive)
{
    return QLatin1Char(static_cast<char>('A' + drive));
}

QFrame* separator(QWidget* parent)
{
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setFrameShadow(QFrame::Sunken);
    line->setFixedHeight(kButtonSize);
    return line;
}

}  // namespace

// A loaded plugin's hold on the window: the machine through the window's
// own ways, and a place in the Plugins menu and on the control panel for
// what the plugin adds, which goes when the plugin does.
class MainWindow::PluginLink : public PluginSession {
public:
    PluginLink(MainWindow* window, const QString& id)
        : window_(window)
        , id_(id)
    {
    }

    ~PluginLink() override
    {
        for (const QPointer<QObject>& added : added_)
            delete added;
        window_->updatePluginsMenu();
    }

    QWidget* window() override { return window_; }

    QAction* addAction(const QString& text, const QKeySequence& shortcut) override
    {
        auto* action = new QAction(text, window_);
        if (!shortcut.isEmpty()) {
            action->setShortcut(shortcut);
            // On the window too, as the keys of the other menus are: they
            // work when the menu bar is hidden.
            window_->addAction(action);
        }
        window_->pluginsMenu_->insertAction(window_->pluginsEnd_, action);
        added_ << action;
        window_->updatePluginsMenu();
        return action;
    }

    void addButton(QAction* action, const QIcon& icon) override
    {
        // Asked again for the same entry, its button takes the new picture.
        if (QToolButton* there = buttons_.value(action)) {
            there->setIcon(icon);
            return;
        }
        auto* button = new QToolButton(window_->pluginButtons_);
        buttons_.insert(action, button);
        button->setIcon(icon);
        button->setIconSize(QSize(20, 20));
        button->setFixedSize(kButtonSize, kButtonSize);
        button->setAutoRaise(true);
        // The buttons must not take the keyboard away from the emulated machine.
        button->setFocusPolicy(Qt::NoFocus);
        const auto follow = [button, action] {
            QString hint = QString(action->text()).remove('&').remove("...");
            if (!action->shortcut().isEmpty())
                hint += " (" + action->shortcut().toString(QKeySequence::NativeText) + ')';
            button->setToolTip(hint);
            button->setEnabled(action->isEnabled());
        };
        QObject::connect(button, &QToolButton::clicked, action, &QAction::trigger);
        QObject::connect(action, &QAction::changed, button, follow);
        follow();
        window_->pluginButtons_->layout()->addWidget(button);
        added_ << button;
        window_->updatePluginsMenu();
    }

    bool insertDisc(int drive, const QString& path) override
    {
        return drive >= 0 && drive < window_->discs_->drives() && window_->saveBeforeLeaving(drive)
               && window_->insertDiscFile(drive, path);
    }

    bool loadSnapshot(const QString& path) override { return window_->loadSnapshotFile(path); }
    void autoType(const QString& text) override { window_->emulator_->autoType(text); }
    void reset(bool cold) override { window_->emulator_->reset(cold); }

    QByteArray readMemory(int address, int size) override
    {
        QByteArray bytes(std::clamp(size, 0, 0x10000), '\0');
        window_->emulator_->withMachine([&](tuxape::Cpc& cpc) {
            for (qsizetype i = 0; i < bytes.size(); ++i)
                bytes[i] = static_cast<char>(cpc.memory().readRam(static_cast<uint16_t>(address + i)));
        });
        return bytes;
    }

    tuxape::PluginScreen screen() override
    {
        tuxape::PluginScreen screen;
        window_->emulator_->withMachine([&](tuxape::Cpc& cpc) {
            screen.mode = cpc.gateArray().mode() & 3;
            for (int pen = 0; pen <= 16; ++pen)
                screen.inks << cpc.gateArray().ink(pen);
            if (cpc.plus() && cpc.asic().unlocked())
                for (int pen = 0; pen <= 16; ++pen)
                    screen.plusColours << cpc.asic().colour(pen);
            // The CRTC counts characters; a character is two bytes of the
            // 16K its address picks.
            const int start = (cpc.crtc().reg(12) & 0x3F) << 8 | cpc.crtc().reg(13);
            screen.address = (start & 0x3000) << 2 | (start & 0x03FF) << 1;
            screen.crtcStart = start;
            screen.columns = cpc.crtc().reg(1);
            screen.rows = cpc.crtc().reg(6) & 0x7F;
            screen.rowHeight = (cpc.crtc().reg(9) & 0x1F) + 1;
        });
        return screen;
    }

    void openInAssembler(const QString& path) override
    {
        window_->showAssembler();
        window_->assembler_->openFile(path);
    }

    QString dataFolder() override
    {
        const QString folder = QFileInfo(Settings::file()).absolutePath() + "/Plugins/" + id_;
        QDir().mkpath(folder);
        return folder;
    }

    bool assembleAndRun(const QString& path) override
    {
        window_->showAssembler();
        return window_->assembler_->openFile(path) && window_->assembler_->run();
    }

    QAction* addTilesAction(const QString& text) override
    {
        auto* action = new QAction(text, window_);
        // Nothing is selected in a window that is not there yet.
        action->setEnabled(false);
        // Those of plugins that were stopped are no longer.
        window_->pluginTilesActions_.removeIf([](const QPointer<QAction>& gone) { return gone.isNull(); });
        window_->pluginTilesActions_ << action;
        if (window_->graphics_)
            window_->graphics_->addExtraAction(action);
        added_ << action;
        return action;
    }

    tuxape::PluginTiles selectedTiles() override
    {
        tuxape::PluginTiles tiles;
        const GraphicsDialog* graphics = window_->graphics_;
        if (!graphics || graphics->selectionCount() == 0)
            return tiles;
        tiles.bytes = graphics->selectionBytes();
        tiles.count = graphics->selectionCount();
        tiles.width = graphics->tileWidth();
        tiles.height = graphics->tileHeight();
        tiles.address = static_cast<int>(graphics->tileAddress(graphics->selectionStart()));
        tiles.mode = graphics->mode();
        return tiles;
    }

    int drives() override { return window_->discs_->drives(); }

    tuxape::PluginDisc disc(int drive) override
    {
        tuxape::PluginDisc disc;
        if (drive < 0 || drive >= window_->discs_->drives())
            return disc;
        disc.name = QFileInfo(window_->discs_->info(drive).path).fileName();
        window_->emulator_->withMachine([&](tuxape::Cpc& cpc) {
            tuxape::Disc* inside = cpc.fdc().drive(drive).disc.get();
            disc.present = inside != nullptr;
            if (!inside)
                return;
            const tuxape::DiscFiles files(*inside);
            if (!files.valid())
                return;
            disc.writable = !inside->writeProtected;
            disc.freeBytes = files.freeBytes();
            for (const tuxape::DiscFile& file : files.list())
                if (file.user == 0)
                    disc.files << QString::fromStdString(file.name);
        });
        return disc;
    }

    QString putFile(int drive, const QString& name, const QByteArray& content) override
    {
        if (drive < 0 || drive >= window_->discs_->drives())
            return MainWindow::tr("The machine has no drive %1:.").arg(driveLetter(drive));
        const std::string file = name.toUpper().toStdString();
        if (!tuxape::DiscFiles::directoryName(file))
            return MainWindow::tr("%1 is not a name a file can have on a disc.").arg(name);
        const auto bytes = std::span(reinterpret_cast<const uint8_t*>(content.constData()), static_cast<size_t>(content.size()));
        return window_->emulator_->withMachine([&](tuxape::Cpc& cpc) {
            tuxape::Disc* disc = cpc.fdc().drive(drive).disc.get();
            if (!disc)
                return MainWindow::tr("There is no disc in drive %1:.").arg(driveLetter(drive));
            if (disc->writeProtected)
                return MainWindow::tr("The disc in drive %1: cannot be written to.").arg(driveLetter(drive));
            tuxape::DiscFiles files(*disc);
            if (!files.valid())
                return MainWindow::tr("The format of the disc in drive %1: is not one files can be put on.")
                    .arg(driveLetter(drive));
            return files.write(file, bytes) ? QString()
                                            : MainWindow::tr("There is no room for %1 on the disc in drive %2:.")
                                                  .arg(name.toUpper())
                                                  .arg(driveLetter(drive));
        });
    }

    QObject* plugin(const QString& id) override { return window_->plugins_->instance(id); }

    QString language() override { return currentLanguage(); }

    bool saveSnapshot(const QString& path) override { return window_->saveSnapshotFile(path); }
    QString insertDandanator(const QString& path) override { return window_->insertDandanatorFile(path); }

private:
    MainWindow* window_;
    QString id_;
    QList<QPointer<QObject>> added_;
    QHash<QAction*, QPointer<QToolButton>> buttons_;
};

MainWindow::MainWindow(Emulator* emulator, QWidget* parent)
    : QMainWindow(parent)
    , emulator_(emulator)
    , discs_(new DiscManager(emulator, this))
{
    // The version is in the title bar, not on the welcome picture.
    setWindowTitle(QStringLiteral("TuxAPE %1").arg(QString::fromLatin1(tuxape::versionString())));
    setAcceptDrops(true);
    // The other windows' Help buttons come here.
    setHelpHandler([self = QPointer<MainWindow>(this)] {
        if (self)
            self->showHelp();
    });

    auto* central = new QWidget(this);
    auto* layout = new QVBoxLayout(central);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    screen_ = new ScreenWidget(emulator_, central);
    screen_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(screen_, &QWidget::customContextMenuRequested, this, &MainWindow::showContextMenu);
    // The whole raster, or the part WinAPE shows: the window follows the
    // picture's size.
    connect(screen_, &ScreenWidget::pictureSizeChanged, this, [this] {
        if (!isFullScreen() && !isMaximized())
            QTimer::singleShot(0, this, [this] { adjustSize(); });
    });
    layout->addWidget(screen_, 1);

    createMenus();
    createControlPanel();
    layout->addWidget(controlPanel_);
    setCentralWidget(central);
    // The plugins are found now; they are loaded when the application asks.
    plugins_ = new PluginManager([this](const QString& id) { return std::make_unique<PluginLink>(this, id); }, this);
    // The user's word on who to let in, given in the Setup window or as a
    // plugin is installed, is kept at once.
    connect(plugins_, &PluginManager::trustChanged, this, [this] {
        settings_.trustedAuthors = plugins_->trustedAuthors();
        settings_.allowedPlugins = plugins_->allowedPlugins();
        settings_.pluginConsentAsked = true;
        if (!settings_.save())
            report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    });

    connect(emulator_, &Emulator::statsChanged, this, &MainWindow::updateStats, Qt::QueuedConnection);
    connect(emulator_, &Emulator::stopped, this, &MainWindow::machineStopped, Qt::QueuedConnection);
    connect(emulator_, &Emulator::printerOutput, this, &MainWindow::printToAssembler, Qt::QueuedConnection);
    connect(emulator_, &Emulator::playbackFinished, this, [this] { playSessionAction_->setChecked(false); },
            Qt::QueuedConnection);
    connect(QApplication::clipboard(), &QClipboard::dataChanged, this,
            [this] { pasteAction_->setEnabled(!QApplication::clipboard()->text().isEmpty()); });
    connect(discs_, &DiscManager::changed, this, &MainWindow::updateDiscActions);
    updateDiscActions();
    // Where the Gotek is and its key are kept at once.
    connect(discs_, &DiscManager::gotekChanged, this, [this] {
        settings_.gotekDrive = discs_->gotekDrive();
        settings_.gotekKey = discs_->gotekKey();
        if (!settings_.save())
            report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
        updateGotek();
    });

    auto* lights = new QTimer(this);
    connect(lights, &QTimer::timeout, this, &MainWindow::updateDriveLights);
    lights->start(50);

    setPaused(false);
    screen_->setFocus();
    // Open at the picture's natural size. (Left to itself Qt caps a new
    // window at two thirds of the screen.)
    resize(sizeHint());
}

MainWindow::~MainWindow()
{
    // While there is still a window for them to let go of.
    plugins_->stopAll();
}

void MainWindow::loadPlugins()
{
    plugins_->setDisabled(settings_.disabledPlugins);
    plugins_->setTrust(settings_.trustedAuthors, settings_.allowedPlugins);
    plugins_->start();
    // The plugins installed before TuxAPE asked who to let in are let in as
    // they are now: the user put them there.
    if (!settings_.pluginConsentAsked) {
        settings_.pluginConsentAsked = true;
        plugins_->allowAll();
        settings_.allowedPlugins = plugins_->allowedPlugins();
        settings_.save();
    }
}

// The Plugins menu and the plugins' part of the control panel are there
// when a plugin has put something in them.
void MainWindow::updatePluginsMenu()
{
    pluginsMenu_->menuAction()->setVisible(pluginsMenu_->actions().constFirst() != pluginsEnd_);
    pluginButtons_->setVisible(pluginButtons_->layout()->count() > 1);
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    for (int drive = 0; drive < DiscManager::kDrives; ++drive) {
        if (!saveBeforeLeaving(drive)) {
            event->ignore();
            return;
        }
        report(discs_->saveSpare(drive));
    }
    if (assembler_ && !assembler_->saveBeforeLeaving()) {
        event->ignore();
        return;
    }
    finishTapeRecording(false);
    // Where the windows are, and which are open, for the next time.
    notePlace(this, true);
    for (auto it = placeNames_.cbegin(); it != placeNames_.cend(); ++it)
        if (auto* window = qobject_cast<QWidget*>(it.key()); window && window->isVisible())
            notePlace(window, true);
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    emulator_->stop();
    event->accept();
}

// ---- Where the windows go ----------------------------------------------------

namespace {

// Where the windowing system lets a program place its windows.
bool windowsPlaceable()
{
    return !QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
}

// The room a window's title bar takes above it, before it is shown and
// its frame is known.
constexpr int kTitleRoom = 40;

}  // namespace

void MainWindow::placeMainWindow()
{
    placeWindow(this, QStringLiteral("Main"));
}

void MainWindow::reopenWindows()
{
    const auto wasOpen = [this](const char* name) { return settings_.windowPlaces.value(name).open; };
    if (wasOpen("Registers"))
        showRegisters();
    if (wasOpen("Asic"))
        showAsicRegisters();
    if (wasOpen("Graphics"))
        showGraphics();
    if (wasOpen("Assembler"))
        showAssembler();
    if (wasOpen("Printer") && printer_)
        printer_->show();
    // One that goes away while the machine runs waits for it to stop.
    if (wasOpen("Debugger") && (emulator_->isPaused() || !settings_.debuggerHideOnRun))
        showDebugger();
    keepWhole(this);
    // The main window keeps the keys.
    activateWindow();
    raise();
}

// Once a window is up and its frame known: whole on its screen, frame and
// all, made smaller if it must be.
void MainWindow::keepWhole(QWidget* window)
{
    QScreen* screen = window->screen();
    if (!screen || window->isMaximized() || window->isFullScreen() || !window->isVisible())
        return;
    const QRect area = screen->availableGeometry();
    const QRect frame = window->frameGeometry(), inner = window->geometry();
    const QMargins margins(inner.left() - frame.left(), inner.top() - frame.top(), frame.right() - inner.right(),
                           frame.bottom() - inner.bottom());
    const QSize size = window->size().boundedTo(area.size().shrunkBy(margins)).expandedTo(window->minimumSize());
    if (size != window->size())
        window->resize(size);
    if (!windowsPlaceable())
        return;
    const QSize whole = size.grownBy(margins);
    const QPoint at(std::clamp(frame.left(), area.left(), std::max(area.left(), area.right() + 1 - whole.width())),
                    std::clamp(frame.top(), area.top(), std::max(area.top(), area.bottom() + 1 - whole.height())));
    if (at != frame.topLeft())
        window->move(at);
}

void MainWindow::placeWindow(QWidget* window, const QString& name)
{
    if (window != this) {
        placeNames_.insert(window, name);
        window->installEventFilter(this);
    }
    const Settings::WindowPlace place = settings_.windowPlaces.value(name);
    if (!place.known())
        return;
    // Its own screen, if it is there; else the main window's.
    QScreen* screen = nullptr;
    for (QScreen* each : QGuiApplication::screens())
        if (each->name() == place.screen)
            screen = each;
    const bool found = screen != nullptr;
    if (!screen)
        screen = window != this && QWidget::screen() ? QWidget::screen() : QGuiApplication::primaryScreen();
    if (!screen)
        return;
    const QRect area = screen->availableGeometry();
    // Whole on that screen: smaller if it must be, never smaller than it
    // can be.
    const QSize most(area.width(), std::max(1, area.height() - kTitleRoom));
    const QSize size = place.size.boundedTo(most).expandedTo(window->minimumSize());
    window->resize(size);
    if (windowsPlaceable()) {
        // Where it was on its screen; on another, where it was over the
        // main window, or as near as the screen lets it.
        QPoint at = screen->geometry().topLeft() + place.offset;
        if (!found && window != this) {
            const Settings::WindowPlace main = settings_.windowPlaces.value("Main");
            at = frameGeometry().topLeft() + (place.offset - main.offset);
        }
        const int right = std::max(area.left(), area.right() + 1 - size.width());
        const int bottom = std::max(area.top(), area.bottom() + 1 - size.height() - kTitleRoom);
        window->move(std::clamp(at.x(), area.left(), right), std::clamp(at.y(), area.top(), bottom));
    }
    if (place.maximized)
        window->setWindowState(window->windowState() | Qt::WindowMaximized);
}

void MainWindow::notePlace(QWidget* window, bool open)
{
    const QString name = window == this ? QStringLiteral("Main") : placeNames_.value(window);
    if (name.isEmpty())
        return;
    QScreen* screen = window->screen();
    Settings::WindowPlace place;
    place.open = open;
    place.maximized = window->isMaximized();
    place.screen = screen ? screen->name() : QString();
    // The place it has when not maximized.
    const QRect normal = window->isMaximized() && window->normalGeometry().isValid() ? window->normalGeometry() : window->geometry();
    const QPoint corner = window->isMaximized() ? normal.topLeft() : window->frameGeometry().topLeft();
    place.offset = screen ? corner - screen->geometry().topLeft() : corner;
    place.size = normal.size();
    // Where the system places windows, their places are not known: the
    // size and the screen are.
    if (!windowsPlaceable())
        place.offset = settings_.windowPlaces.value(name).offset;
    settings_.windowPlaces.insert(name, place);
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    // A window closed: where it was, for when it opens again.
    if (event->type() == QEvent::Hide && placeNames_.contains(watched))
        if (auto* window = qobject_cast<QWidget*>(watched); window && !window->isVisible())
            notePlace(window, false);
    // A window opened: whole on its screen once its frame is known.
    if (event->type() == QEvent::Show && placeNames_.contains(watched))
        if (QPointer<QWidget> window = qobject_cast<QWidget*>(watched))
            QTimer::singleShot(0, this, [this, window] {
                if (window)
                    keepWhole(window);
            });
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent* event)
{
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent* event)
{
    // A dropped disc image goes into drive A:, a second one into B:. A
    // snapshot is loaded, a tape put in the deck.
    int drive = 0;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (!url.isLocalFile())
            continue;
        const QString path = url.toLocalFile();
        if (QFileInfo(path).suffix().compare(QLatin1String("sna"), Qt::CaseInsensitive) == 0) {
            loadSnapshotFile(path);
            continue;
        }
        if (QStringList{"cdt", "tzx", "wav", "voc"}.contains(QFileInfo(path).suffix().toLower())) {
            insertTapeFile(path);
            continue;
        }
        if (QFileInfo(path).suffix().compare(QLatin1String("cpr"), Qt::CaseInsensitive) == 0) {
            insertCartridgeFile(path);
            continue;
        }
        if (drive >= discs_->drives())
            continue;
        if (saveBeforeLeaving(drive) && insertDiscFile(drive, path))
            ++drive;
    }
    event->acceptProposedAction();
}

QAction* MainWindow::addItem(QMenu* menu, const QString& text, const QKeySequence& shortcut,
                             std::function<void()> handler)
{
    QAction* action = menu->addAction(text);
    if (!shortcut.isEmpty()) {
        action->setShortcut(shortcut);
        // Registered on the window too, so the shortcut still works when
        // the menu bar is hidden.
        addAction(action);
    }
    if (handler)
        connect(action, &QAction::triggered, this, std::move(handler));
    else
        action->setEnabled(false);
    return action;
}

void MainWindow::createMenus()
{
    using Qt::CTRL;
    using Qt::SHIFT;

    // ---- File ----
    QMenu* file = menuBar()->addMenu(tr("&File"));
    // TuxAPE's own: WinAPE has no library.
    // TuxAPE's own entries have function keys too, as all of WinAPE's do:
    // the other keys are the CPC's, with CONTROL or without (see
    // ScreenWidget::isCpcKey).
    libraryAction_ = addItem(file, tr("Li&brary..."), Qt::Key_F4, [this] { showLibrary(); });
    file->addSeparator();
    // C: and D: are there with "Enable Four Drives", and have no keys.
    const char* driveNames[DiscManager::kDrives] = {QT_TR_NOOP("Drive &A:"), QT_TR_NOOP("Drive &B:"),
                                                    QT_TR_NOOP("Drive &C:"), QT_TR_NOOP("Drive &D:")};
    for (int drive = 0; drive < DiscManager::kDrives; ++drive) {
        const Qt::Key key = drive == 0 ? Qt::Key_F1 : Qt::Key_F2;
        QMenu* menu = file->addMenu(tr(driveNames[drive]));
        driveMenu_[drive] = menu;
        if (drive >= 2) {
            menu->menuAction()->setVisible(false);
            addItem(menu, tr("&Insert Disc Image..."), {}, [this, drive] { chooseDisc(drive); });
            addItem(menu, tr("&New Blank Disc..."), {}, [this, drive] { newBlankDisc(drive); });
            driveActions_[drive].format = addItem(menu, tr("&Format Disc Image..."), {}, [this, drive] { formatDisc(drive); });
            driveActions_[drive].edit = addItem(menu, tr("&Edit Disc..."), {}, [this, drive] { editDisc(drive); });
            driveActions_[drive].flip = addItem(menu, tr("F&lip Disc"), {}, [this, drive] { flipDisc(drive); });
            driveActions_[drive].remove = addItem(menu, tr("&Remove Disc"), {}, [this, drive] { removeDisc(drive); });
            continue;
        }
        addItem(menu, tr("&Insert Disc Image..."), CTRL | key, [this, drive] { chooseDisc(drive); });
        addItem(menu, tr("&New Blank Disc..."), {}, [this, drive] { newBlankDisc(drive); });
        driveActions_[drive].format =
            addItem(menu, tr("&Format Disc Image..."), {}, [this, drive] { formatDisc(drive); });
        driveActions_[drive].edit =
            addItem(menu, tr("&Edit Disc..."), SHIFT | CTRL | key, [this, drive] { editDisc(drive); });
        driveActions_[drive].flip = addItem(menu, tr("F&lip Disc"), SHIFT | key, [this, drive] { flipDisc(drive); });
        driveActions_[drive].remove = addItem(menu, tr("&Remove Disc"), {}, [this, drive] { removeDisc(drive); });
    }
    swapAction_ = addItem(file, tr("&Swap Discs A: and B:"), SHIFT | CTRL | Qt::Key_F3, [this] { swapDiscs(); });
    driveSetupAction_ = addItem(file, tr("&Drive Setup..."), Qt::Key_F2, [this] { driveSetup(); });
    cartridgeAction_ = addItem(file, tr("Load &Cartridge..."), CTRL | Qt::Key_F3, [this] { chooseCartridge(); });
    addItem(file, tr("C4C&PC Cartridge..."), {}, [this] { showC4cpc(); });
    QMenu* tape = file->addMenu(tr("&Tape"));
    tapeControlAction_ = addItem(tape, tr("&Show Tape Control"), {}, [this] { showTapeControl(); });
    addItem(tape, tr("&Insert Tape Image..."), CTRL | Qt::Key_F4, [this] { chooseTape(); });
    auto deck = [this](auto&& act) {
        return [this, act] {
            emulator_->withMachine([&](tuxape::Cpc& cpc) { act(cpc.tape(), cpc.microseconds()); });
            updateTapeActions();
        };
    };
    rewindTapeAction_ =
        addItem(tape, tr("Re&wind Tape"), {}, deck([](tuxape::TapeDeck& d, uint64_t now) { d.rewind(now); }));
    removeTapeAction_ = addItem(tape, tr("R&emove Tape"), {}, [this] { removeTape(); });
    playTapeAction_ = addItem(tape, tr("&Press Play"), {}, deck([](tuxape::TapeDeck& d, uint64_t now) { d.play(now); }));
    recordTapeAction_ = addItem(tape, tr("Press &Record"), {}, [this] { pressRecord(); });
    recordTapeAction_->setCheckable(true);
    connect(tape, &QMenu::aboutToShow, this, &MainWindow::updateTapeActions);
    updateTapeActions();
    file->addSeparator();
    // TuxAPE's own: F5 and F6 keep the state and take it back, for players;
    // the snapshots' windows are on Ctrl.
    addItem(file, tr("&Quick Save State"), Qt::Key_F5, [this] { quickSaveState(); });
    addItem(file, tr("Quick Loa&d State"), Qt::Key_F6, [this] { quickLoadState(); });
    loadSnapshotAction_ = addItem(file, tr("&Load Snapshot..."), CTRL | Qt::Key_F5, [this] { chooseSnapshot(); });
    saveSnapshotAction_ = addItem(file, tr("Save S&napshot..."), CTRL | Qt::Key_F6, [this] { saveSnapshotAs(); });
    // Writes again to the snapshot last loaded or saved. On Shift, not on
    // WinAPE's Ctrl+Alt: under Linux, Ctrl+Alt and a function key go to a
    // text console.
    updateSnapshotAction_ = addItem(file, tr("&Update Snapshot"), SHIFT | Qt::Key_F6,
                                    [this] { saveSnapshotFile(snapshotPath_); });
    updateSnapshotAction_->setEnabled(false);
    file->addSeparator();
    playSessionAction_ = addItem(file, tr("Playbac&k Session..."), {}, [this] { toggleSessionPlayback(); });
    recordSessionAction_ = addItem(file, tr("&Record Session..."), {}, [this] { toggleSessionRecording(); });
    playSessionAction_->setCheckable(true);
    recordSessionAction_->setCheckable(true);
    file->addSeparator();
    addItem(file, tr("Save Screens&hot..."), CTRL | Qt::Key_F7, [this] { saveScreenshot(); });
    // TuxAPE's own: the Print Screen key makes the picture on the screen
    // the Library's thumbnail of the program in the machine. A desktop
    // that keeps that key for itself leaves it with Ctrl.
    thumbnailAction_ = addItem(file, tr("Screen to &Thumbnail"), Qt::Key_Print, [this] { thumbnailFromScreen(); });
    // Ctrl+F8 as well, beside the screenshot's Ctrl+F7: a key no desktop
    // holds back.
    thumbnailAction_->setShortcuts(
        {QKeySequence(CTRL | Qt::Key_F8), QKeySequence(Qt::Key_Print), QKeySequence(CTRL | Qt::Key_Print)});
    recordAviAction_ = addItem(file, tr("R&ecord AVI..."), {}, [this] { toggleAviRecording(); });
    recordAviAction_->setCheckable(true);
    recordWavAction_ = addItem(file, tr("Record &WAV..."), {}, [this] { toggleWavRecording(); });
    recordYmAction_ = addItem(file, tr("Record &YM..."), {}, [this] { toggleYmRecording(); });
    // Ticked while the recording runs.
    recordWavAction_->setCheckable(true);
    recordYmAction_->setCheckable(true);
    file->addSeparator();
    // The DMP2000's window: there when it is on the printer's port
    // (Settings, Other), shown by itself when it prints.
    printerAction_ = addItem(file, tr("Pr&inter..."), {}, [this] { showPrinter(); });
    printerAction_->setEnabled(false);
    // Shift+F5, not WinAPE's Ctrl+Alt+F5 (see Update Snapshot).
    addItem(file, tr("Aut&o Type..."), SHIFT | Qt::Key_F5, [this] { autoType(); });
    pasteAction_ = addItem(file, tr("&Paste"), CTRL | Qt::Key_F11, [this] { paste(); });
    pasteAction_->setEnabled(!QApplication::clipboard()->text().isEmpty());
    file->addSeparator();
    addItem(file, tr("E&xit"), {}, [this] { close(); });

    // ---- Settings ----
    QMenu* settings = menuBar()->addMenu(tr("&Settings"));
    setupAction_ = addItem(settings, tr("&General"), {}, [this] { showSetup(SetupDialog::General); });
    // WinAPE opens its Setup window on F12 without saying so in the menu.
    auto* setupKey = new QAction(this);
    setupKey->setShortcut(Qt::Key_F12);
    connect(setupKey, &QAction::triggered, setupAction_, &QAction::trigger);
    addAction(setupKey);
    addItem(settings, tr("&Display"), {}, [this] { showSetup(SetupDialog::Display); });
    addItem(settings, tr("&Sound"), {}, [this] { showSetup(SetupDialog::Sound); });
    addItem(settings, tr("&Memory"), {}, [this] { showSetup(SetupDialog::Memory); });
    addItem(settings, tr("&Input"), {}, [this] { showSetup(SetupDialog::Input); });
    addItem(settings, tr("&Other"), {}, [this] { showSetup(SetupDialog::Other); });
    // TuxAPE's own: the page plugins are installed on.
    addItem(settings, tr("&Plugins"), {}, [this] { showSetup(SetupDialog::Plugins); });
    settings->addSeparator();
    addItem(settings, tr("&Normal Speed (100%)"), SHIFT | Qt::Key_F3, [this] { setSpeed(100); });
    addItem(settings, tr("&High Speed (1000%)"), SHIFT | Qt::Key_F4, [this] { setSpeed(1000); });
    settings->addSeparator();
    fullScreenAction_ = addItem(settings, tr("&Full Screen"), Qt::Key_F10, [this] { toggleFullScreen(); });
    addItem(settings, tr("&Reset"), CTRL | Qt::Key_F9, [this] { emulator_->reset(false); });
    addItem(settings, tr("&Cold Reset"), SHIFT | CTRL | Qt::Key_F9, [this] { emulator_->reset(true); });
    amxMouseAction_ = addItem(settings, tr("&AMX Mouse"), CTRL | Qt::Key_F12, [this] {
        // On or off, at once and for the next time too.
        Settings changed = settings_;
        changed.amxMouse = amxMouseAction_->isChecked();
        applySettings(changed);
        if (!settings_.save())
            report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    });
    amxMouseAction_->setCheckable(true);
    // TuxAPE's own: its windows light or dark, at once and for the next
    // time too.
    darkThemeAction_ = addItem(settings, tr("Dar&k Theme"), {}, [this] {
        settings_.darkTheme = darkThemeAction_->isChecked();
        applyTheme(settings_.darkTheme ? Theme::Dark : Theme::Light);
        if (!settings_.save())
            report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    });
    darkThemeAction_->setCheckable(true);
    darkThemeAction_->setChecked(settings_.darkTheme);
    // Each language by its own name, whatever the language of the menus.
    QMenu* languages = settings->addMenu(tr("&Language"));
    auto* languageGroup = new QActionGroup(languages);
    for (const Language& language : availableLanguages()) {
        QAction* entry = languages->addAction(language.name);
        entry->setCheckable(true);
        entry->setChecked(language.code == currentLanguage());
        languageGroup->addAction(entry);
        connect(entry, &QAction::triggered, this, [this, code = language.code] { changeLanguage(code); });
    }
    multifaceAction_ = addItem(settings, tr("M&ultiface Stop"), Qt::Key_F11, [this] { emulator_->multifaceStop(); });
    multifaceAction_->setEnabled(emulator_->hasMultiface());

    // ---- Debug ----
    QMenu* debug = menuBar()->addMenu(tr("&Debug"));
    runAction_ = addItem(debug, tr("&Run"), Qt::Key_F9, [this] { setPaused(false); });
    // The Pause key pauses the machine and runs it again, from every window
    // of TuxAPE: a player pauses a game without the debugger coming up.
    // The key goes by what the machine is doing when it is pressed.
    const auto pauseKey = [this] { setPaused(!emulator_->isPaused()); };
    pauseAction_ = addItem(debug, tr("&Pause"), Qt::Key_Pause, pauseKey);
    pauseAction_->setShortcutContext(Qt::ApplicationShortcut);
    resumeAction_ = new QAction(tr("Resume"), this);
    resumeAction_->setShortcut(Qt::Key_Pause);
    resumeAction_->setShortcutContext(Qt::ApplicationShortcut);
    resumeAction_->setEnabled(false);
    connect(resumeAction_, &QAction::triggered, this, pauseKey);
    addAction(resumeAction_);
    // F7 brings the debugger up and leaves the machine as it is. Paused,
    // F7 and F8 step, once the debugger is there to show it.
    debuggerAction_ = addItem(debug, tr("Show &Debugger"), Qt::Key_F7, [this] { showDebugger(); });
    stepAction_ = new QAction(tr("Single Step"), this);
    stepAction_->setShortcut(Qt::Key_F7);
    connect(stepAction_, &QAction::triggered, this, [this] {
        if (debugger_ && debugger_->isVisible())
            emulator_->stepInto();
        else
            showDebugger();
    });
    stepOverAction_ = new QAction(tr("Step Over"), this);
    stepOverAction_->setShortcut(Qt::Key_F8);
    connect(stepOverAction_, &QAction::triggered, this, [this] {
        if (!debugger_ || !debugger_->isVisible()) {
            showDebugger();
            return;
        }
        // It may set the machine running, up to the instruction after a
        // call.
        emulator_->stepOver();
        updateDebugActions();
    });
    for (QAction* action : {stepAction_, stepOverAction_}) {
        action->setEnabled(false);
        addAction(action);
    }
    registersAction_ = addItem(debug, tr("&CRTC Registers"), {}, [this] { showRegisters(); });
    addItem(debug, tr("&ASIC Registers"), {}, [this] { showAsicRegisters(); });
    addItem(debug, tr("Disc &Controller (FDC)"), {}, [this] { showDiscController(); });
    addItem(debug, tr("&Breakpoints"), {}, [this] { showBreakpoints(); });
    addItem(debug, tr("&Data Areas"), {}, [this] { showDataAreas(); });
    addItem(debug, tr("&Timers"), {}, [this] { showTimers(); });
    addItem(debug, tr("&Find Graphics"), {}, [this] { showGraphics(); });

    // ---- Assembler ----
    QMenu* assembler = menuBar()->addMenu(tr("&Assembler"));
    assemblerAction_ = addItem(assembler, tr("Show &Assembler"), Qt::Key_F3, [this] { showAssembler(); });

    // ---- Plugins: TuxAPE's own ----
    // The loaded plugins put their entries above the line. With none, the
    // menu is not shown.
    pluginsMenu_ = menuBar()->addMenu(tr("&Plugins"));
    pluginsEnd_ = pluginsMenu_->addSeparator();
    addItem(pluginsMenu_, tr("&Manage Plugins..."), {}, [this] { showSetup(SetupDialog::Plugins); });
    pluginsMenu_->menuAction()->setVisible(false);

    // ---- Help ----
    QMenu* help = menuBar()->addMenu(tr("&Help"));
    helpAction_ = addItem(help, tr("&Contents"), Qt::Key_F1, [this] { showHelp(); });
}

QToolButton* MainWindow::addButton(IconId icon, const QString& hint, QAction* action)
{
    auto* button = new QToolButton(controlPanel_);
    setThemedIcon(button, icon);
    button->setIconSize(QSize(20, 20));
    button->setFixedSize(kButtonSize, kButtonSize);
    button->setAutoRaise(true);
    button->setToolTip(hint);
    // The buttons must not take the keyboard away from the emulated machine.
    button->setFocusPolicy(Qt::NoFocus);
    if (action) {
        connect(button, &QToolButton::clicked, action, &QAction::trigger);
        connect(action, &QAction::changed, button, [button, action] { button->setEnabled(action->isEnabled()); });
        button->setEnabled(action->isEnabled());
    } else {
        button->setEnabled(false);
    }
    static_cast<QHBoxLayout*>(controlPanel_->layout())->addWidget(button);
    return button;
}

void MainWindow::createControlPanel()
{
    controlPanel_ = new QWidget(this);
    controlPanel_->setFixedHeight(kPanelHeight);
    auto* row = new QHBoxLayout(controlPanel_);
    row->setContentsMargins(3, 2, 6, 2);
    row->setSpacing(0);

    addButton(IconId::Run, tr("Run (F9, Pause)"), runAction_);
    addButton(IconId::Pause, tr("Pause (Pause)"), pauseAction_);
    addButton(IconId::SingleStep, tr("Single Step (F7)"), stepAction_);
    addButton(IconId::StepOver, tr("Step Over (F8)"), stepOverAction_);
    row->addWidget(separator(controlPanel_));
    addButton(IconId::Registers, tr("CRTC Registers"), registersAction_);
    addButton(IconId::Assembler, tr("Assembler (F3)"), assemblerAction_);
    row->addWidget(separator(controlPanel_));
    addButton(IconId::Library, tr("Library (F4)"), libraryAction_);
    addButton(IconId::Disc, tr("Change Disc (F2)"), driveSetupAction_);
    addButton(IconId::Cartridge, tr("Change Cartridge (CTRL+F3)"), cartridgeAction_);
    addButton(IconId::Tape, tr("Tape Control"), tapeControlAction_);
    addButton(IconId::LoadSnapshot, tr("Load Snapshot (Ctrl+F5)"), loadSnapshotAction_);
    addButton(IconId::SaveSnapshot, tr("Save Snapshot (Ctrl+F6)"), saveSnapshotAction_);
    addButton(IconId::Photo, tr("Screen to Thumbnail (CTRL+F8)"), thumbnailAction_);
    // The plugins' buttons, after a line of their own: there when a plugin
    // has one.
    pluginButtons_ = new QWidget(controlPanel_);
    auto* pluginRow = new QHBoxLayout(pluginButtons_);
    pluginRow->setContentsMargins(0, 0, 0, 0);
    pluginRow->setSpacing(0);
    pluginRow->addWidget(separator(pluginButtons_));
    pluginButtons_->setVisible(false);
    row->addWidget(pluginButtons_);
    row->addWidget(separator(controlPanel_));
    addButton(IconId::Settings, tr("Settings (F12)"), setupAction_);
    addButton(IconId::FullScreen, tr("Toggle Full Screen (F10)"), fullScreenAction_);
    // The switch between the light look and the dark one: down for dark.
    QToolButton* theme = addButton(IconId::Theme, tr("Dark Theme"), darkThemeAction_);
    theme->setObjectName("bTheme");
    theme->setCheckable(true);
    theme->setChecked(darkThemeAction_->isChecked());
    connect(darkThemeAction_, &QAction::toggled, theme, &QToolButton::setChecked);
    row->addWidget(separator(controlPanel_));
    addButton(IconId::Help, tr("Help (F1)"), helpAction_);

    row->addStretch(1);

    // Drive activity lights.
    QFont small = font();
    small.setPointSizeF(small.pointSizeF() * 0.8);
    // A Gotek's front, its drive named above it.
    gotekBox_ = new QWidget(controlPanel_);
    gotekBox_->setObjectName("gotekFront");
    auto* gotekColumn = new QVBoxLayout(gotekBox_);
    gotekColumn->setContentsMargins(4, 0, 4, 0);
    gotekColumn->setSpacing(0);
    gotekLabel_ = new QLabel(gotekBox_);
    gotekLabel_->setFont(small);
    gotekLabel_->setAlignment(Qt::AlignHCenter);
    gotekPanel_ = new GotekPanel(gotekBox_);
    connect(gotekPanel_, &GotekPanel::pressed, this, [this](int buttons) {
        discs_->pressGotek(buttons);
        updateGotek();
        screen_->setFocus();
    });
    gotekColumn->addWidget(gotekLabel_);
    gotekColumn->addWidget(gotekPanel_, 0, Qt::AlignHCenter);
    gotekBox_->setVisible(false);
    row->addWidget(gotekBox_);
    for (int drive = 0; drive < DiscManager::kDrives; ++drive) {
        driveLedBox_[drive] = new QWidget(controlPanel_);
        driveLedBox_[drive]->setVisible(drive < 2);
        auto* column = new QVBoxLayout(driveLedBox_[drive]);
        column->setContentsMargins(4, 0, 4, 0);
        column->setSpacing(0);
        auto* label = new QLabel(QString(driveLetter(drive)) + ':', controlPanel_);
        label->setFont(small);
        label->setAlignment(Qt::AlignHCenter);
        driveLed_[drive] = new QFrame(controlPanel_);
        driveLed_[drive]->setFixedSize(18, 9);
        driveLed_[drive]->setFrameShape(QFrame::Panel);
        driveLed_[drive]->setFrameShadow(QFrame::Sunken);
        driveLed_[drive]->setAutoFillBackground(true);
        driveLed_[drive]->setStyleSheet(QLatin1String(kLedOff));
        column->addWidget(label);
        column->addWidget(driveLed_[drive], 0, Qt::AlignHCenter);
        row->addWidget(driveLedBox_[drive]);
    }

    statusLabel_ = new QLabel(controlPanel_);
    statusLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    statusLabel_->setMinimumWidth(110);
    row->addWidget(statusLabel_);
}

void MainWindow::showContextMenu(const QPoint& pos)
{
    // WinAPE's right-click menu is the main menu again.
    QMenu menu(this);
    for (QAction* top : menuBar()->actions())
        menu.addAction(top);
    menu.exec(screen_->mapToGlobal(pos));
}

// Paused by the Pause key, the machine only waits: the debugger's window
// comes up with F7, or at a breakpoint. Running again, the window goes if
// it is set to.
void MainWindow::setPaused(bool paused)
{
    emulator_->setPaused(paused);
    updateDebugActions();
    if (!paused && debugger_ && debugger_->isVisible()) {
        if (debugger_->hideOnRun())
            debugger_->hide();
        // The keyboard is the CPC's again, the debugger's window up or not.
        activateWindow();
        screen_->setFocus();
    }
}

void MainWindow::updateDebugActions()
{
    const bool paused = emulator_->isPaused();
    runAction_->setEnabled(paused);
    pauseAction_->setEnabled(!paused);
    resumeAction_->setEnabled(paused);
    // Paused, F7 is Single Step's.
    debuggerAction_->setShortcut(paused ? QKeySequence() : QKeySequence(Qt::Key_F7));
    stepAction_->setEnabled(paused);
    stepOverAction_->setEnabled(paused);
    if (paused)
        statusLabel_->setText(tr("Paused"));
}

void MainWindow::updatePrinterWindow(bool dmp2000)
{
    printerAction_->setEnabled(dmp2000);
    if (!dmp2000) {
        if (printer_)
            printer_->hide();
        return;
    }
    if (!printer_) {
        printer_ = new PrinterWindow(emulator_, this);
        placeWindow(printer_, "Printer");
        // It comes up when the needles start, as the sheet comes out of a
        // printer beside the computer.
        connect(printer_, &PrinterWindow::printingStarted, this, [this] {
            if (!printer_->isVisible())
                printer_->show();
        });
    }
    printer_->setPaper(emulator_->dmp2000Paper());
}

void MainWindow::showPrinter()
{
    if (!printer_)
        return;
    printer_->show();
    printer_->raise();
    printer_->activateWindow();
}

void MainWindow::showRegisters()
{
    if (!registers_) {
        registers_ = new RegistersDialog(emulator_, this);
        placeWindow(registers_, "Registers");
        // "Row Highlight": where the beam is, on the picture.
        connect(registers_, &RegistersDialog::beamChanged, screen_, &ScreenWidget::setBeamMarker);
        connect(registers_, &RegistersDialog::interruptMarksShown, screen_, &ScreenWidget::setInterruptMarksShown);
        connect(registers_, &RegistersDialog::syncMarksShown, screen_, &ScreenWidget::setSyncMarksShown);
        connect(registers_, &RegistersDialog::asicRequested, this, &MainWindow::showAsicRegisters);
    }
    registers_->show();
    registers_->raise();
}

void MainWindow::showAsicRegisters()
{
    if (!asicRegisters_) {
        asicRegisters_ = new AsicDialog(emulator_, this);
        placeWindow(asicRegisters_, "Asic");
    }
    asicRegisters_->show();
    asicRegisters_->raise();
}

void MainWindow::showDiscController()
{
    if (!discController_) {
        discController_ = new FdcDialog(emulator_, this);
        placeWindow(discController_, "DiscController");
    }
    discController_->show();
    discController_->raise();
}

void MainWindow::showC4cpc()
{
    if (!c4cpcDialog_) {
        c4cpcDialog_ = new C4cpcDialog(emulator_, this);
        placeWindow(c4cpcDialog_, "C4CPC");
        connect(c4cpcDialog_, &C4cpcDialog::changed, this, &MainWindow::setC4cpc);
        connect(c4cpcDialog_, &C4cpcDialog::chooseCard, this, &MainWindow::chooseC4cpcCard);
        connect(c4cpcDialog_, &C4cpcDialog::resetPressed, this, [this] {
            emulator_->withMachine([](tuxape::Cpc& cpc) { cpc.startC4cpc(); });
            c4cpcDialog_->refresh();
        });
    }
    c4cpcDialog_->refresh();
    c4cpcDialog_->show();
    c4cpcDialog_->raise();
}

void MainWindow::setC4cpc(bool fitted, QString card, int switches)
{
    Settings settings = settings_;
    settings.machine = emulator_->machine();
    // Its card, the first time: the one TuxAPE comes with.
    if (fitted && card.isEmpty())
        if (const QString ready = userFolder() + QStringLiteral("/c4cpc"); QFileInfo(ready).isDir())
            card = ready;
    const bool wasFitted = settings.machine.c4cpc && settings.machine.isPlus();
    // Put in or out, or another card: the machine is switched off and on.
    // The switches alone are read at the next reset, as on the cartridge.
    const bool replug = fitted != wasFitted || (fitted && card.toStdString() != settings.machine.c4cpcCard);
    if (fitted && !settings.machine.isPlus()) {
        // A Plus: its firmware is the cartridge's (see insertCartridgeFile).
        settings.machine.lowerRom.clear();
        settings.machine.upperRoms[0].clear();
        settings.machine.upperRoms[7].clear();
    }
    settings.machine.c4cpc = fitted;
    settings.machine.c4cpcCard = card.toStdString();
    settings.machine.c4cpcSwitches = switches & 15;
    if (fitted) {
        settings.machine.cartridgeEnabled = settings.machine.plus = true;
        settings.crtcType = static_cast<int>(tuxape::CrtcType::AsicPlus);
    } else if (wasFitted && settings.machine.cartridge.empty()) {
        // Out: the Plus's own cartridge in its place.
        settings.machine.cartridge = "CPC_PLUS.CPR";
    }
    const QString error = emulator_->setupMachine(settings.machine, replug);
    if (fitted)
        emulator_->setCrtcType(tuxape::CrtcType::AsicPlus);
    settings_ = settings;
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    if (!error.isEmpty())
        report(tr("%1.").arg(error.left(1).toUpper() + error.mid(1)));
    if (c4cpcDialog_)
        c4cpcDialog_->refresh();
}

void MainWindow::chooseC4cpcCard()
{
    const tuxape::MachineConfig machine = emulator_->machine();
    QString start = QString::fromStdString(machine.c4cpcCard);
    if (start.isEmpty())
        start = QFileInfo(userFolder() + QStringLiteral("/c4cpc")).isDir() ? userFolder() + QStringLiteral("/c4cpc")
                                                                           : userFolder();
    const QString folder = QFileDialog::getExistingDirectory(this, tr("The C4CPC's Micro SD Card: a Folder"), start);
    if (!folder.isEmpty())
        setC4cpc(true, folder, machine.c4cpcSwitches);
}

void MainWindow::showGraphics()
{
    if (!graphics_) {
        graphics_ = new GraphicsDialog(emulator_, this);
        placeWindow(graphics_, "Graphics");
        // "Mark as data": the debugger's disassembly shows the tiles as
        // bytes. The debugger need not be on the screen for that.
        connect(graphics_, &GraphicsDialog::dataMarked, this, [this](unsigned address, int size) {
            if (!debugger_) {
                showDebugger();
                debugger_->hide();
            }
            debugger_->addDataArea(address, size);
        });
        // With the debugger's Any view, the tiles are looked for in the
        // memory that shows there: a cartridge's banks, a ROM, a RAM bank.
        graphics_->setMemoryView([this](tuxape::Memory& memory, const std::function<void()>& use) {
            return debugger_ && debugger_->throughAnyView(memory, use);
        });
        // What the plugins loaded do with the tiles selected.
        for (const QPointer<QAction>& action : pluginTilesActions_)
            graphics_->addExtraAction(action);
    }
    graphics_->show();
    graphics_->raise();
}

// TuxAPE's own help: how to start, every menu entry with its key, and
// whom the emulator owes what.
QString MainWindow::helpText() const
{
    QString html = QString("<h2>TuxAPE %1</h2>").arg(QString::fromLatin1(tuxape::versionString()));
    html += tr("<p>An emulator of the Amstrad CPC 464, 664 and 6128 and of the 464 Plus and 6128 Plus, made after "
               "WinAPE 2.0 Beta 2.</p>"
               "<h3>Getting started</h3>"
               "<ul>"
               "<li><b>A disc:</b> drop its file on the window, or use File &gt; Drive A: &gt; Insert Disc Image. "
               "Type <tt>cat</tt> to see what is on it, then <tt>run\"name</tt>.</li>"
               "<li><b>A tape:</b> File &gt; Tape &gt; Insert Tape Image (CDT, TZX, WAV or VOC). On a machine with a "
               "disc drive type <tt>|tape</tt> first, then <tt>run\"</tt> and press a key: the tape plays by itself.</li>"
               "<li><b>A cartridge</b> (Plus): File &gt; Load Cartridge. The machine restarts on it.</li>"
               "<li><b>A snapshot:</b> File &gt; Load Snapshot brings a machine back as it was saved.</li>"
               "<li><b>The Library</b> lists the programs of the folders you name; a double click puts one in the "
               "machine.</li>"
               "<li>The machine, its ROMs, the display, the sound and the keyboard are set in Settings.</li>"
               "</ul>");
    // The menus as they are, so that this never falls behind them.
    html += tr("<h3>Menus and keys</h3>");
    const std::function<void(const QMenu*, const QString&)> list = [&](const QMenu* menu, const QString& path) {
        for (const QAction* action : menu->actions()) {
            if (action->isSeparator())
                continue;
            const QString name = path + QString(action->text()).remove('&').remove("...");
            if (action->menu()) {
                list(action->menu(), name + " &gt; ");
                continue;
            }
            const QString keys = action->shortcut().toString(QKeySequence::NativeText).toHtmlEscaped();
            html += QString("<tr><td>%1</td><td>&nbsp;&nbsp;<b>%2</b></td></tr>").arg(name, keys);
        }
    };
    html += "<table>";
    for (const QAction* top : menuBar()->actions())
        if (top->menu() && top->isVisible())
            list(top->menu(), QString(top->text()).remove('&') + " &gt; ");
    html += "</table>";
    html += tr("<h3>In the debugger</h3>"
               "<table>"
               "<tr><td>Step into, step over</td><td>&nbsp;&nbsp;<b>F7</b>, <b>F8</b></td></tr>"
               "<tr><td>Run to the line chosen</td><td>&nbsp;&nbsp;<b>F4</b></td></tr>"
               "<tr><td>Set or clear a breakpoint</td><td>&nbsp;&nbsp;<b>F5</b>, or a click in the margin</td></tr>"
               "<tr><td>Run</td><td>&nbsp;&nbsp;<b>F9</b></td></tr>"
               "<tr><td>Go to an address, find, find again</td><td>&nbsp;&nbsp;<b>Ctrl+G</b>, <b>Ctrl+F</b>, <b>F3</b></td></tr>"
               "<tr><td>Go to an address in the memory dump</td><td>&nbsp;&nbsp;<b>Ctrl+Shift+G</b></td></tr>"
               "</table>"
               "<p>Ctrl+G is for the pane the cursor is in. In the memory dump, what is typed changes the byte "
               "under the cursor: hexadecimal digits in the first column, characters in the second. A click "
               "chooses the column, and so does <b>Ctrl+Tab</b>.</p>"
               "<p>A right click in the memory dump opens its tools: load, save, fill, compare, breakpoints on "
               "reads and writes, disassembly.</p>"
               "<h3>In the assembler</h3>"
               "<table>"
               "<tr><td>Assemble into the machine</td><td>&nbsp;&nbsp;<b>Ctrl+F9</b></td></tr>"
               "<tr><td>Assemble and run (the source needs a <tt>run</tt> directive)</td><td>&nbsp;&nbsp;<b>F9</b></td></tr>"
               "<tr><td>Find, find again, replace, go to a line</td><td>&nbsp;&nbsp;<b>Ctrl+F</b>, <b>F3</b>, <b>Ctrl+R</b>, <b>Ctrl+G</b></td></tr>"
               "</table>"
               "<p>The syntax is Maxam's, with WinAPE's extensions: a click in the margin sets a breakpoint on a "
               "line.</p>"
               "<h3>Thanks</h3>"
               "<p>WinAPE, the model for this emulator, is by Richard Wilson.<br>"
               "Technical information from the \"Amstrad CPC CRTC Compendium\" by Longshot / Logon System "
               "(CC BY-NC-ND).<br>"
               "Hardware tests by Kevin Thacker (the \"acid tests\") and by Longshot (the Shaker).<br>"
               "Built with Qt, SDL and zlib.</p>");
    return html;
}

void MainWindow::showHelp()
{
    // Asked for from a window that keeps all others still, the help is a
    // window of that one's, or it could not be read.
    if (QWidget* modal = QApplication::activeModalWidget()) {
        QDialog box(modal);
        box.setObjectName("Help");
        box.setWindowTitle(tr("TuxAPE Help"));
        auto* layout = new QVBoxLayout(&box);
        auto* text = new QTextBrowser;
        text->setObjectName("HelpText");
        text->setHtml(helpText());
        layout->addWidget(text);
        box.resize(600, 640);
        box.exec();
        return;
    }
    if (!help_) {
        help_ = new QDialog(this);
        help_->setObjectName("Help");
        help_->setWindowTitle(tr("TuxAPE Help"));
        auto* layout = new QVBoxLayout(help_);
        auto* text = new QTextBrowser;
        text->setObjectName("HelpText");
        layout->addWidget(text);
        help_->resize(600, 640);
    }
    help_->findChild<QTextBrowser*>("HelpText")->setHtml(helpText());
    help_->show();
    help_->raise();
}

void MainWindow::showTimers()
{
    if (!timers_)
        timers_ = new TimersDialog(emulator_, this);
    timers_->refresh();
    timers_->show();
    timers_->raise();
}

// The areas are the debugger's, whether it is up or not.
void MainWindow::showDataAreas()
{
    if (!debugger_) {
        showDebugger();
        debugger_->hide();
    }
    debugger_->showDataAreas();
}

void MainWindow::showBreakpoints()
{
    if (!breakpoints_) {
        breakpoints_ = new BreakpointsDialog(emulator_, this);
        connect(breakpoints_, &BreakpointsDialog::changed, this, [this] {
            if (debugger_)
                debugger_->refresh();
        });
    }
    breakpoints_->refresh();
    breakpoints_->show();
    breakpoints_->raise();
}

void MainWindow::machineStopped()
{
    updateDebugActions();
    if (breakpoints_ && breakpoints_->isVisible())
        breakpoints_->refresh();
    if (timers_ && timers_->isVisible())
        timers_->refresh();
    if (graphics_ && graphics_->isVisible())
        graphics_->refresh();
    if (registers_ && registers_->isVisible())
        registers_->refresh();
    if (asicRegisters_ && asicRegisters_->isVisible())
        asicRegisters_->refresh();
    if (emulator_->isPaused())
        showDebugger();
}

void MainWindow::showDebugger()
{
    if (!debugger_) {
        debugger_ = new DebuggerDialog(emulator_, this);
        placeWindow(debugger_, "Debugger");
        debugger_->setHideOnRun(settings_.debuggerHideOnRun);
        debugger_->setRealTime(settings_.debuggerRealTime);
        connect(debugger_, &DebuggerDialog::boxesChanged, this, [this] {
            settings_.debuggerHideOnRun = debugger_->hideOnRun();
            settings_.debuggerRealTime = debugger_->realTime();
        });
        connect(debugger_, &DebuggerDialog::runRequested, this, [this] { setPaused(false); });
        connect(debugger_, &DebuggerDialog::runningOn, this, &MainWindow::updateDebugActions);
        connect(debugger_, &DebuggerDialog::breakpointsRequested, this, &MainWindow::showBreakpoints);
        connect(debugger_, &DebuggerDialog::timersRequested, this, &MainWindow::showTimers);
        connect(debugger_, &DebuggerDialog::graphicsRequested, this, &MainWindow::showGraphics);
        connect(debugger_, &DebuggerDialog::breakpointsChanged, this, [this] {
            if (breakpoints_ && breakpoints_->isVisible())
                breakpoints_->refresh();
        });
        connect(debugger_, &DebuggerDialog::memoryViewChanged, this, [this] {
            if (graphics_ && graphics_->isVisible())
                graphics_->refresh();
        });
        // A disassembly asked for as a source goes to a new tab of the
        // assembler.
        connect(debugger_, &DebuggerDialog::sourceProduced, this, [this](const QString& source) {
            showAssembler();
            QTextCursor cursor(assembler_->editor(assembler_->newFile())->document());
            cursor.insertText(source);
        });
    }
    debugger_->refresh();
    debugger_->show();
    // The machine stopped, or the window was asked for: the keys are the
    // debugger's.
    debugger_->raise();
    debugger_->activateWindow();
}

// What the machine prints goes to a tab of the assembler, which need not be
// up for that.
void MainWindow::printToAssembler()
{
    const QByteArray text = emulator_->takePrinterOutput();
    if (text.isEmpty())
        return;
    if (!assembler_) {
        showAssembler();
        assembler_->hide();
    }
    assembler_->appendPrinterOutput(QString::fromLatin1(text));
}

void MainWindow::showAssembler()
{
    if (!assembler_) {
        assembler_ = new AssemblerDialog(emulator_, this);
        placeWindow(assembler_, "Assembler");
        assembler_->setOptions(settings_.assemblerLibraryPath, settings_.assemblerPushPc, settings_.assemblerHideOutput);
        connect(assembler_, &AssemblerDialog::optionsChanged, this, [this] {
            settings_.assemblerLibraryPath = assembler_->libraryPath();
            settings_.assemblerPushPc = assembler_->pushPcOnRun();
            settings_.assemblerHideOutput = assembler_->hideOutput();
            if (!settings_.save())
                report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
        });
        // The program just assembled runs in the machine's own window.
        connect(assembler_, &AssemblerDialog::runRequested, this, [this] {
            setPaused(false);
            activateWindow();
            screen_->setFocus();
        });
        connect(assembler_, &AssemblerDialog::breakpointsChanged, this, [this] {
            if (breakpoints_ && breakpoints_->isVisible())
                breakpoints_->refresh();
            if (debugger_ && debugger_->isVisible())
                debugger_->refresh();
        });
    }
    assembler_->show();
    assembler_->raise();
    assembler_->activateWindow();
}

void MainWindow::applySettings(const Settings& settings)
{
    settings_ = settings;
    // RAM and ROMs change under the running machine, as in WinAPE: it is
    // for the user to reset it (CTRL+F9) when the firmware has to notice.
    // A cartridge put in, changed or taken out starts the machine afresh:
    // nothing that was running could go on.
    const tuxape::MachineConfig before = emulator_->machine();
    if (settings.machine != before) {
        const bool otherCartridge = settings.machine.isPlus() != before.isPlus()
                                    || (before.isPlus() && settings.machine.cartridge != before.cartridge);
        const QString error = emulator_->setupMachine(settings.machine, otherCartridge);
        if (!error.isEmpty())
            report(tr("%1.").arg(error.left(1).toUpper() + error.mid(1)));
    }
    // Its red button is there to press only if the Multiface is.
    multifaceAction_->setEnabled(emulator_->hasMultiface());
    emulator_->setCrtcType(static_cast<tuxape::CrtcType>(settings.crtcType));
    emulator_->setFastDisc(settings.fastDisc);
    // Drives C: and D: come and go with their menus and their lights. A
    // disc with changes in one of them is offered to be saved first; if
    // that is turned down, the drives stay.
    if (discs_->fourDrives() != settings.fourDrives) {
        const bool keep = !settings.fourDrives && !(saveBeforeLeaving(2) && saveBeforeLeaving(3));
        if (keep)
            settings_.fourDrives = true;
        else
            discs_->setFourDrives(settings.fourDrives);
        for (int drive = 2; drive < DiscManager::kDrives; ++drive) {
            driveMenu_[drive]->menuAction()->setVisible(discs_->fourDrives());
            driveLedBox_[drive]->setVisible(discs_->fourDrives());
        }
    }
    // The Gotek as the settings have it, its key with it.
    if (discs_->gotekDrive() != settings.gotekDrive || discs_->gotekKey() != settings.gotekKey) {
        const QString key = settings.gotekKey;
        const int drive = settings.gotekDrive;
        if (drive >= 0 && drive < discs_->drives())
            discs_->setGotek(drive);
        else
            discs_->setGotek(-1);
        if (discs_->gotekDrive() >= 0 && !key.isEmpty() && QFileInfo(key).isDir())
            report(discs_->setGotekKey(key));
    }
    emulator_->setSpeedPercent(settings.speedPercent);
    emulator_->setTurbo(settings.turbo);
    emulator_->setPlusPpi(settings.plusPpi);
    emulator_->setDisplayEvery(settings.displayEvery ? settings.displayEveryFrames : 0);
    emulator_->setMonitor(settings.monitorType, settings.linearPalette, settings.brightness);
    screen_->setDriveLight(settings.driveLed, settings.showDriveCylinders);
    screen_->setKeysShown(settings.keysOnScreen, settings.keysCorner, settings.keysLarge);
    screen_->setPalEmulation(settings.palEmulation);
    screen_->setCrtShader(settings.crtShader, settings.monitorType == 0, settings.crtLook);
    // Without the shader, the whole raster if it is wanted.
    emulator_->setWholeRaster(settings.wholeRaster && !settings.crtShader);
    screen_->setDisplaySync(settings.displaySync);
    emulator_->setVerticalHold(settings.verticalHold);
    emulator_->setSound(settings.soundOn, settings.soundRate, settings.sound16Bit, settings.soundStereo,
                        settings.soundVolume, settings.soundBufferSync / 10.0);
    emulator_->setTapeSounds(settings.tapeSounds);
    emulator_->setDiscSounds(settings.discSounds);
    emulator_->setAmDrum(settings.amDrum);
    const bool dmp2000 = settings.printerMode == Settings::PrinterHost;
    emulator_->setDmp2000(settings.dmp2000Switches(), settings.dmp2000PaperSize());
    emulator_->setPrinterSounds(settings.printerSounds);
    emulator_->setKeyboardSounds(settings.keyboardSounds);
    emulator_->setNoiseVolume(settings.noiseVolume);
    if (!emulator_->setPrinter(settings.printerMode, settings.printerFile))
        report(dmp2000 ? tr("The DMP2000's typefaces were not found: DMP2000.ROM and DMP3160.ROM, in the ROM folder's "
                            "printer folder.")
                       : tr("Cannot write what is printed to %1.").arg(QDir::toNativeSeparators(settings.printerFile)));
    updatePrinterWindow(dmp2000 && emulator_->hasDmp2000());
    if (printer_)
        printer_->setImpression(settings.dmp2000Impression());
    emulator_->setJoystickEnabled(settings.joystick);
    if (emulator_->amxMouse() != settings.amxMouse)
        emulator_->setAmxMouse(settings.amxMouse);
    screen_->setAmxMouse(settings.amxMouse);
    amxMouseAction_->setChecked(settings.amxMouse);
    applyWindowOptions();
}

void MainWindow::applyWindowOptions()
{
    const Settings::WindowOptions& options = isFullScreen() ? settings_.fullScreen : settings_.windowed;
    // With the menus hidden their shortcuts still work, and the right-click
    // menu, which is the main menu again, brings everything back.
    menuBar()->setVisible(!options.hideMenus);
    controlPanel_->setVisible(!options.hidePanel);
    screen_->setCursor(options.hideMouse ? Qt::BlankCursor : Qt::ArrowCursor);
    // The right button is the mouse's own while there is an AMX mouse.
    screen_->setContextMenuPolicy(options.noRightClick || settings_.amxMouse ? Qt::NoContextMenu : Qt::CustomContextMenu);
    screen_->setRenderBothLines(options.renderBothLines);
    if (screen_->halfSize() != options.halfSize) {
        screen_->setHalfSize(options.halfSize);
        // The window follows the picture's new size.
        if (!isFullScreen() && !isMaximized())
            QTimer::singleShot(0, this, [this] { adjustSize(); });
    }
}

void MainWindow::showSetup(int page)
{
    // A snapshot may have brought its own CRTC and RAM with it.
    settings_.crtcType = static_cast<int>(emulator_->crtcType());
    settings_.machine = emulator_->machine();
    // The window reads the cards' files: an X-MEM's ROMs as they now are.
    emulator_->saveCards();
    SetupDialog dialog(settings_, this);
    dialog.setPreview(emulator_->frame());
    const tuxape::KeyMap keysBefore = emulator_->keyMap();
    dialog.setKeyMap(keysBefore);
    dialog.setPlugins(plugins_);
    dialog.showPage(static_cast<SetupDialog::Page>(page));
    // The shader's sliders show on the picture as they move.
    connect(&dialog, &SetupDialog::shaderChanged, this, [this, &dialog](bool on, const CrtLook& look) {
        screen_->setCrtShader(on, settings_.monitorType == 0, look);
        emulator_->setWholeRaster(dialog.settings().wholeRaster && !on);
    });
    // The machine stands still while its settings are open, and goes on
    // afterwards if it was running.
    const bool wasRunning = !emulator_->isPaused();
    if (wasRunning) {
        emulator_->setPaused(true);
        updateDebugActions();
    }
    const bool accepted = dialog.exec() == QDialog::Accepted;
    if (accepted)
        applySettings(dialog.settings());
    else {
        screen_->setCrtShader(settings_.crtShader, settings_.monitorType == 0, settings_.crtLook);
        emulator_->setWholeRaster(settings_.wholeRaster && !settings_.crtShader);
    }
    if (wasRunning) {
        emulator_->setPaused(false);
        updateDebugActions();
    }
    if (!accepted)
        return;
    // ROMs put in an X-MEM's flash memory from the window: in the card
    // now, and in its file.
    if (!emulator_->writeXmemRoms(dialog.xmemEdits(), QString::fromStdString(settings_.machine.xmemFlash)))
        report(tr("Cannot write the X-MEM's flash memory to %1.")
                   .arg(QDir::toNativeSeparators(QString::fromStdString(settings_.machine.xmemFlash))));
    // The plugins whose boxes were ticked or cleared are loaded or unloaded.
    plugins_->setDisabled(settings_.disabledPlugins);
    // The keyboard layout is kept as it now is, for the next run too.
    if (!(dialog.keyMap() == keysBefore)) {
        emulator_->setKeyMap(dialog.keyMap());
        if (!Settings::saveKeyMap(dialog.keyMap()))
            report(tr("Cannot save the keyboard layout to %1.").arg(QDir::toNativeSeparators(Settings::keyMapFile())));
    }
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
}

// The two speeds of the Settings menu: they set the speed of the Setup
// window and leave its "Display Every" mode, and change nothing else. The
// machine may not be the settings' one: a session played, a snapshot
// loaded bring their own CRTC and RAM, which a playback must keep to stay
// in step with its recording; it goes on at the new speed, frame by frame.
void MainWindow::setSpeed(int percent)
{
    settings_.speedPercent = percent;
    settings_.displayEvery = false;
    emulator_->setSpeedPercent(percent);
    emulator_->setDisplayEvery(0);
    settings_.save();
}

// The picture is taken when the window opens: what is saved is what was on
// screen when the user asked.
QString MainWindow::programInMachine() const
{
    QStringList present;
    for (int drive = 0; drive < discs_->drives(); ++drive)
        if (const DiscManager::Info info = discs_->info(drive); info.present && !info.path.isEmpty())
            present << QDir::cleanPath(info.path);
    if (!tapePath_.isEmpty())
        present << QDir::cleanPath(tapePath_);
    if (const tuxape::MachineConfig machine = emulator_->machine(); machine.isPlus()) {
        // Named without its folder, the cartridge is the machine's own.
        const QString cartridge = QDir::fromNativeSeparators(QString::fromStdString(machine.cartridge));
        if (QFileInfo(cartridge).isAbsolute())
            present << QDir::cleanPath(cartridge);
    }
    const QString last = QDir::cleanPath(lastProgram_);
    return !lastProgram_.isEmpty() && present.contains(last) ? last : present.value(0);
}

// The Print Screen key: the picture on the screen, through the shader if
// it is on, becomes the thumbnail the Library shows for the program in
// the machine. If it has one already the user says whether this one takes
// its place or is kept beside it, in the "snapshots" folder.
void MainWindow::thumbnailFromScreen()
{
    // The picture first: it is the game's, not the question's.
    const QImage picture = screen_->shownPicture();
    const QString program = programInMachine();
    if (program.isEmpty()) {
        report(tr("There is no disc, tape or cartridge in the machine to give a thumbnail to."));
        return;
    }
    const LibraryEntry entry = libraryEntryIn(program, libraryFoldersOrDefault(settings_.libraryFolders));
    const QString current = libraryThumbnail(entry);
    QString error, kept;
    if (current.isEmpty()) {
        error = setLibraryThumbnail(entry, picture);
        kept = tr("Thumbnail of %1 made.").arg(entry.title);
    } else {
        // The machine stands still while the question is up.
        const bool wasRunning = !emulator_->isPaused();
        if (wasRunning)
            emulator_->setPaused(true);
        QMessageBox box(this);
        box.setObjectName("ThumbnailQuestion");
        box.setWindowTitle(tr("Screen to Thumbnail"));
        box.setIconPixmap(QPixmap::fromImage(picture.scaledToWidth(240, Qt::SmoothTransformation)));
        box.setText(tr("%1 has a thumbnail already.").arg(entry.title));
        box.setInformativeText(tr("Replace it with this picture, or keep this picture beside it, in the snapshots folder?"));
        QPushButton* replace = box.addButton(tr("&Replace the thumbnail"), QMessageBox::AcceptRole);
        QPushButton* add = box.addButton(tr("&Add to the snapshots"), QMessageBox::ActionRole);
        box.addButton(QMessageBox::Cancel);
        replace->setObjectName("bReplace");
        add->setObjectName("bAdd");
        box.setDefaultButton(replace);
        box.exec();
        if (box.clickedButton() == replace) {
            error = setLibraryThumbnail(entry, picture);
            kept = tr("Thumbnail of %1 replaced.").arg(entry.title);
        } else if (box.clickedButton() == add) {
            const QString file = addLibraryScreenshot(entry, picture, &error);
            kept = tr("Kept as %1.").arg(QFileInfo(file).fileName());
        }
        if (wasRunning)
            emulator_->setPaused(false);
        updateDebugActions();
    }
    if (!error.isEmpty())
        report(error);
    else if (!kept.isEmpty())
        QToolTip::showText(screen_->mapToGlobal(QPoint(16, 16)), kept, screen_, QRect(), 2500);
    screen_->setFocus();
}

void MainWindow::saveScreenshot()
{
    // On the frame's flyback the picture is a whole frame's; otherwise it
    // is the one being drawn, as far as the beam has got.
    const QImage picture = settings_.screenshotOnFlyback
                               ? screen_->screenshot()
                               : emulator_->frameInProgress().scaled(screen_->screenshot().size());
    ScreenshotDialog dialog(picture, this);
    dialog.setHalfSize(settings_.screenshotHalfSize);
    dialog.setHalfHeight(settings_.screenshotHalfHeight);
    if (dialog.exec() != QDialog::Accepted)
        return;
    settings_.screenshotHalfSize = dialog.halfSize();
    settings_.screenshotHalfHeight = dialog.halfHeight();
    const QString folder = settings_.screenshotFolder.isEmpty() ? QDir::homePath() : settings_.screenshotFolder;
    QString path = QFileDialog::getSaveFileName(this, tr("Save Screenshot"), folder, ScreenshotDialog::fileFilter());
    if (!path.isEmpty()) {
        if (QFileInfo(path).suffix().isEmpty())
            path += ".png";
        if (!ScreenshotDialog::save(dialog.result(), path))
            report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(path)));
        settings_.screenshotFolder = QFileInfo(path).absolutePath();
    }
    settings_.save();
}

// ---- sessions --------------------------------------------------------------------

void MainWindow::startSessionRecording(const QString& path, bool fromColdReset)
{
    sessionPath_ = path;
    emulator_->startSessionRecording(fromColdReset);
    recordSessionAction_->setChecked(true);
    playSessionAction_->setChecked(false);
}

bool MainWindow::stopSessionRecording()
{
    const tuxape::Session session = emulator_->stopSessionRecording();
    recordSessionAction_->setChecked(false);
    if (tuxape::writeFile(sessionPath_.toStdString(), session.serialise()))
        return true;
    report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(sessionPath_)));
    return false;
}

bool MainWindow::playSessionFile(const QString& path)
{
    const auto data = tuxape::readFile(path.toStdString());
    return playSessionData(data ? std::span<const uint8_t>(*data) : std::span<const uint8_t>(), QDir::toNativeSeparators(path),
                           QFileInfo(path).absolutePath());
}

namespace {

// A file by the name another program knew it by, among the user's own:
// beside the session first, then anywhere in the Library's folders. Case
// does not count, nor, failing that, punctuation, which collections spell
// in more ways than one ("Dragon's Lair", "Dragons Lair").
QString findNamedFile(const std::string& named, const QStringList& folders)
{
    // WinAPE sometimes kept the whole path, as Windows writes it.
    QString name = QString::fromLatin1(named.c_str());
    name = name.mid(qMax(name.lastIndexOf('\\'), name.lastIndexOf('/')) + 1);
    if (name.isEmpty())
        return {};
    const auto plain = [](const QString& text) {
        QString out;
        for (const QChar c : text)
            if (c.isLetterOrNumber())
                out += c.toLower();
        return out;
    };
    const QString wanted = plain(name);
    QString close;
    for (const QString& folder : folders) {
        if (folder.isEmpty())
            continue;
        QDirIterator files(folder, QDir::Files, QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (files.hasNext()) {
            files.next();
            if (files.fileName().compare(name, Qt::CaseInsensitive) == 0)
                return files.filePath();
            if (close.isEmpty() && plain(files.fileName()) == wanted)
                close = files.filePath();
        }
    }
    return close;
}

}  // namespace

// A session recorded by WinAPE. The machine it was recorded on is put
// together from the names it holds, as far as they can be found; its
// discs are looked for by their names. What cannot be found is said, and
// the session played all the same: many never read their disc again.
bool MainWindow::playWinApeSession(const tuxape::WinApeSession& session, const QString& name, const QString& folder)
{
    using tuxape::CpcModel;
    using tuxape::SnapshotMachine;
    QStringList folders{folder};
    folders += libraryFoldersOrDefault(settings_.libraryFolders);
    QStringList missing;

    const SnapshotMachine machine = session.machine.machine;
    const bool plus = !session.cartridge.empty() || machine == SnapshotMachine::Plus6128
                      || machine == SnapshotMachine::Plus464 || machine == SnapshotMachine::Gx4000;
    const CpcModel model = plus ? (machine == SnapshotMachine::Plus464 ? CpcModel::Plus464 : CpcModel::Plus6128)
                           : machine == SnapshotMachine::Cpc464 ? CpcModel::Cpc464
                           : machine == SnapshotMachine::Cpc664 ? CpcModel::Cpc664
                                                                : CpcModel::Cpc6128;
    tuxape::MachineConfig config = tuxape::stockMachine(model);
    const auto known = [](const std::string& rom) { return !tuxape::findRom(rom, tuxape::defaultRomDir()).empty(); };
    if (plus) {
        // The cartridge is the machine's firmware.
        QString cartridge;
        if (!session.cartridge.empty()) {
            if (known(session.cartridge))
                cartridge = QString::fromStdString(tuxape::findRom(session.cartridge, tuxape::defaultRomDir()).string());
            else
                cartridge = findNamedFile(session.cartridge, folders);
            if (cartridge.isEmpty())
                missing << tr("the cartridge %1").arg(QString::fromLatin1(session.cartridge.c_str()));
        }
        if (!cartridge.isEmpty())
            config.cartridge = QDir::toNativeSeparators(cartridge).toStdString();
    } else {
        // Its ROMs, where they are to be had; the machine's usual ones
        // otherwise.
        if (known(session.lowerRom))
            config.lowerRom = session.lowerRom;
        else if (!session.lowerRom.empty())
            missing << tr("the ROM %1").arg(QString::fromLatin1(session.lowerRom.c_str()));
        for (size_t slot = 0; slot < config.upperRoms.size(); ++slot) {
            const std::string& rom = session.upperRoms[slot];
            if (rom.empty() || known(rom))
                config.upperRoms[slot] = rom;
            else
                missing << tr("the ROM %1").arg(QString::fromLatin1(rom.c_str()));
        }
    }

    // The discs.
    QString discs[2];
    const std::string* named[2] = {&session.discA, &session.discB};
    for (int drive = 0; drive < 2; ++drive) {
        if (named[drive]->empty())
            continue;
        discs[drive] = findNamedFile(*named[drive], folders);
        if (discs[drive].isEmpty())
            missing << tr("the disc %1").arg(QString::fromLatin1(named[drive]->c_str()));
    }
    for (int drive = 0; drive < 2; ++drive)
        if (!discs[drive].isEmpty() && !saveBeforeLeaving(drive))
            return false;
    if (!missing.isEmpty())
        report(tr("%1 was recorded with:\n\n%2\n\nwhich could not be found. It is played without, and may go wrong where "
                  "they are needed.")
                   .arg(name, missing.join("\n")));

    // Always from a cold start: what the snapshot does not hold is then
    // the same each time.
    emulator_->setupMachine(config, true);
    for (int drive = 0; drive < 2; ++drive) {
        if (discs[drive].isEmpty())
            continue;
        const QString error = discs_->insert(drive, discs[drive]);
        if (!error.isEmpty())
            report(error);
    }
    QString error;
    const bool playing = emulator_->playWinApeSession(session, &error);
    if (!playing)
        report(tr("Cannot play %1:\n%2.").arg(name, error));
    return playing;
}

bool MainWindow::playSessionData(std::span<const uint8_t> data, const QString& name, const QString& folder)
{
    bool playing = false;
    if (tuxape::WinApeSession::isOne(data)) {
        // One of WinAPE's own recordings.
        const auto session = tuxape::WinApeSession::parse(data);
        if (session)
            playing = playWinApeSession(*session, name, folder);
        else
            report(tr("Cannot play %1:\n%2.").arg(name, tr("the recording is damaged")));
    } else {
        const auto session = tuxape::Session::parse(data);
        QString error = tr("it is not a recorded session");
        playing = session && emulator_->playSession(*session, &error);
        if (!playing)
            report(tr("Cannot play %1:\n%2.").arg(name, error));
    }
    playSessionAction_->setChecked(playing);
    recordSessionAction_->setChecked(emulator_->recordingSession());
    updateDebugActions();
    return playing;
}

void MainWindow::toggleSessionRecording()
{
    if (emulator_->recordingSession()) {
        stopSessionRecording();
        return;
    }
    recordSessionAction_->setChecked(false);
    QString path = QFileDialog::getSaveFileName(this, tr("Session Recording"), recordingFolder_,
                                                tr("Session Recording Files (*.snr)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QLatin1String(".snr");
    recordingFolder_ = QFileInfo(path).absolutePath();
    // From where the machine stands, or from a machine just switched on.
    QMessageBox question(QMessageBox::Question, tr("Session Recording"), tr("Where is the recording to start from?"),
                         QMessageBox::NoButton, this);
    question.addButton(tr("Current State"), QMessageBox::AcceptRole);
    QAbstractButton* cold = question.addButton(tr("Cold Reset"), QMessageBox::DestructiveRole);
    QAbstractButton* cancel = question.addButton(QMessageBox::Cancel);
    question.exec();
    if (question.clickedButton() != cancel)
        startSessionRecording(path, question.clickedButton() == cold);
}

void MainWindow::toggleSessionPlayback()
{
    if (emulator_->playingSession()) {
        emulator_->stopPlayback();
        playSessionAction_->setChecked(false);
        return;
    }
    playSessionAction_->setChecked(false);
    const QString path = QFileDialog::getOpenFileName(this, tr("Session Recording"), recordingFolder_,
                                                      tr("Session Recording Files (*.snr);;All files (*)"));
    if (path.isEmpty())
        return;
    recordingFolder_ = QFileInfo(path).absolutePath();
    playSessionFile(path);
}

// The disc editor: the files and the sectors of the disc in a drive.
void MainWindow::editDisc(int drive)
{
    DiscEditorDialog dialog(emulator_, drive, this);
    dialog.exec();
    updateDiscActions();
}

// ---- recording -------------------------------------------------------------------

void MainWindow::toggleWavRecording()
{
    if (emulator_->recordingWav()) {
        emulator_->stopWavRecording();
    } else {
        QString path = QFileDialog::getSaveFileName(this, tr("Record WAV"), recordingFolder_, tr("WAV Files (*.wav)"));
        if (!path.isEmpty()) {
            if (QFileInfo(path).suffix().isEmpty())
                path += QLatin1String(".wav");
            recordingFolder_ = QFileInfo(path).absolutePath();
            if (!emulator_->startWavRecording(path))
                report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(path)));
        }
    }
    recordWavAction_->setChecked(emulator_->recordingWav());
}

void MainWindow::toggleAviRecording()
{
    if (emulator_->recordingAvi()) {
        emulator_->stopAviRecording();
    } else {
        QString path = QFileDialog::getSaveFileName(this, tr("Record AVI"), recordingFolder_, tr("AVI Files (*.avi)"));
        if (!path.isEmpty()) {
            if (QFileInfo(path).suffix().isEmpty())
                path += QLatin1String(".avi");
            recordingFolder_ = QFileInfo(path).absolutePath();
            if (!emulator_->startAviRecording(path))
                report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(path)));
        }
    }
    recordAviAction_->setChecked(emulator_->recordingAvi());
}

void MainWindow::toggleYmRecording()
{
    if (emulator_->recordingYm()) {
        if (!emulator_->stopYmRecording())
            report(tr("The YM file could not be written."));
    } else {
        QString path = QFileDialog::getSaveFileName(this, tr("Record YM"), recordingFolder_, tr("YM Files (*.ym)"));
        if (!path.isEmpty()) {
            if (QFileInfo(path).suffix().isEmpty())
                path += QLatin1String(".ym");
            recordingFolder_ = QFileInfo(path).absolutePath();
            if (!emulator_->startYmRecording(path))
                report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(path)));
        }
    }
    recordYmAction_->setChecked(emulator_->recordingYm());
}

// ---- cartridges ------------------------------------------------------------------

bool MainWindow::insertCartridgeFile(const QString& path)
{
    const auto data = tuxape::readFile(path.toStdString());
    const auto cartridge = data ? tuxape::Cartridge::parseCpr(*data) : std::nullopt;
    if (!cartridge) {
        report(tr("%1 is not a cartridge image.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    Settings settings = settings_;
    settings.machine = emulator_->machine();
    if (!settings.machine.isPlus()) {
        // A CPC's own ROMs have no place in a Plus: its firmware, BASIC
        // and AMSDOS are in the cartridge. Other ROMs stay on their board.
        settings.machine.lowerRom.clear();
        settings.machine.upperRoms[0].clear();
        settings.machine.upperRoms[7].clear();
    }
    settings.machine.cartridge = QDir::toNativeSeparators(path).toStdString();
    settings.machine.cartridgeEnabled = settings.machine.plus = true;
    // A cartridge takes the C4CPC's place.
    settings.machine.c4cpc = false;
    settings.crtcType = static_cast<int>(tuxape::CrtcType::AsicPlus);
    const QString error = emulator_->setupMachine(settings.machine, true);
    emulator_->setCrtcType(tuxape::CrtcType::AsicPlus);
    settings_ = settings;
    cartridgeFolder_ = QFileInfo(path).absolutePath();
    lastProgram_ = path;
    if (!error.isEmpty())
        report(tr("%1.").arg(error.left(1).toUpper() + error.mid(1)));
    else if (cartridge->pages() > tuxape::Cartridge::kMaxPages && !settings_.machine.largeCartridges)
        report(tr("This cartridge is of %1K: only its first 512K are used. \"Cartridges over 512K\", on the Memory "
                  "page of the settings, gives the rest.")
                   .arg(cartridge->pages() * 16));
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    return error.isEmpty();
}

QString MainWindow::insertDandanatorFile(const QString& path)
{
    using tuxape::Card;
    if (!QFileInfo(path).isFile())
        return tr("%1 is not there.").arg(QDir::toNativeSeparators(path));
    Settings settings = settings_;
    settings.machine = emulator_->machine();
    if (!settings.machine.hasCard(Card::Dandanator)) {
        const auto free = std::find(settings.machine.cards.begin(), settings.machine.cards.end(), Card::None);
        if (free == settings.machine.cards.end())
            return tr("The four places of the expansion port are taken: take a card out in Settings > Expansions.");
        *free = Card::Dandanator;
    }
    settings.machine.dandanatorFile = QDir::toNativeSeparators(path).toStdString();
    settings.machine.dandanatorBoot = tuxape::Dandanator::Boot::Cartridge;
    const QString error = emulator_->setupMachine(settings.machine, true);
    if (!error.isEmpty())
        return error;
    settings_ = settings;
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    return {};
}

void MainWindow::chooseCartridge()
{
    const QString folder = cartridgeFolder_.isEmpty() ? QString::fromStdString(tuxape::defaultRomDir().string())
                                                      : cartridgeFolder_;
    const QString path = QFileDialog::getOpenFileName(this, tr("Load Cartridge"), folder,
                                                      tr("Cartridges (*.cpr);;All files (*)"));
    if (!path.isEmpty())
        insertCartridgeFile(path);
    screen_->setFocus();
}

// ---- the cassette deck ---------------------------------------------------------

bool MainWindow::insertTapeFile(const QString& path)
{
    const auto data = tuxape::readFile(path.toStdString());
    if (!insertTapeData(data ? std::span<const uint8_t>(*data) : std::span<const uint8_t>(), path))
        return false;
    tapeFolder_ = QFileInfo(path).absolutePath();
    lastProgram_ = path;
    return true;
}

bool MainWindow::insertTapeData(std::span<const uint8_t> data, const QString& name)
{
    auto tape = tuxape::Tape::parse(data);
    if (!tape) {
        report(tr("%1 is not a tape image.").arg(QDir::toNativeSeparators(name)));
        return false;
    }
    finishTapeRecording(false);
    emulator_->withMachine([&](tuxape::Cpc& cpc) {
        cpc.tape().insert(std::move(*tape));
        cpc.tape().play(cpc.microseconds());
    });
    tapePath_ = name;
    if (tapeDialog_)
        tapeDialog_->setTape(tapePath_);
    updateTapeActions();
    return true;
}

void MainWindow::chooseTape()
{
    const QString path = QFileDialog::getOpenFileName(this, tr("Insert Tape Image"), tapeFolder_,
                                                      tr("Tape images (*.cdt *.tzx *.wav *.voc);;All files (*)"));
    if (!path.isEmpty())
        insertTapeFile(path);
}

void MainWindow::removeTape()
{
    finishTapeRecording(false);
    emulator_->withMachine([](tuxape::Cpc& cpc) { cpc.tape().eject(); });
    tapePath_.clear();
    if (tapeDialog_)
        tapeDialog_->setTape(QString());
    updateTapeActions();
}

void MainWindow::showTapeControl()
{
    if (!tapeDialog_) {
        tapeDialog_ = new TapeDialog(emulator_, this);
        tapeDialog_->setTape(tapePath_);
        connect(tapeDialog_, &TapeDialog::openRequested, this, &MainWindow::chooseTape);
        connect(tapeDialog_, &TapeDialog::ejectRequested, this, &MainWindow::removeTape);
        connect(tapeDialog_, &TapeDialog::recordRequested, this, &MainWindow::pressRecord);
        tapeDialog_->setRecording(tapeRecording_);
    }
    tapeDialog_->show();
    tapeDialog_->raise();
}

void MainWindow::updateTapeActions()
{
    const bool loaded = emulator_->withMachine([](tuxape::Cpc& cpc) { return cpc.tape().loaded(); });
    const bool recording = !tapeRecording_.isEmpty();
    removeTapeAction_->setEnabled(loaded);
    // Record holds Play down: Stop comes first.
    for (QAction* action : {rewindTapeAction_, playTapeAction_})
        action->setEnabled(loaded && !recording);
    recordTapeAction_->setChecked(recording);
}

// "Press Record": asks for the file to record to, or ends the recording
// under way.
void MainWindow::pressRecord()
{
    if (!tapeRecording_.isEmpty()) {
        stopTapeRecording();
        return;
    }
    QString path = QFileDialog::getSaveFileName(this, tr("Tape Recording"), tapeFolder_,
                                                tr("Tape images (*.cdt);;All files (*)"));
    if (path.isEmpty()) {
        updateTapeActions();
        return;
    }
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".cdt");
    tapeFolder_ = QFileInfo(path).absolutePath();
    recordTape(path);
}

bool MainWindow::recordTape(const QString& path)
{
    finishTapeRecording(false);
    emulator_->withMachine([](tuxape::Cpc& cpc) { cpc.tape().record(cpc.microseconds()); });
    tapeRecording_ = path;
    if (tapeDialog_)
        tapeDialog_->setRecording(tapeRecording_);
    updateTapeActions();
    return true;
}

bool MainWindow::stopTapeRecording()
{
    return finishTapeRecording(true);
}

// Writes what was recorded to its file, and puts that tape in the deck if
// asked to. Nothing is done when no recording is under way.
bool MainWindow::finishTapeRecording(bool intoDeck)
{
    if (tapeRecording_.isEmpty())
        return false;
    const QString path = std::exchange(tapeRecording_, QString());
    const std::vector<uint32_t> recorded = emulator_->withMachine([](tuxape::Cpc& cpc) {
        cpc.tape().stop(cpc.microseconds());
        return cpc.tape().takeRecording();
    });
    if (tapeDialog_)
        tapeDialog_->setRecording(QString());
    updateTapeActions();
    const std::vector<uint8_t> file = tuxape::Tape::cdtFromRecording(recorded);
    if (file.empty()) {
        report(tr("Nothing was written to the tape: %1 was not made.").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    QFile out(path);
    if (!out.open(QIODevice::WriteOnly) ||
        out.write(reinterpret_cast<const char*>(file.data()), static_cast<qint64>(file.size())) !=
            static_cast<qint64>(file.size())) {
        report(tr("Cannot write %1: %2").arg(QDir::toNativeSeparators(path), out.errorString()));
        return false;
    }
    out.close();
    return !intoDeck || insertTapeFile(path);
}

// The Library window: the program chosen there goes into the machine, a
// disc in its drive, a tape in the deck, a snapshot as it is.
void MainWindow::showLibrary()
{
    // With no folder named, or none of those named left, the Library's own
    // "library" folder is looked in, if there is one. It is not written
    // down as the user's choice.
    const QStringList folders = libraryFoldersOrDefault(settings_.libraryFolders);
    LibraryDialog dialog(folders, this);
    dialog.setCategory(libraryCategory_);
    dialog.setSearch(librarySearch_);
    dialog.setFilters(libraryFilters_);
    dialog.setSort(librarySortColumn_, librarySortOrder_);
    dialog.setThumbnailSize(settings_.libraryThumbnailSize);
    dialog.setThumbnailView(settings_.libraryThumbnailView);
    // The size it was left at, maximized or not.
    const Settings::WindowPlace place = settings_.windowPlaces.value("Library");
    placeWindow(&dialog, "Library");
    const int closed = dialog.exec();
    placeNames_.remove(&dialog);
    librarySearch_ = dialog.search();
    libraryFilters_ = dialog.filters();
    libraryCategory_ = dialog.category();
    librarySortColumn_ = dialog.sortColumn();
    librarySortOrder_ = dialog.sortOrder();
    if (dialog.folders() != folders || dialog.thumbnailView() != settings_.libraryThumbnailView ||
        dialog.thumbnailSize() != settings_.libraryThumbnailSize || settings_.windowPlaces.value("Library") != place) {
        if (dialog.folders() != folders)
            settings_.libraryFolders = dialog.folders();
        settings_.libraryThumbnailView = dialog.thumbnailView();
        settings_.libraryThumbnailSize = dialog.thumbnailSize();
        if (!settings_.save())
            report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    }
    const LibraryEntry* chosen = dialog.chosen();
    if (closed != QDialog::Accepted || !chosen)
        return;
    if (chosen->member.isEmpty()) {
        if (chosen->kind == LibraryEntry::Snapshot)
            loadSnapshotFile(chosen->path);
        else if (chosen->kind == LibraryEntry::Session)
            playSessionFile(chosen->path);
        else if (chosen->kind == LibraryEntry::Tape)
            insertTapeFile(chosen->path);
        else if (chosen->kind == LibraryEntry::Cartridge)
            insertCartridgeFile(chosen->path);
        else if (saveBeforeLeaving(dialog.drive()))
            insertDiscFile(dialog.drive(), chosen->path);
        return;
    }
    // Out of an archive: the program is used as it is in there, and a disc
    // cannot be written back.
    const QString name = libraryDisplayPath(*chosen);
    const auto data = libraryData(*chosen);
    if (!data)
        report(tr("Cannot read %1.").arg(name));
    else if (chosen->kind == LibraryEntry::Snapshot)
        loadSnapshotData(*data, name);
    else if (chosen->kind == LibraryEntry::Session)
        playSessionData(*data, name);
    else if (chosen->kind == LibraryEntry::Tape)
        insertTapeData(*data, name);
    else if (chosen->kind == LibraryEntry::Cartridge) {
        // A cartridge is named in the settings, to be there at the next
        // start: it is taken out of its archive and kept beside them.
        const QString folder = QFileInfo(Settings::file()).absolutePath() + "/Cartridge";
        const QString file = folder + '/' + QFileInfo(chosen->member).fileName();
        QDir().mkpath(folder);
        if (tuxape::writeFile(file.toStdString(), *data))
            insertCartridgeFile(file);
        else
            report(tr("Cannot write %1.").arg(QDir::toNativeSeparators(file)));
    } else if (saveBeforeLeaving(dialog.drive()))
        report(discs_->insertImage(dialog.drive(), *data, name));
}

void MainWindow::autoType()
{
    AutoTypeDialog dialog(autoTypeText_, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    autoTypeText_ = dialog.text();
    emulator_->autoType(autoTypeText_);
}

void MainWindow::toggleFullScreen()
{
    if (isFullScreen())
        showNormal();
    else
        showFullScreen();
    applyWindowOptions();
    screen_->setFocus();
}

void MainWindow::paste()
{
    emulator_->autoType(QApplication::clipboard()->text());
}

void MainWindow::updateStats(int speedPercent, int framesPerSecond)
{
    if (emulator_->isPaused())
        return;
    QString text = tr("%1%  FPS: %2").arg(speedPercent).arg(framesPerSecond);
    recordAviAction_->setChecked(emulator_->recordingAvi());
    // A session playing: where it is, and how long it is.
    if (emulator_->playingSession()) {
        const auto [played, total] = emulator_->playbackPosition();
        auto clock = [](uint32_t frames) {
            return QStringLiteral("%1:%2").arg(frames / 50 / 60).arg(frames / 50 % 60, 2, 10, QLatin1Char('0'));
        };
        text += tr("  Playback %1 / %2").arg(clock(played), clock(total));
    } else if (emulator_->recordingSession()) {
        text += tr("  Recording");
    }
    statusLabel_->setText(text);
}

// ---- disc drives -----------------------------------------------------------

void MainWindow::report(const QString& error)
{
    if (!error.isEmpty())
        QMessageBox::warning(this, windowTitle(), error);
}

bool MainWindow::insertDiscFile(int drive, const QString& path)
{
    const bool gotek = discs_->gotekDrive() == drive;
    const QString error = discs_->insert(drive, path);
    report(error);
    if (error.isEmpty() && gotek)
        screen_->showNote(tr("Drive %1: is a 3\" drive again, the Gotek is out").arg(driveLetter(drive)));
    if (error.isEmpty()) {
        discFolder_ = QFileInfo(path).absolutePath();
        lastProgram_ = path;
    }
    return error.isEmpty();
}

bool MainWindow::saveBeforeLeaving(int drive)
{
    const DiscManager::Info info = discs_->info(drive);
    if (!info.present || !info.modified || info.readOnly || info.path.isEmpty())
        return true;
    if (discs_->promptToSave()) {
        const auto answer = QMessageBox::question(
            this, windowTitle(),
            tr("The disc in drive %1: has been changed.\n\nSave the changes to %2?")
                .arg(driveLetter(drive))
                .arg(QDir::toNativeSeparators(info.path)),
            QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel);
        if (answer == QMessageBox::Cancel)
            return false;
        if (answer == QMessageBox::No)
            return true;
    }
    const QString error = discs_->save(drive);
    report(error);
    return error.isEmpty();
}

void MainWindow::chooseDisc(int drive)
{
    // The first time, the "dsk" folder of the user's if there is one.
    QString folder = discFolder_;
    if (const QDir beside(userFolder()); folder.isEmpty() && beside.exists("dsk"))
        folder = beside.filePath("dsk");
    const QString path = QFileDialog::getOpenFileName(
        this, tr("Insert Disc Image in Drive %1:").arg(driveLetter(drive)), folder, discFilter());
    if (!path.isEmpty() && saveBeforeLeaving(drive))
        insertDiscFile(drive, path);
    screen_->setFocus();
}

bool MainWindow::loadSnapshotFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        report(tr("Cannot read %1:\n%2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    if (!loadSnapshotData({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())},
                          QDir::toNativeSeparators(path)))
        return false;
    snapshotPath_ = path;
    snapshotFolder_ = QFileInfo(path).absolutePath();
    updateSnapshotAction_->setEnabled(true);
    return true;
}

bool MainWindow::loadSnapshotData(std::span<const uint8_t> data, const QString& name)
{
    std::string error;
    // A snapshot is another machine: what Auto Type had still to type was
    // not for it.
    emulator_->cancelAutoType();
    const bool ok = emulator_->withMachine([&](tuxape::Cpc& cpc) { return tuxape::loadSnapshot(cpc, data, &error); });
    if (!ok)
        report(tr("Cannot load %1:\n%2").arg(name, QString::fromStdString(error)));
    return ok;
}

std::vector<uint8_t> MainWindow::snapshotBytes()
{
    using tuxape::CpcModel;
    using tuxape::SnapshotMachine;
    const CpcModel model = emulator_->model();
    const SnapshotMachine machine = model == CpcModel::Cpc464     ? SnapshotMachine::Cpc464
                                    : model == CpcModel::Cpc664   ? SnapshotMachine::Cpc664
                                    : model == CpcModel::Plus464  ? SnapshotMachine::Plus464
                                    : model == CpcModel::Plus6128 ? SnapshotMachine::Plus6128
                                                                  : SnapshotMachine::Cpc6128;
    return emulator_->withMachine([&](tuxape::Cpc& cpc) { return tuxape::saveSnapshot(cpc, machine); });
}

bool MainWindow::saveSnapshotFile(const QString& path)
{
    const std::vector<uint8_t> bytes = snapshotBytes();
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()))
               != static_cast<qint64>(bytes.size())) {
        report(tr("Cannot write %1:\n%2").arg(QDir::toNativeSeparators(path), file.errorString()));
        return false;
    }
    snapshotPath_ = path;
    snapshotFolder_ = QFileInfo(path).absolutePath();
    updateSnapshotAction_->setEnabled(true);
    return true;
}

void MainWindow::whilePaused(const std::function<void()>& ask)
{
    const bool wasRunning = !emulator_->isPaused();
    if (wasRunning) {
        emulator_->setPaused(true);
        updateDebugActions();
    }
    ask();
    if (wasRunning) {
        emulator_->setPaused(false);
        updateDebugActions();
    }
}

void MainWindow::chooseSnapshot()
{
    // No state is taken nor put back with the machine running under the
    // window.
    whilePaused([this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Load Snapshot"), snapshotFolder_, snapshotFilter());
        if (!path.isEmpty())
            loadSnapshotFile(path);
    });
    screen_->setFocus();
}

void MainWindow::saveSnapshotAs()
{
    whilePaused([this] {
        QString path = QFileDialog::getSaveFileName(this, tr("Save Snapshot"), snapshotFolder_, snapshotFilter());
        if (!path.isEmpty()) {
            if (QFileInfo(path).suffix().isEmpty())
                path += QLatin1String(".sna");
            saveSnapshotFile(path);
        }
    });
    screen_->setFocus();
}

QString MainWindow::quickStatePath() const
{
    const auto nameOf = [](const QString& path) { return QFileInfo(path).completeBaseName(); };
    QString name;
    const tuxape::MachineConfig machine = emulator_->machine();
    // A Plus's cartridge first: the state is that cartridge's, and needs it.
    if (machine.isPlus())
        name = nameOf(QString::fromStdString(machine.cartridge));
    else if (const DiscManager::Info a = discs_->info(0); a.present && !a.path.isEmpty())
        name = nameOf(a.path);
    else if (!tapePath_.isEmpty())
        name = nameOf(tapePath_);
    else if (!snapshotPath_.isEmpty())
        name = nameOf(snapshotPath_);
    // A name a file can have anywhere.
    static const QRegularExpression unfit(QStringLiteral(R"([\\/:*?"<>|\x00-\x1F])"));
    name = name.replace(unfit, QStringLiteral("_")).trimmed();
    if (name.isEmpty())
        name = QStringLiteral("quicksave");
    return Settings::saveStatesFolder() + '/' + name + QStringLiteral(".sna");
}

void MainWindow::changeLanguage(const QString& code)
{
    if (code == settings_.language)
        return;
    settings_.language = code;
    if (!settings_.save())
        report(tr("Cannot save the settings to %1.").arg(QDir::toNativeSeparators(Settings::file())));
    QMessageBox box(QMessageBox::Question, tr("Language"),
                    tr("TuxAPE starts again to change its language. The machine keeps its state, its discs and its "
                       "tape, and the windows open again where they are."),
                    QMessageBox::NoButton, this);
    QPushButton* now = box.addButton(tr("Start Again Now"), QMessageBox::AcceptRole);
    box.addButton(tr("At the Next Start"), QMessageBox::RejectRole);
    box.setDefaultButton(now);
    whilePaused([&] { box.exec(); });
    if (box.clickedButton() != now)
        return;
    restartArguments_ = startAgainArguments();
    // Closing asks about the discs and the sources not saved, as when
    // TuxAPE quits; the user may stay instead.
    if (restartArguments_.isEmpty() || !close())
        restartArguments_.clear();
}

QStringList MainWindow::startAgainArguments()
{
    // Written as a snapshot, but not one the user saved: the snapshot of
    // File > Update Snapshot stays theirs.
    const QString state = QDir(QDir::tempPath())
                              .filePath(QString("tuxape-%1-restart.sna").arg(QCoreApplication::applicationPid()));
    const std::vector<uint8_t> bytes = snapshotBytes();
    QFile file(state);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()))
               != static_cast<qint64>(bytes.size())) {
        report(tr("Cannot write %1:\n%2").arg(QDir::toNativeSeparators(state), file.errorString()));
        return {};
    }
    QStringList arguments{"--resume", state};
    for (int drive = 0; drive < DiscManager::kDrives; ++drive) {
        const DiscManager::Info disc = discs_->info(drive);
        // A disc that came out of an archive has no file to be put in again.
        if (disc.present && QFileInfo::exists(disc.path))
            arguments << "--insert" << QString("%1:%2").arg(QChar('A' + drive), disc.path);
    }
    if (!tapePath_.isEmpty() && QFileInfo::exists(tapePath_))
        arguments << "--tape" << tapePath_;
    // The symbol files loaded, read again.
    QStringList symbolFiles;
    for (const tuxape::AsmSymbol& symbol : emulator_->symbols()) {
        const QString file = QString::fromStdString(symbol.file);
        if (emulator_->symbolLoaded(symbol.name) && !symbolFiles.contains(file) && QFileInfo::exists(file))
            symbolFiles << file;
    }
    for (const QString& file : symbolFiles)
        arguments << "--sym" << file;
    return arguments;
}

bool MainWindow::resumeFrom(const QString& stateFile)
{
    QFile file(stateFile);
    if (!file.open(QIODevice::ReadOnly)) {
        report(tr("Cannot read %1:\n%2").arg(QDir::toNativeSeparators(stateFile), file.errorString()));
        return false;
    }
    const QByteArray bytes = file.readAll();
    file.remove();
    return loadSnapshotData({reinterpret_cast<const uint8_t*>(bytes.constData()), static_cast<size_t>(bytes.size())},
                            QDir::toNativeSeparators(stateFile));
}

bool MainWindow::quickSaveState()
{
    const QString path = quickStatePath();
    const std::vector<uint8_t> bytes = snapshotBytes();
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)
        || file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()))
               != static_cast<qint64>(bytes.size())) {
        screen_->showNote(tr("The state could not be saved: %1").arg(file.errorString()));
        return false;
    }
    screen_->showNote(tr("State saved: %1 (F6 goes back to it)").arg(QFileInfo(path).completeBaseName()));
    return true;
}

bool MainWindow::quickLoadState()
{
    const QString path = quickStatePath();
    const QString name = QFileInfo(path).completeBaseName();
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        screen_->showNote(tr("No state saved for %1 yet: F5 saves one").arg(name));
        return false;
    }
    const QByteArray data = file.readAll();
    if (!loadSnapshotData(std::span(reinterpret_cast<const uint8_t*>(data.constData()), static_cast<size_t>(data.size())), name))
        return false;
    screen_->showNote(tr("State loaded: %1").arg(name));
    return true;
}

void MainWindow::newBlankDisc(int drive)
{
    QString path = QFileDialog::getSaveFileName(
        this, tr("New Blank Disc for Drive %1:").arg(driveLetter(drive)), discFolder_, discFilter());
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".dsk");
    FormatDialog dialog(this);
    dialog.setWindowTitle(tr("New Blank Disc"));
    if (dialog.exec() != QDialog::Accepted || !saveBeforeLeaving(drive))
        return;
    const QString error = discs_->createBlank(drive, path, dialog.format());
    report(error);
    if (error.isEmpty())
        discFolder_ = QFileInfo(path).absolutePath();
    screen_->setFocus();
}

void MainWindow::formatDisc(int drive)
{
    FormatDialog dialog(this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const auto answer = QMessageBox::warning(
        this, windowTitle(),
        tr("Formatting will erase everything on the disc in drive %1:.").arg(driveLetter(drive)),
        QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel);
    if (answer == QMessageBox::Ok)
        discs_->format(drive, dialog.format(), dialog.clearUnused());
    screen_->setFocus();
}

void MainWindow::useGotek(int drive)
{
    if (discs_->gotekDrive() == drive || !saveBeforeLeaving(drive))
        return;
    discs_->setGotek(drive);
    // Its key: the one it had, if the folder is still there; else the one
    // TuxAPE comes with (gotek/, the HxC Manager on it); else one to choose.
    if (discs_->gotekKey().isEmpty() || !QFileInfo(discs_->gotekKey()).isDir()) {
        if (const QString ready = userFolder() + QStringLiteral("/gotek"); QFileInfo(ready).isDir())
            report(discs_->setGotekKey(ready));
        else
            chooseGotekKey();
    }
}

void MainWindow::chooseGotekKey()
{
    QString start = discs_->gotekKey();
    if (start.isEmpty())
        start = QFileInfo(userFolder() + QStringLiteral("/gotek")).isDir() ? userFolder() + QStringLiteral("/gotek") : userFolder();
    const QString folder = QFileDialog::getExistingDirectory(this, tr("The Gotek's USB Key: a Folder"), start);
    if (!folder.isEmpty())
        report(discs_->setGotekKey(folder));
    updateGotek();
}

void MainWindow::removeDisc(int drive)
{
    if (saveBeforeLeaving(drive))
        discs_->remove(drive);
}

void MainWindow::flipDisc(int drive)
{
    discs_->flip(drive);
}

void MainWindow::swapDiscs()
{
    discs_->swap();
}

void MainWindow::driveSetup()
{
    DriveSetupDialog dialog(discs_, this);
    connect(&dialog, &DriveSetupDialog::openRequested, this, &MainWindow::chooseDisc);
    connect(&dialog, &DriveSetupDialog::removeRequested, this, &MainWindow::removeDisc);
    connect(&dialog, &DriveSetupDialog::flipRequested, this, &MainWindow::flipDisc);
    connect(&dialog, &DriveSetupDialog::editRequested, this, &MainWindow::editDisc);
    connect(&dialog, &DriveSetupDialog::swapRequested, this, &MainWindow::swapDiscs);
    connect(&dialog, &DriveSetupDialog::gotekRequested, this, &MainWindow::useGotek);
    connect(&dialog, &DriveSetupDialog::gotekKeyRequested, this, &MainWindow::chooseGotekKey);
    connect(&dialog, &DriveSetupDialog::gotekPressed, this, [this](int buttons) { discs_->pressGotek(buttons); });
    dialog.exec();
    screen_->setFocus();
}

void MainWindow::updateDiscActions()
{
    for (int drive = 0; drive < DiscManager::kDrives; ++drive) {
        const DiscManager::Info info = discs_->info(drive);
        driveActions_[drive].edit->setEnabled(info.present);
        driveActions_[drive].format->setEnabled(info.present);
        driveActions_[drive].remove->setEnabled(info.present);
        driveLed_[drive]->setToolTip(info.present ? QDir::toNativeSeparators(info.path) : tr("No disc"));
    }
}

void MainWindow::updateGotek()
{
    const DiscManager::GotekState state = discs_->gotekState();
    if (state == gotekShown_ && gotekBox_->isVisible() == (state.drive >= 0))
        return;
    gotekShown_ = state;
    gotekBox_->setVisible(state.drive >= 0);
    if (state.drive < 0)
        return;
    gotekLabel_->setText(tr("Gotek %1:").arg(driveLetter(state.drive)));
    QString about;
    if (!state.keyIn)
        about = tr("Gotek in drive %1: no USB key (Drive Setup, F2)").arg(driveLetter(state.drive));
    else if (state.directAccess)
        about = tr("Gotek in drive %1: a program is reading its USB key").arg(driveLetter(state.drive));
    else
        about = tr("Gotek in drive %1: slot %2 of %3, %4")
                    .arg(driveLetter(state.drive))
                    .arg(state.slot)
                    .arg(state.slotCount)
                    .arg(state.image.isEmpty() ? tr("no image") : state.image);
    gotekPanel_->setState(state.digits, about);
}

void MainWindow::updateDriveLights()
{
    updateGotek();
    const int lit = discs_->activity().activeDrive;
    if (lit == litDrive_)
        return;
    litDrive_ = lit;
    for (int drive = 0; drive < DiscManager::kDrives; ++drive)
        driveLed_[drive]->setStyleSheet(QLatin1String(drive == lit ? kLedOn : kLedOff));
}

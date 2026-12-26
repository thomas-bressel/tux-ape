#include "setupdialog.h"

#include "help.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>

#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QStyle>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "pluginmanager.h"
#include "pluginsignature.h"

#include "contrast.h"
#include "core/cartridge.h"
#include "core/files.h"
#include "core/gate_array.h"
#include "core/setup.h"
#include "core/version.h"

namespace {

// A file of the ROM folders goes by its name, as in WinAPE.ini, when that
// name finds that very file again, in whichever of their folders it is;
// any other file by its path.
QString nameOrPath(const QString& path)
{
    const QFileInfo file(path);
    const std::filesystem::path found = tuxape::findRom(file.fileName().toStdString(), tuxape::defaultRomDir());
    std::error_code ignored;
    if (!found.empty() && std::filesystem::equivalent(found, file.filesystemAbsoluteFilePath(), ignored))
        return file.fileName();
    return QDir::toNativeSeparators(path);
}

// A control of WinAPE's that TuxAPE has no use for yet.
template <class Widget>
Widget* notYet(Widget* widget)
{
    widget->setEnabled(false);
    widget->setToolTip(SetupDialog::tr("Not available yet"));
    return widget;
}

// The speed slider. Its range is so wide that the pointer cannot stop on 100
// exactly, and a machine a few per cent off runs too fast and out of tune
// without saying why: dragged near 100, it settles there. The arrow keys
// still go one per cent at a time. The wheel is not its business: a turn of
// it over the page must not change the machine's speed.
constexpr int kSpeedSnap = 10;

class SpeedSlider : public QSlider {
public:
    using QSlider::QSlider;

protected:
    void wheelEvent(QWheelEvent* event) override { event->ignore(); }
};

QString versionInformation()
{
    return SetupDialog::tr(
               "<h3>TuxAPE - What's New</h3>"
               "<p><b>Version %1</b></p>"
               "<p>TuxAPE is a free replica of the WinAPE 2.0 Beta 2 Amstrad CPC emulator. It is unfinished: "
               "the menu entries and settings shown greyed out are still to come.</p>"
               "<p><b><u>Credits</u></b></p>"
               "<p>WinAPE, whose look and behaviour TuxAPE reproduces, is the work of Richard Wilson.</p>"
               "<p>Technical information from the \"Amstrad CPC CRTC Compendium\" by Longshot / Logon System "
               "(CC BY-NC-ND).</p>"
               "<p>The emulation is checked with the test programs Kevin Thacker wrote for the Arnold emulator "
               "and with the \"Shaker\" by Longshot / Logon System, whose results on real machines are "
               "published at shaker.logonsystem.eu.</p>")
        .arg(QString::fromLatin1(tuxape::versionString()));
}

// The list of ROMs keeps each name in the item's UserRole and shows it, or
// the words WinAPE has for an empty place. The cell is edited with a combo
// box offering the images of the ROM folder and, last, a file of the
// user's choosing.
class RomDelegate : public QStyledItemDelegate {
public:
    explicit RomDelegate(SetupDialog* dialog)
        : QStyledItemDelegate(dialog)
        , dialog_(dialog)
    {
    }

    QWidget* createEditor(QWidget* parent, const QStyleOptionViewItem&, const QModelIndex& index) const override
    {
        const int row = index.row();
        // A row the X-MEM has taken is not the page's to change.
        if (dialog_->xmemTakesRow(row))
            return nullptr;
        const QString current = dialog_->rom(row);
        auto* combo = new QComboBox(parent);
        combo->addItem(SetupDialog::emptyRomText(row), QString());
        bool listed = current.isEmpty();
        for (const std::string& name : tuxape::romNames(tuxape::defaultRomDir())) {
            const QString text = QString::fromStdString(name);
            combo->addItem(text, text);
            listed = listed || text.compare(current, Qt::CaseInsensitive) == 0;
        }
        // Then those of the user's own folder, which are found by name too.
        for (const std::string& name : tuxape::romNames(tuxape::userRomDir())) {
            const QString text = QString::fromStdString(name);
            if (combo->findText(text, Qt::MatchFixedString) >= 0)
                continue;
            combo->addItem(text, text);
            listed = listed || text.compare(current, Qt::CaseInsensitive) == 0;
        }
        if (!listed)
            combo->addItem(QDir::toNativeSeparators(current), current);
        combo->addItem(SetupDialog::tr("Select File..."), kSelectFile);
        // The choice is taken as soon as it is made. A file is asked for
        // once the list is closed, and not by the list: the file window
        // takes the focus, the table deletes a list that has lost it, and
        // the list would be gone when the window returns.
        connect(combo, &QComboBox::activated, this, [this, combo, row](int choice) {
            const QString name = combo->itemData(choice).toString();
            if (name == kSelectFile)
                QMetaObject::invokeMethod(dialog_, [dialog = dialog_, row] { dialog->chooseRom(row); },
                                          Qt::QueuedConnection);
            else
                dialog_->setRom(row, name);
            emit const_cast<RomDelegate*>(this)->closeEditor(combo);
        });
        return combo;
    }

    void setEditorData(QWidget* editor, const QModelIndex& index) const override
    {
        auto* combo = static_cast<QComboBox*>(editor);
        const QString current = dialog_->rom(index.row());
        for (int i = 0; i < combo->count(); ++i)
            if (combo->itemData(i).toString().compare(current, Qt::CaseInsensitive) == 0) {
                combo->setCurrentIndex(i);
                break;
            }
    }

    // The combo box has already said what it had to say.
    void setModelData(QWidget*, QAbstractItemModel*, const QModelIndex&) const override {}

protected:
    void initStyleOption(QStyleOptionViewItem* option, const QModelIndex& index) const override
    {
        QStyledItemDelegate::initStyleOption(option, index);
        // The X-MEM's own ROM in that place: greyed, but as far as it can
        // be read, for it says what the machine has there; in italics and
        // in words too, a grey alone being little to go by.
        if (dialog_->xmemTakesRow(index.row())) {
            option->text = dialog_->xmemRowText(index.row());
            option->font.setItalic(true);
            const QColor grey = option->palette.color(QPalette::Disabled, QPalette::Text);
            option->palette.setColor(QPalette::Text, readable(grey, option->palette.color(QPalette::Base)));
            return;
        }
        const QString name = dialog_->rom(index.row());
        option->text = name.isEmpty() ? SetupDialog::emptyRomText(index.row()) : QDir::toNativeSeparators(name);
    }

private:
    static inline const QString kSelectFile = QStringLiteral("<select file>");
    SetupDialog* dialog_;
};

}  // namespace

SetupDialog::SetupDialog(const Settings& settings, QWidget* parent)
    : QDialog(parent)
    , opened_(settings)
{
    setWindowTitle(tr("TuxAPE - Setup"));

    auto* profileRow = new QHBoxLayout;
    auto* profileLabel = new QLabel(tr("&Profile:"));
    profile_ = new QComboBox;
    profile_->setObjectName("cbProfile");
    fillProfiles();
    profileLabel->setBuddy(profile_);
    connect(profile_, &QComboBox::activated, this, &SetupDialog::profileChosen);
    auto* saveProfile = new QPushButton(style()->standardIcon(QStyle::SP_DialogSaveButton), tr("Save"));
    saveProfile->setObjectName("bSaveProfile");
    connect(saveProfile, &QPushButton::clicked, this, &SetupDialog::saveProfileAs);
    profileRow->addWidget(profileLabel);
    profileRow->addWidget(profile_, 1);
    profileRow->addSpacing(40);
    profileRow->addWidget(saveProfile);

    tabs_ = new QTabWidget;
    tabs_->setObjectName("PageControl");
    tabs_->addTab(createGeneralPage(), tr("General"));
    tabs_->addTab(createDisplayPage(), tr("Display"));
    tabs_->addTab(createSoundPage(), tr("Sound"));
    tabs_->addTab(createMemoryPage(), tr("Memory"));
    tabs_->addTab(createInputPage(), tr("Input"));
    tabs_->addTab(createOtherPage(), tr("Other"));
    tabs_->addTab(createPluginsPage(), tr("Plugins"));
    setAcceptDrops(true);
    tabs_->addTab(createExpansionsPage(), tr("Expansions"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help);
    wireHelp(buttons->button(QDialogButtonBox::Help));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    // The keyboard layout's Load and Save sit beside OK, on the Input page
    // only.
    loadKeys_ = new QPushButton(style()->standardIcon(QStyle::SP_DialogOpenButton), tr("Load Layout..."));
    loadKeys_->setObjectName("bLoadKeys");
    loadKeys_->setToolTip(tr("Which keys of this computer press which keys of the CPC: a layout saved before, or "
                             "one of WinAPE's (.kbd)"));
    saveKeys_ = new QPushButton(style()->standardIcon(QStyle::SP_DialogSaveButton), tr("Save Layout..."));
    saveKeys_->setObjectName("bSaveKeys");
    saveKeys_->setToolTip(tr("Keeps which keys of this computer press which keys of the CPC, in a file (.kbd)"));
    connect(loadKeys_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Load Keyboard Layout"), keyboardFile_,
                                                          tr("Keyboard layouts (*.kbd);;All files (*)"));
        if (!path.isEmpty() && !loadKeyboard(path))
            QMessageBox::warning(this, windowTitle(), tr("%1 is not a keyboard layout.").arg(QDir::toNativeSeparators(path)));
    });
    connect(saveKeys_, &QPushButton::clicked, this, [this] {
        QString path = QFileDialog::getSaveFileName(this, tr("Save Keyboard Layout"), keyboardFile_,
                                                    tr("Keyboard layouts (*.kbd);;All files (*)"));
        if (path.isEmpty())
            return;
        if (QFileInfo(path).suffix().isEmpty())
            path += ".kbd";
        if (!saveKeyboard(path))
            QMessageBox::warning(this, windowTitle(), tr("Cannot write %1.").arg(QDir::toNativeSeparators(path)));
    });
    auto* bottomRow = new QHBoxLayout;
    bottomRow->addWidget(loadKeys_);
    bottomRow->addWidget(saveKeys_);
    bottomRow->addStretch(1);
    bottomRow->addWidget(buttons);
    auto showKeyButtons = [this](int page) {
        loadKeys_->setVisible(page == Input);
        saveKeys_->setVisible(page == Input);
        // The machine may have changed on the Memory page meanwhile.
        if (page == Input)
            updateKeyboard();
    };
    connect(tabs_, &QTabWidget::currentChanged, this, showKeyButtons);
    showKeyButtons(tabs_->currentIndex());

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(profileRow);
    layout->addWidget(tabs_, 1);
    layout->addLayout(bottomRow);
    resize(640, 400);

    setSettings(settings);
}

QWidget* SetupDialog::createGeneralPage()
{
    auto* page = new QWidget;

    // ---- Version Information ----
    auto* versionBox = new QGroupBox(tr("Version Information"));
    auto* version = new QTextBrowser;
    version->setObjectName("reVersion");
    version->setOpenExternalLinks(false);
    version->setHtml(versionInformation());
    auto* versionLayout = new QVBoxLayout(versionBox);
    versionLayout->addWidget(version);

    // ---- Options ----
    auto* optionsBox = new QGroupBox(tr("Options"));
    auto* crtcLabel = new QLabel(tr("CRTC &Type:"));
    crtcType_ = new QComboBox;
    crtcType_->setObjectName("cbCRTCType");
    crtcType_->addItems({tr("0 - HD6845S/UM6845"), tr("1 - UM6845R"), tr("2 - MC6845"), tr("3 - CPC+ ASIC"),
                         tr("4 - Pre ASIC")});
    crtcLabel->setBuddy(crtcType_);
    auto* crtcRow = new QHBoxLayout;
    crtcRow->addWidget(crtcLabel);
    crtcRow->addWidget(crtcType_, 1);

    enablePlus_ = new QCheckBox(tr("Enable Plus Features"));
    enablePlus_->setObjectName("ckEnablePlus");
    enablePlus_->setToolTip(tr("Needs a cartridge, on the Memory page"));
    plusPpi_ = new QCheckBox(tr("Plus PPI Emulation"));
    plusPpi_->setObjectName("ckPlusPPI");
    auto* plusPpi = plusPpi_;
    fourDrives_ = new QCheckBox(tr("Enable Four Drives (Non-Standard)"));
    fourDrives_->setObjectName("ckFourDrives");
    fourDrives_->setToolTip(tr("Drives C: and D:, for CP/M Plus and the few programs that know of them"));
    auto* fourDrives = fourDrives_;
    fastDisc_ = new QCheckBox(tr("&Fast Disc Emulation"));
    fastDisc_->setObjectName("ckFastDisc");
    flyback_ = new QCheckBox(tr("Save Screenshot on Frame Flyback"));
    flyback_->setObjectName("ckFlyback");
    auto* flyback = flyback_;
    // TuxAPE never looks for updates by itself.
    auto* disableUpdate = notYet(new QCheckBox(tr("Disable Automatic Update")));
    disableUpdate->setObjectName("ckDisableUpdate");
    disableUpdate->setChecked(true);
    auto* update = notYet(new QPushButton(tr("Check for updates now")));
    update->setObjectName("bUpdate");
    // TuxAPE's own: its picture as it starts, for those who want it.
    welcome_ = new QCheckBox(tr("Show the welcome picture at start-up"));
    welcome_->setObjectName("ckWelcome");
    // TuxAPE's own, under Wayland only: windows back where they were.
    throughX11_ = new QCheckBox(tr("Put the windows back where they were (through XWayland, from the next start)"));
    throughX11_->setObjectName("ckThroughX11");
    throughX11_->setToolTip(tr("Under Wayland, the system chooses where windows go. Started through XWayland, TuxAPE "
                               "opens its windows again on the screens and at the places they had"));

    auto* optionsLayout = new QVBoxLayout(optionsBox);
    optionsLayout->setSpacing(3);
    optionsLayout->addLayout(crtcRow);
    for (QWidget* widget : {static_cast<QWidget*>(enablePlus_), static_cast<QWidget*>(plusPpi),
                            static_cast<QWidget*>(fourDrives), static_cast<QWidget*>(fastDisc_),
                            static_cast<QWidget*>(flyback), static_cast<QWidget*>(disableUpdate),
                            static_cast<QWidget*>(welcome_), static_cast<QWidget*>(throughX11_)})
        optionsLayout->addWidget(widget);
    throughX11_->setHidden(!Settings::kWindowsThroughX11Offered || !Settings::windowsThroughX11Possible());
    optionsLayout->addWidget(update, 0, Qt::AlignLeft);

    // ---- Timing ----
    auto* timingBox = new QGroupBox(tr("Timing"));
    speed_ = new SpeedSlider(Qt::Horizontal);
    speed_->setObjectName("slSpeed");
    speed_->setRange(5, 1000);
    speed_->setPageStep(50);
    // Where the pointer has put it is not yet the value: it can be moved.
    connect(speed_, &QSlider::actionTriggered, this, [this](int action) {
        if (action == QAbstractSlider::SliderMove && std::abs(speed_->sliderPosition() - 100) <= kSpeedSnap)
            speed_->setSliderPosition(100);
    });
    speedLabel_ = new QLabel;
    speedLabel_->setObjectName("lbSpeed");
    speedLabel_->setMinimumWidth(fontMetrics().horizontalAdvance("1000%"));
    speedLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* speedRow = new QHBoxLayout;
    speedRow->addWidget(speed_, 1);
    speedRow->addWidget(speedLabel_);

    displayEvery_ = new QCheckBox(tr("&Display Every"));
    displayEvery_->setObjectName("ckUseRate");
    displayEveryFrames_ = new QSpinBox;
    displayEveryFrames_->setObjectName("edRate");
    displayEveryFrames_->setRange(1, 50);
    auto* everyRow = new QHBoxLayout;
    everyRow->addWidget(displayEvery_);
    everyRow->addWidget(displayEveryFrames_);
    everyRow->addWidget(new QLabel(tr("frame(s)")));
    everyRow->addStretch(1);

    turbo_ = new QCheckBox(tr("Turbo Mode"));
    turbo_->setObjectName("ckTurbo");
    turbo_->setToolTip(tr("Every instruction takes a microsecond: faster, and unlike a real CPC"));
    auto* turbo = turbo_;

    auto* timingLayout = new QVBoxLayout(timingBox);
    timingLayout->setSpacing(3);
    timingLayout->addLayout(speedRow);
    timingLayout->addLayout(everyRow);
    timingLayout->addWidget(turbo);

    connect(speed_, &QSlider::valueChanged, this, &SetupDialog::updateTiming);
    connect(displayEvery_, &QCheckBox::toggled, this, &SetupDialog::updateTiming);
    updateTiming();

    auto* right = new QVBoxLayout;
    right->addWidget(optionsBox);
    right->addWidget(timingBox);
    right->addStretch(1);

    auto* layout = new QHBoxLayout(page);
    layout->addWidget(versionBox, 1);
    layout->addLayout(right);
    return page;
}

QWidget* SetupDialog::createDisplayPage()
{
    auto* page = new QWidget;

    // ---- The monitor and a piece of its picture ----
    const char* const monitorNames[3] = {"rbColour", "rbGreen", "rbGreyscale"};
    const QString monitorTexts[3] = {tr("Colour"), tr("Green"), tr("Greyscale")};
    auto* monitorRow = new QHBoxLayout;
    for (int i = 0; i < 3; ++i) {
        monitor_[i] = new QRadioButton(monitorTexts[i]);
        monitor_[i]->setObjectName(monitorNames[i]);
        connect(monitor_[i], &QRadioButton::toggled, this, &SetupDialog::updatePreview);
        monitorRow->addWidget(monitor_[i]);
    }
    monitorRow->addStretch(1);
    preview_ = new QLabel;
    preview_->setObjectName("iScreen");
    preview_->setFixedSize(300, 216);
    preview_->setFrameShape(QFrame::Panel);
    preview_->setFrameShadow(QFrame::Sunken);
    preview_->setStyleSheet("background-color: black;");
    // ---- TuxAPE's own: the keys being pressed, on the picture ----
    auto* keysBox = new QGroupBox(tr("Keys on Screen"));
    keysBox->setObjectName("gbKeysOnScreen");
    keysOnScreen_ = new QCheckBox(tr("Show the CPC Keys Pressed"));
    keysOnScreen_->setObjectName("ckKeysOnScreen");
    keysOnScreen_->setToolTip(tr("The keys of the CPC being pressed, as its own keyboard has them printed, shown "
                                 "on the picture until a moment after they are let go: for a stream or a video "
                                 "of what is typed. Eight at most."));
    keysCorner_ = new QComboBox;
    keysCorner_->setObjectName("cbKeysCorner");
    keysCorner_->addItems({tr("Top Left"), tr("Top Right"), tr("Bottom Left"), tr("Bottom Right")});
    keysSize_[0] = new QRadioButton(tr("Small"));
    keysSize_[0]->setObjectName("rbKeysSmall");
    keysSize_[1] = new QRadioButton(tr("Large"));
    keysSize_[1]->setObjectName("rbKeysLarge");
    auto* cornerLabel = new QLabel(tr("Corner:"));
    cornerLabel->setBuddy(keysCorner_);
    auto* keysGrid = new QGridLayout(keysBox);
    keysGrid->setVerticalSpacing(2);
    keysGrid->addWidget(keysOnScreen_, 0, 0, 1, 4);
    keysGrid->addWidget(cornerLabel, 1, 0);
    keysGrid->addWidget(keysCorner_, 1, 1);
    keysGrid->addWidget(keysSize_[0], 1, 2);
    keysGrid->addWidget(keysSize_[1], 1, 3);
    keysGrid->setColumnStretch(4, 1);
    const auto keysEnabled = [this, cornerLabel](bool on) {
        for (QWidget* widget : {static_cast<QWidget*>(cornerLabel), static_cast<QWidget*>(keysCorner_),
                                static_cast<QWidget*>(keysSize_[0]), static_cast<QWidget*>(keysSize_[1])})
            widget->setEnabled(on);
    };
    connect(keysOnScreen_, &QCheckBox::toggled, this, keysEnabled);
    keysEnabled(false);

    auto* left = new QVBoxLayout;
    left->addLayout(monitorRow);
    left->addWidget(preview_);
    left->addWidget(keysBox);
    left->addStretch(1);

    // ---- V Hold ----
    auto* holdBox = new QGroupBox(tr("V Hold"));
    holdBox->setObjectName("gbVHold");
    verticalHold_ = new QSlider(Qt::Vertical);
    verticalHold_->setObjectName("slVSync");
    verticalHold_->setRange(-32, 32);
    verticalHoldLabel_ = new QLabel;
    verticalHoldLabel_->setObjectName("lVSync");
    verticalHoldLabel_->setAlignment(Qt::AlignHCenter);
    connect(verticalHold_, &QSlider::valueChanged, this,
            [this](int value) { verticalHoldLabel_->setText(QString::number(value)); });
    auto* holdLayout = new QVBoxLayout(holdBox);
    holdLayout->addWidget(verticalHold_, 1, Qt::AlignHCenter);
    holdLayout->addWidget(verticalHoldLabel_);

    // ---- What the window shows, for the window and for full screen ----
    const QString optionTexts[6] = {tr("Half Size Display"), tr("Render both lines"), tr("Hide Mouse Pointer"),
                                    tr("Hide Control Panel"), tr("Hide Menus"),       tr("No Right-Click Menu")};
    const char* const optionNames[6] = {"ckHalfSize", "ckRenderBoth", "ckHideMouse",
                                        "ckHidePanel", "ckHideMenus", "ckNoRightClick"};
    QGroupBox* optionBoxes[2] = {new QGroupBox(tr("Windowed")), new QGroupBox(tr("Full Screen"))};
    optionBoxes[0]->setObjectName("gbWindowed");
    optionBoxes[1]->setObjectName("gbFullScreen");
    for (int mode = 0; mode < 2; ++mode) {
        auto* layout = new QVBoxLayout(optionBoxes[mode]);
        layout->setSpacing(2);
        for (int i = 0; i < 6; ++i) {
            windowOptions_[mode][i] = new QCheckBox(optionTexts[i]);
            windowOptions_[mode][i]->setObjectName(QString::fromLatin1(optionNames[i]) + (mode ? "FS" : ""));
            layout->addWidget(windowOptions_[mode][i]);
        }
        if (mode == 0) {
            // Stretching is the window system's business here.
            auto* stretch = notYet(new QCheckBox(tr("DirectX Stretch")));
            stretch->setObjectName("ckDXStretch");
            layout->addWidget(stretch);
        }
        layout->addStretch(1);
    }

    // ---- Shared ----
    auto* sharedBox = new QGroupBox(tr("Shared"));
    pal_ = new QCheckBox(tr("PAL Emulation"));
    pal_->setObjectName("ckPAL");
    // TuxAPE's own.
    crtShader_ = new QCheckBox(tr("CTM644 Monitor Shader"));
    crtShader_->setObjectName("ckCrtShader");
    crtShader_->setToolTip(tr("The picture as an Amstrad CTM644 shows it: scan lines, the tube's mask, the glow of bright "
                              "areas and the curve of the glass. Needs a graphics card; best in full screen."));
    linearPalette_ = new QCheckBox(tr("Linear Palette"));
    linearPalette_->setObjectName("ckLinearPalette");
    connect(linearPalette_, &QCheckBox::toggled, this, &SetupDialog::updatePreview);
    driveLed_ = new QCheckBox(tr("On-Screen Drive LED"));
    driveLed_->setObjectName("ckDriveLED");
    showTrack_ = new QCheckBox(tr("Show Drive Cylinders"));
    showTrack_->setObjectName("ckShowTrack");
    auto* sharedLayout = new QVBoxLayout(sharedBox);
    sharedLayout->setSpacing(2);
    for (QCheckBox* box : {pal_, linearPalette_, driveLed_, showTrack_})
        sharedLayout->addWidget(box);

    // ---- The CTM644 shader: its box, and sliders to set it by hand, each
    // a percentage of TuxAPE's own setting ----
    auto* shaderBox = new QGroupBox(tr("CTM644 Monitor Shader"));
    shaderBox->setObjectName("gbCrtShader");
    // The green monitor has the GT65's shader, with the same settings.
    connect(monitor_[1], &QRadioButton::toggled, this, [this, shaderBox](bool green) {
        shaderBox->setTitle(green ? tr("GT65 Monitor Shader") : tr("CTM644 Monitor Shader"));
        crtShader_->setToolTip(
            green ? tr("The picture as an Amstrad GT65 green monitor shows it: fine scan lines, the glow of bright areas, "
                       "the green of its phosphor and the little it keeps of each picture, and the curve of the glass. "
                       "Needs a graphics card; best in full screen.")
                  : tr("The picture as an Amstrad CTM644 shows it: scan lines, the tube's mask, the glow of bright "
                       "areas and the curve of the glass. Needs a graphics card; best in full screen."));
    });
    auto* shaderGrid = new QGridLayout(shaderBox);
    shaderGrid->setVerticalSpacing(2);
    crtShader_->setText(tr("Enabled"));
    auto* defaults = new QPushButton(tr("Defaults"));
    defaults->setObjectName("bCrtDefaults");
    defaults->setAutoDefault(false);
    defaults->setToolTip(tr("Puts the six sliders back to TuxAPE's own setting"));
    shaderGrid->addWidget(crtShader_, 0, 0, 1, 3);
    shaderGrid->addWidget(defaults, 0, 4, 1, 2, Qt::AlignRight);
    const struct {
        const char* name;
        QString text;
        QString tip;
    } kSliders[6] = {{"slCrtCurvature", tr("Curvature:"), tr("The curve of the glass")},
                     {"slCrtScanLines", tr("Scan lines:"), tr("How much the scan lines show")},
                     {"slCrtMask", tr("Mask:"), tr("How dark the tube's mask is")},
                     {"slCrtGlow", tr("Glow:"), tr("The light bright areas throw around them")},
                     {"slCrtBlur", tr("Blur:"), tr("How far a pixel runs into its neighbours")},
                     {"slCrtFringe", tr("Colour fringes:"), tr("How far off the blue gun lands")}};
    const auto announce = [this] { emit shaderChanged(crtShader_->isChecked(), chosenLook()); };
    for (int i = 0; i < 6; ++i) {
        auto* slider = new QSlider(Qt::Horizontal);
        slider->setObjectName(kSliders[i].name);
        slider->setRange(0, CrtLook::kMost);
        slider->setPageStep(10);
        slider->setValue(100);
        slider->setToolTip(kSliders[i].tip);
        auto* value = new QLabel("100 %");
        value->setObjectName(QString("l") + (kSliders[i].name + 2));
        value->setMinimumWidth(fontMetrics().horizontalAdvance("200 %"));
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        connect(slider, &QSlider::valueChanged, this, [value, announce](int percent) {
            value->setText(QString("%1 %").arg(percent));
            announce();
        });
        // Two columns of three.
        const int row = 1 + i % 3, column = i / 3 * 3;
        shaderGrid->addWidget(new QLabel(kSliders[i].text), row, column);
        shaderGrid->addWidget(slider, row, column + 1);
        shaderGrid->addWidget(value, row, column + 2);
        crtSliders_[i] = slider;
    }
    displaySync_ = new QCheckBox(tr("In step with a 50 Hz screen"));
    displaySync_->setObjectName("ckDisplaySync");
    displaySync_->setToolTip(tr("On a screen set to 50 Hz (or 100 Hz) the machine runs one frame to each picture the screen "
                                "shows: what scrolls is as smooth as on a CTM644. On any other screen this does nothing."));
    shaderGrid->addWidget(displaySync_, 4, 0, 1, 3);
    crtQuality_ = new QComboBox;
    crtQuality_->setObjectName("cbCrtQuality");
    crtQuality_->addItems({tr("Automatic"), tr("High"), tr("Light")});
    crtQuality_->setToolTip(tr("Light is for a graphics card that cannot keep up, a Raspberry Pi's for one: the picture is "
                               "a little less sharp. Automatic chooses by measuring the card."));
    auto* qualityLabel = new QLabel(tr("Quality:"));
    qualityLabel->setBuddy(crtQuality_);
    shaderGrid->addWidget(qualityLabel, 4, 3);
    shaderGrid->addWidget(crtQuality_, 4, 4, 1, 2);
    connect(crtQuality_, &QComboBox::currentIndexChanged, this, announce);
    // Without the shader, the picture can show what the tube draws under
    // the monitor's case too.
    wholeRaster_ = new QCheckBox(tr("Without it: the whole picture the tube draws, what the monitor's case hides too"));
    wholeRaster_->setObjectName("ckWholeRaster");
    wholeRaster_->setToolTip(tr("The 64 microseconds of each line and its 312 lines, borders and sync included, "
                                "around the part WinAPE shows"));
    shaderGrid->addWidget(wholeRaster_, 5, 0, 1, 6);
    connect(wholeRaster_, &QCheckBox::toggled, this, announce);
    const auto wholeAvailable = [this] { wholeRaster_->setEnabled(!crtShader_->isChecked()); };
    connect(crtShader_, &QCheckBox::toggled, this, wholeAvailable);
    shaderGrid->setColumnStretch(1, 1);
    shaderGrid->setColumnStretch(4, 1);
    connect(crtShader_, &QCheckBox::toggled, this, announce);
    connect(defaults, &QPushButton::clicked, this, [this] {
        // The six sliders alone: the quality is the graphics card's affair.
        CrtLook look;
        look.quality = chosenLook().quality;
        setLook(look);
    });

    // ---- Full Screen Colours: always true colour here ----
    auto* coloursBox = new QGroupBox(tr("Full Screen Colours"));
    auto* depth8 = notYet(new QRadioButton(tr("8 Bit (Performance)")));
    depth8->setObjectName("rb8bitFS");
    auto* depth16 = notYet(new QRadioButton(tr("16 Bit (Accuracy)")));
    depth16->setObjectName("rb16bitFS");
    depth16->setChecked(true);
    auto* coloursLayout = new QVBoxLayout(coloursBox);
    coloursLayout->setSpacing(2);
    coloursLayout->addWidget(depth8);
    coloursLayout->addWidget(depth16);

    // ---- Brightness ----
    auto* brightBox = new QGroupBox(tr("Brightness"));
    brightBox->setObjectName("gbBrightness");
    brightness_ = new QSlider(Qt::Horizontal);
    brightness_->setObjectName("slBright");
    brightness_->setRange(-100, 100);
    brightness_->setPageStep(10);
    brightnessLabel_ = new QLabel;
    brightnessLabel_->setObjectName("lBright");
    brightnessLabel_->setMinimumWidth(fontMetrics().horizontalAdvance("-100"));
    brightnessLabel_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    connect(brightness_, &QSlider::valueChanged, this, [this](int value) {
        brightnessLabel_->setText(QString::number(value));
        updatePreview();
    });
    auto* brightLayout = new QHBoxLayout(brightBox);
    brightLayout->addWidget(brightness_, 1);
    brightLayout->addWidget(brightnessLabel_);

    auto* grid = new QGridLayout;
    grid->addWidget(holdBox, 0, 0, 2, 1);
    grid->addWidget(optionBoxes[0], 0, 1);
    grid->addWidget(optionBoxes[1], 0, 2);
    grid->addWidget(sharedBox, 1, 1);
    grid->addWidget(coloursBox, 1, 2);
    grid->addWidget(brightBox, 2, 0, 1, 3);
    grid->addWidget(shaderBox, 3, 0, 1, 3);

    auto* layout = new QHBoxLayout(page);
    layout->addLayout(left);
    layout->addLayout(grid, 1);
    return page;
}

CrtLook SetupDialog::chosenLook() const
{
    CrtLook look;
    int* const figures[6] = {&look.curvature, &look.scanLines, &look.mask, &look.glow, &look.blur, &look.fringe};
    for (int i = 0; i < 6; ++i)
        *figures[i] = crtSliders_[i]->value();
    look.quality = static_cast<CrtLook::Quality>(crtQuality_->currentIndex());
    return look;
}

void SetupDialog::setLook(const CrtLook& look)
{
    const int figures[6] = {look.curvature, look.scanLines, look.mask, look.glow, look.blur, look.fringe};
    for (int i = 0; i < 6; ++i)
        crtSliders_[i]->setValue(figures[i]);
    crtQuality_->setCurrentIndex(static_cast<int>(look.quality));
}

int SetupDialog::chosenMonitor() const
{
    return monitor_[1]->isChecked() ? 1 : monitor_[2]->isChecked() ? 2 : 0;
}

void SetupDialog::setPreview(const QImage& frame)
{
    previewFrame_ = frame.convertToFormat(QImage::Format_RGB32);
    updatePreview();
}

// A piece of the picture, twice as large, as the monitor chosen on the page
// would show it: each colour of the picture is taken back to the hardware
// colour it stands for, then to that colour on the new monitor.
void SetupDialog::updatePreview()
{
    if (!preview_ || previewFrame_.isNull() || !brightness_ || !linearPalette_)
        return;
    using tuxape::GateArray;
    using tuxape::MonitorKind;
    QRgb from[32], to[32];
    for (int colour = 0; colour < 32; ++colour) {
        from[colour] = GateArray::monitorColour(colour, static_cast<MonitorKind>(opened_.monitorType),
                                                opened_.linearPalette, opened_.brightness);
        to[colour] = GateArray::monitorColour(colour, static_cast<MonitorKind>(chosenMonitor()),
                                              linearPalette_->isChecked(), brightness_->value());
    }
    // Where the firmware's text begins.
    const QRect piece = QRect(64, 36, 150, 108).intersected(previewFrame_.rect());
    QImage shown = previewFrame_.copy(piece);
    QRgb last = 0, lastTo = 0xFF000000;
    for (int y = 0; y < shown.height(); ++y) {
        auto* line = reinterpret_cast<QRgb*>(shown.scanLine(y));
        for (int x = 0; x < shown.width(); ++x) {
            const QRgb pixel = line[x] | 0xFF000000;
            if (pixel != last) {
                last = pixel;
                lastTo = pixel;  // a colour that is none of the monitor's (the black of a sync) stays
                for (int colour = 0; colour < 32; ++colour)
                    if (from[colour] == pixel) {
                        lastTo = to[colour];
                        break;
                    }
            }
            line[x] = lastTo;
        }
    }
    preview_->setPixmap(QPixmap::fromImage(shown.scaled(preview_->size())));
}

QWidget* SetupDialog::createSoundPage()
{
    auto* page = new QWidget;

    // A row of radio buttons in a box of their own.
    auto radioBox = [this](const QString& title, std::initializer_list<std::pair<const char*, QString>> buttons,
                           QRadioButton** into, bool sideBySide) {
        auto* box = new QGroupBox(title);
        QBoxLayout* layout = sideBySide ? static_cast<QBoxLayout*>(new QHBoxLayout(box))
                                        : static_cast<QBoxLayout*>(new QVBoxLayout(box));
        layout->setSpacing(3);
        for (const auto& [name, text] : buttons) {
            auto* button = new QRadioButton(text);
            button->setObjectName(name);
            layout->addWidget(button);
            *into++ = button;
        }
        return box;
    };

    auto* outputBox = radioBox(tr("Sound Output"),
                               {{"rbNone", tr("None")}, {"rbSpeaker", tr("PC Speaker")}, {"rbDirectSound", tr("DirectSound")}},
                               soundOutput_, true);
    notYet(soundOutput_[1]);  // no PC speaker to beep with
    soundOutput_[2]->setToolTip(tr("The sound device of this computer"));
    for (QRadioButton* button : soundOutput_)
        connect(button, &QRadioButton::toggled, this, &SetupDialog::updateSoundOptions);
    auto* rateBox = radioBox(tr("Sample Rate"), {{"rb22", tr("22 kHz")}, {"rb44", tr("44 kHz")}}, soundRate_, false);
    auto* bitsBox = radioBox(tr("Bits Per Sample"), {{"rb8bit", tr("8 bit")}, {"rb16bit", tr("16 bit")}}, soundBits_, false);
    auto* channelsBox =
        radioBox(tr("Sample Channels"), {{"rbMono", tr("Mono")}, {"rbStereo", tr("Stereo")}}, soundChannels_, false);
    auto* optionsRow = new QHBoxLayout;
    optionsRow->addWidget(rateBox);
    optionsRow->addWidget(bitsBox);
    optionsRow->addWidget(channelsBox);

    // ---- Sound Buffer Synchronisation ----
    auto* syncBox = new QGroupBox(tr("Sound Buffer Synchronisation"));
    auto* advice = new QLabel(tr("Change this setting if you experience sound timing problems, if the sound seems "
                                 "to lag behind the display, repeats unneccesarily, seems broken or jittery."));
    advice->setWordWrap(true);
    soundBufferSync_ = new QSlider(Qt::Horizontal);
    soundBufferSync_->setObjectName("slBufferSync");
    soundBufferSync_->setRange(0, 20);
    soundBufferSyncLabel_ = new QLabel;
    soundBufferSyncLabel_->setObjectName("lBufferSync");
    soundBufferSyncLabel_->setAlignment(Qt::AlignHCenter);
    connect(soundBufferSync_, &QSlider::valueChanged, this, [this](int value) {
        soundBufferSyncLabel_->setText(QStringLiteral("%1.%2").arg(value / 10).arg(value % 10));
    });
    auto* syncLayout = new QVBoxLayout(syncBox);
    syncLayout->addWidget(advice);
    syncLayout->addWidget(soundBufferSync_);
    syncLayout->addWidget(soundBufferSyncLabel_);

    // ---- Other Sounds ----
    auto* otherBox = new QGroupBox(tr("Other Sounds"));
    discSounds_ = new QCheckBox(tr("Disc Drive Sounds"));
    discSounds_->setObjectName("ckDiscSound");
    discSounds_->setToolTip(tr("A real CPC 6128's 3\" drive, recorded: its motor starting, turning and stopping, "
                               "the head's steps and seeks"));
    auto* discSounds = discSounds_;
    tapeSounds_ = new QCheckBox(tr("Tape Loading Sounds"));
    tapeSounds_->setObjectName("ckTapeSound");
    printerSounds_ = new QCheckBox(tr("Printer Sounds"));
    printerSounds_->setObjectName("ckPrinterSound");
    printerSounds_->setToolTip(tr("The DMP2000's needles, carriage, paper and beeper, heard beside the machine"));
    keyboardSounds_ = new QCheckBox(tr("Keyboard Sounds"));
    keyboardSounds_->setObjectName("ckKeyboardSound");
    keyboardSounds_->setToolTip(tr("The CPC's keys heard as they are typed on: plungers on a membrane in a hollow case, "
                                   "in a small office"));
    amDrum_ = new QCheckBox(tr("AmDrum"));
    amDrum_->setObjectName("ckAmDrum");
    amDrum_->setToolTip(tr("A sound converter on ports #FF00 to #FFFF"));
    auto* amDrum = amDrum_;
    auto* otherLayout = new QHBoxLayout(otherBox);
    otherLayout->addWidget(discSounds);
    otherLayout->addWidget(tapeSounds_);
    otherLayout->addWidget(printerSounds_);
    otherLayout->addWidget(keyboardSounds_);
    otherLayout->addWidget(amDrum);

    // ---- Volume ----
    auto* volumeBox = new QGroupBox(tr("Volume"));
    soundVolume_ = new QSlider(Qt::Vertical);
    soundVolume_->setObjectName("slVolume");
    soundVolume_->setRange(0, 15);
    soundVolume_->setPageStep(1);
    soundVolumeLabel_ = new QLabel;
    soundVolumeLabel_->setObjectName("lVolume");
    soundVolumeLabel_->setMinimumWidth(fontMetrics().horizontalAdvance("15"));
    connect(soundVolume_, &QSlider::valueChanged, this,
            [this](int value) { soundVolumeLabel_->setText(QString::number(value)); });
    // TuxAPE's own: the drives', printer's and keyboard's noises have a
    // volume of their own beside the CPC's.
    noiseVolume_ = new QSlider(Qt::Vertical);
    noiseVolume_->setObjectName("slNoiseVolume");
    noiseVolume_->setRange(0, 15);
    noiseVolume_->setPageStep(1);
    noiseVolume_->setToolTip(tr("The noises of the disc drives, the printer and the keyboard, beside the CPC's sound"));
    noiseVolumeLabel_ = new QLabel;
    noiseVolumeLabel_->setObjectName("lNoiseVolume");
    noiseVolumeLabel_->setMinimumWidth(fontMetrics().horizontalAdvance("15"));
    connect(noiseVolume_, &QSlider::valueChanged, this,
            [this](int value) { noiseVolumeLabel_->setText(QString::number(value)); });
    auto* volumeLayout = new QGridLayout(volumeBox);
    volumeLayout->addWidget(new QLabel(tr("CPC")), 0, 0, 1, 2, Qt::AlignHCenter);
    volumeLayout->addWidget(new QLabel(tr("Noises")), 0, 2, 1, 2, Qt::AlignHCenter);
    volumeLayout->addWidget(soundVolume_, 1, 0);
    volumeLayout->addWidget(soundVolumeLabel_, 1, 1);
    volumeLayout->addWidget(noiseVolume_, 1, 2);
    volumeLayout->addWidget(noiseVolumeLabel_, 1, 3);
    volumeLayout->setRowStretch(1, 1);

    auto* left = new QVBoxLayout;
    left->addWidget(outputBox);
    left->addLayout(optionsRow);
    left->addWidget(syncBox);
    left->addWidget(otherBox);
    left->addStretch(1);
    auto* layout = new QHBoxLayout(page);
    layout->addLayout(left, 1);
    layout->addWidget(volumeBox);
    return page;
}

// The sound card's options mean nothing without the sound card.
void SetupDialog::updateSoundOptions()
{
    const bool on = soundOutput_[2]->isChecked();
    for (QRadioButton* button : soundRate_)
        button->setEnabled(on);
    for (QRadioButton* button : soundBits_)
        button->setEnabled(on);
    for (QRadioButton* button : soundChannels_)
        button->setEnabled(on);
    soundVolume_->setEnabled(on);
    noiseVolume_->setEnabled(on);
    soundBufferSync_->setEnabled(on);
}

QWidget* SetupDialog::createInputPage()
{
    auto* page = new QWidget;

    // ---- Which keyboard: the machine's, in its firmware's language ----
    keyboardModel_ = new QLabel;
    keyboardModel_->setObjectName("lKeyboardModel");
    QFont bold = keyboardModel_->font();
    bold.setBold(true);
    keyboardModel_->setFont(bold);
    keyboardLanguage_ = new QComboBox;
    keyboardLanguage_->setObjectName("cbKeyboardLanguage");
    keyboardLanguage_->setToolTip(tr("A CPC's keyboard is in the language of its firmware: choosing a language here "
                                     "puts its firmware on the Memory page. Those of the ROM folders are offered."));
    connect(keyboardLanguage_, &QComboBox::activated, this, &SetupDialog::chooseKeyboardLanguage);
    auto* languageLabel = new QLabel(tr("&Language:"));
    languageLabel->setBuddy(keyboardLanguage_);
    keyboardFirmware_ = new QLabel;
    keyboardFirmware_->setObjectName("lKeyboardFirmware");
    auto* keyboardRow = new QHBoxLayout;
    keyboardRow->addWidget(keyboardModel_);
    keyboardRow->addSpacing(16);
    keyboardRow->addWidget(languageLabel);
    keyboardRow->addWidget(keyboardLanguage_);
    keyboardRow->addSpacing(16);
    keyboardRow->addWidget(keyboardFirmware_);
    keyboardRow->addStretch(1);

    // ---- The CPC's keyboard and joystick, to click on: drawn by
    // drawKeyboard ----
    keyboard_ = new QWidget;
    keyboard_->setObjectName("pKeyboard");
    auto* hint = new QLabel(tr("Click a key of the CPC to see, and change, the keys of this computer that press it."));
    hint->setObjectName("lKeyboardHint");
    hint->setWordWrap(true);

    // ---- The PC keys of the CPC key clicked ----
    QGroupBox* boxes[2] = {new QGroupBox(tr("With Num Lock Off")), new QGroupBox(tr("With Num Lock On"))};
    const char* const comboNames[2][3] = {{"cbKey1", "cbKey2", "cbKey3"}, {"cbKeyNL1", "cbKeyNL2", "cbKeyNL3"}};
    for (int state = 0; state < 2; ++state) {
        auto* grid = new QGridLayout(boxes[state]);
        grid->setVerticalSpacing(3);
        for (int alternative = 0; alternative < 3; ++alternative) {
            auto* combo = new QComboBox;
            combo->setObjectName(comboNames[state][alternative]);
            combo->addItem(QString(), 0);
            for (const uint8_t pcKey : tuxape::namedPcKeys())
                combo->addItem(QString::fromLatin1(tuxape::pcKeyName(pcKey)), pcKey);
            combo->setEnabled(false);
            connect(combo, &QComboBox::activated, this, [this, state, alternative, combo](int index) {
                if (selectedKey_ >= 0)
                    keyMap_.setPcKey(state != 0, static_cast<tuxape::CpcKey>(selectedKey_), alternative,
                                     static_cast<uint8_t>(combo->itemData(index).toInt()));
            });
            keyCombos_[state][alternative] = combo;
            grid->addWidget(new QLabel(tr("Key %1:").arg(alternative + 1)), alternative, 0);
            grid->addWidget(combo, alternative, 1);
        }
        grid->setColumnStretch(1, 1);
    }
    auto* bindings = new QHBoxLayout;
    bindings->addWidget(boxes[1]);  // WinAPE has "Num Lock On" on the left
    bindings->addWidget(boxes[0]);

    joystick_ = new QCheckBox(tr("Enable Joystick"));
    joystick_->setObjectName("ckJoystick");
    joystick_->setToolTip(tr("A joystick or game pad plugged into this computer is the CPC's joystick"));
    amxMouse_ = new QCheckBox(tr("Enable AMX Mouse"));
    amxMouse_->setObjectName("ckAMXMouse");
    amxMouse_->setToolTip(tr("This computer's mouse, over the picture, is an AMX mouse on the CPC's joystick port"));
    auto* mouse = amxMouse_;
    auto* checks = new QHBoxLayout;
    checks->addWidget(joystick_);
    checks->addSpacing(20);
    checks->addWidget(mouse);
    checks->addStretch(1);

    auto* layout = new QVBoxLayout(page);
    layout->addLayout(keyboardRow);
    layout->addWidget(keyboard_, 0, Qt::AlignHCenter);
    layout->addWidget(hint);
    layout->addLayout(bindings);
    layout->addLayout(checks);
    layout->addStretch(1);
    return page;
}

namespace {

std::string lowered(std::string text)
{
    for (char& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

// A firmware of the ROM folders: its name as the Memory page has it, the
// language of its key tables, and whether its BASIC comes after it in the
// same file (32K).
struct Firmware {
    QString name;
    tuxape::KeyboardLanguage language;
    bool withBasic = false;
};

// The key tables of a file: a ROM, or a Plus cartridge's first page.
std::optional<tuxape::KeyTables> fileKeyTables(const std::filesystem::path& file, bool* withBasic = nullptr)
{
    if (lowered(file.extension().string()) == ".cpr") {
        const auto image = tuxape::readFile(file);
        const auto cartridge = image ? tuxape::Cartridge::parseCpr(*image) : std::nullopt;
        if (!cartridge || cartridge->pages() == 0)
            return std::nullopt;
        return tuxape::findKeyTables(std::span<const uint8_t>(cartridge->data).first(tuxape::Cartridge::kPageSize));
    }
    const auto rom = tuxape::readRom(file);
    if (!rom)
        return std::nullopt;
    if (withBasic)
        *withBasic = rom->size() >= 2 * tuxape::Cartridge::kPageSize;
    return tuxape::findKeyTables(*rom);
}

// The firmware named on the Memory page (a ROM, or the cartridge).
std::filesystem::path firmwareFile(const QString& name, bool cartridge)
{
    std::filesystem::path file = tuxape::findRom(name.toStdString(), tuxape::defaultRomDir());
    if (file.empty() && cartridge && !name.isEmpty())
        file = tuxape::findRom((name + ".cpr").toStdString(), tuxape::defaultRomDir());
    return file;
}

// The firmwares of the ROM folders for a model, the first found of each
// language: the 6128's are the OS6128 files, the Plus's the cartridges
// with "plus" in their names.
std::vector<Firmware> firmwaresFor(tuxape::CpcModel model)
{
    const bool plus = model == tuxape::CpcModel::Plus464 || model == tuxape::CpcModel::Plus6128;
    const char* const number = model == tuxape::CpcModel::Cpc464 ? "464" : model == tuxape::CpcModel::Cpc664 ? "664" : "6128";
    std::vector<std::filesystem::path> files;
    std::error_code ignored;
    for (const std::filesystem::path& folder : {tuxape::defaultRomDir(), tuxape::userRomDir()})
        for (const auto& entry : std::filesystem::recursive_directory_iterator(folder, ignored)) {
            const std::string stem = lowered(entry.path().stem().string());
            const std::string extension = lowered(entry.path().extension().string());
            if (!entry.is_regular_file(ignored))
                continue;
            if (plus ? extension == ".cpr" && stem.find("plus") != std::string::npos
                     : extension == ".rom" && stem.rfind("os", 0) == 0 && stem.find(number) != std::string::npos)
                files.push_back(entry.path());
        }
    // The stock one first: its name is the shortest of those alike.
    std::stable_sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return lowered(a.stem().string()) < lowered(b.stem().string());
    });
    std::vector<Firmware> found;
    for (const std::filesystem::path& file : files) {
        bool withBasic = false;
        const auto tables = fileKeyTables(file, &withBasic);
        if (!tables)
            continue;
        const tuxape::KeyboardLanguage language = tuxape::keyboardLanguage(*tables);
        if (std::any_of(found.begin(), found.end(), [&](const Firmware& f) { return f.language == language; }))
            continue;
        const QString name = QString::fromStdString(plus ? file.filename().string() : file.stem().string());
        // Found again by that name; otherwise by its path.
        const bool byName = firmwareFile(name, plus) == file;
        found.push_back({byName ? name : QString::fromStdString(file.string()), language, withBasic});
    }
    std::sort(found.begin(), found.end(), [](const Firmware& a, const Firmware& b) { return a.language < b.language; });
    return found;
}

}  // namespace

QString SetupDialog::languageName(tuxape::KeyboardLanguage language)
{
    switch (language) {
    case tuxape::KeyboardLanguage::English: return tr("English (QWERTY)");
    case tuxape::KeyboardLanguage::French: return tr("French (AZERTY)");
    case tuxape::KeyboardLanguage::Spanish: return tr("Spanish (QWERTY with Ñ)");
    case tuxape::KeyboardLanguage::Danish: return tr("Danish (QWERTY with Æ Ø Å)");
    case tuxape::KeyboardLanguage::German: return tr("German (QWERTZ)");
    }
    return {};
}

// The machine set up in this window, as far as its keyboard goes.
tuxape::MachineConfig SetupDialog::keyboardMachine() const
{
    tuxape::MachineConfig machine;
    machine.ram = chosenRam();
    machine.plus = enablePlus_->isChecked();
    machine.cartridgeEnabled = enableCartridge_->isChecked();
    machine.cartridge = cartridge_.toStdString();
    machine.lowerRom = romNames_[0].toStdString();
    return machine;
}

// The Input page's keyboard as the machine set up in this window has it:
// its model's, in its firmware's language; and the languages there are
// firmwares of in the ROM folders.
void SetupDialog::updateKeyboard()
{
    if (!keyboard_)
        return;
    const tuxape::MachineConfig machine = keyboardMachine();
    const tuxape::CpcModel model = tuxape::modelOf(machine);
    const bool plus = machine.isPlus();
    const QString current = plus ? cartridge_ : romNames_[0];
    const auto tables = fileKeyTables(firmwareFile(current, plus));
    const tuxape::KeyboardLanguage language =
        tables ? tuxape::keyboardLanguage(*tables) : tuxape::KeyboardLanguage::English;

    switch (model) {
    case tuxape::CpcModel::Cpc464: keyboardModel_->setText(tr("Keyboard of the CPC 464")); break;
    case tuxape::CpcModel::Cpc664: keyboardModel_->setText(tr("Keyboard of the CPC 664")); break;
    case tuxape::CpcModel::Cpc6128: keyboardModel_->setText(tr("Keyboard of the CPC 6128")); break;
    case tuxape::CpcModel::Plus464:
    case tuxape::CpcModel::Plus6128: keyboardModel_->setText(tr("Keyboard of the Plus (the 6128's)")); break;
    }
    keyboardFirmware_->setText(tables ? tr("Firmware: %1").arg(QFileInfo(current).fileName())
                                      : tr("Firmware not found: the keys as on an English CPC"));

    keyboardLanguage_->clear();
    for (const Firmware& firmware : firmwaresFor(model))
        keyboardLanguage_->addItem(languageName(firmware.language), firmware.name);
    // The firmware in use, if it is none of those.
    int index = keyboardLanguage_->findData(current, Qt::UserRole, Qt::MatchFixedString);
    if (index < 0 && tables)
        index = keyboardLanguage_->findText(languageName(language));
    if (index < 0) {
        keyboardLanguage_->addItem(languageName(language), current);
        index = keyboardLanguage_->count() - 1;
    }
    keyboardLanguage_->setCurrentIndex(index);
    keyboardLanguage_->setEnabled(keyboardLanguage_->count() > 1);

    drawKeyboard(tuxape::keyboardModel(model), tables.value_or(tuxape::englishKeyTables()));
}

// Another language chosen: its firmware on the Memory page, with its BASIC
// when it comes with it, or the model's own BASIC in place of one that came
// with the firmware it replaces.
void SetupDialog::chooseKeyboardLanguage(int index)
{
    const QString name = keyboardLanguage_->itemData(index).toString();
    const tuxape::MachineConfig machine = keyboardMachine();
    const tuxape::CpcModel model = tuxape::modelOf(machine);
    if (machine.isPlus()) {
        if (name.compare(cartridge_, Qt::CaseInsensitive) != 0)
            setCartridge(name);
    } else if (name.compare(romNames_[0], Qt::CaseInsensitive) != 0) {
        const std::vector<Firmware> firmwares = firmwaresFor(model);
        const auto withBasic = [&](const QString& rom) {
            return std::any_of(firmwares.begin(), firmwares.end(), [&](const Firmware& f) {
                return f.withBasic && f.name.compare(rom, Qt::CaseInsensitive) == 0;
            });
        };
        const QString basic = QString::fromStdString(tuxape::stockMachine(model).upperRoms[0]);
        if (withBasic(name))
            setRom(1, name);
        else if (romNames_[1].isEmpty() || withBasic(romNames_[1]))
            setRom(1, basic);
        setRom(0, name);
    }
    updateKeyboard();
}

// The keyboard of a model, with what is printed on its keys in the
// firmware's language, and the joystick beside it.
void SetupDialog::drawKeyboard(tuxape::KeyboardModel model, const tuxape::KeyTables& tables)
{
    using tuxape::CpcKey;
    using tuxape::KeyboardModel;
    // The same keyboard stays as it is, its key clicked with it.
    if (keyboardDrawn_ && keyboardDrawn_->first == model && keyboardDrawn_->second == tables)
        return;
    keyboardDrawn_.emplace(model, tables);
    qDeleteAll(keyboard_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly));
    keyButtons_.clear();

    constexpr int kUnit = 28;  // width of an ordinary key
    constexpr int kRow = 26;   // height of a row of keys
    QFont keyFont = font();
    keyFont.setPointSizeF(keyFont.pointSizeF() * 0.72);
    // A narrow key for a long word.
    QFont narrow = keyFont;
    narrow.setPointSizeF(keyFont.pointSizeF() * 0.8);
    narrow.setStretch(QFont::Condensed);
    const QFontMetrics metrics(keyFont);
    auto addKey = [&](CpcKey key, double x, double y, double width, double height = 1, const char* name = nullptr) {
        const tuxape::KeyLegend legend = tuxape::keyLegend(tables, static_cast<uint8_t>(key), model);
        QString text;
        if (key == CpcKey::Space)
            text.clear();  // the bar has nothing on it
        else if (key >= CpcKey::JoyUp && key <= CpcKey::JoyRight)
            text = QString::fromUtf8(legend.word).section(' ', 1);  // the arrow
        else if (legend.word)
            text = QString::fromUtf8(legend.word);
        else
            text = QString::fromUcs4(&legend.top, 1);
        if (legend.topAlso)
            text += QString::fromUcs4(&legend.topAlso, 1);
        if (!legend.word && legend.bottom)
            text += '\n' + QString::fromUcs4(&legend.bottom, 1);
        // Two words that do not fit on a line take two, as CAPS LOCK does.
        if (metrics.horizontalAdvance(text) > width * kUnit - 6)
            text.replace(' ', '\n');
        auto* button = new QToolButton(keyboard_);
        button->setText(QString(text).replace('&', QLatin1String("&&")));
        int widest = 0;
        for (const QString& line : text.split('\n'))
            widest = std::max(widest, metrics.horizontalAdvance(line));
        button->setFont(widest > width * kUnit - 6 ? narrow : keyFont);
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setGeometry(qRound(x * kUnit), qRound(y * kRow), qRound(width * kUnit) - 1, qRound(height * kRow) - 1);
        button->setObjectName(name ? QString::fromLatin1(name) : QStringLiteral("k%1").arg(static_cast<int>(key)));
        button->setProperty("cpcKey", static_cast<int>(key));
        connect(button, &QToolButton::clicked, this, [this, key] { selectCpcKey(static_cast<int>(key)); });
        button->show();
        keyButtons_.append(button);
    };
    // A row of keys from the left, each as wide as said.
    auto line = [&](double x, double y, std::initializer_list<std::pair<CpcKey, double>> keys) {
        for (const auto& [key, width] : keys) {
            addKey(key, x, y, width);
            x += width;
        }
    };
    const auto letters = [](std::initializer_list<CpcKey> keys) {
        std::vector<std::pair<CpcKey, double>> out;
        for (const CpcKey key : keys)
            out.emplace_back(key, 1.0);
        return out;
    };
    const auto lineOf = [&](double x, double y, const std::vector<std::pair<CpcKey, double>>& keys) {
        for (const auto& [key, width] : keys) {
            addKey(key, x, y, width);
            x += width;
        }
        return x;
    };
    const auto digits = letters({CpcKey::Num1, CpcKey::Num2, CpcKey::Num3, CpcKey::Num4, CpcKey::Num5, CpcKey::Num6,
                                 CpcKey::Num7, CpcKey::Num8, CpcKey::Num9, CpcKey::Num0, CpcKey::Minus, CpcKey::Caret});
    const auto top = letters({CpcKey::Q, CpcKey::W, CpcKey::E, CpcKey::R, CpcKey::T, CpcKey::Y, CpcKey::U, CpcKey::I,
                              CpcKey::O, CpcKey::P, CpcKey::At, CpcKey::LeftBracket});
    const auto middle = letters({CpcKey::A, CpcKey::S, CpcKey::D, CpcKey::F, CpcKey::G, CpcKey::H, CpcKey::J, CpcKey::K,
                                 CpcKey::L, CpcKey::Colon, CpcKey::Semicolon, CpcKey::RightBracket});
    const auto bottom = letters({CpcKey::Z, CpcKey::X, CpcKey::C, CpcKey::V, CpcKey::B, CpcKey::N, CpcKey::M,
                                 CpcKey::Comma, CpcKey::Period, CpcKey::Slash, CpcKey::Backslash});
    double joystickX = 0, joystickY = 0;
    double rows = 6;
    if (model == KeyboardModel::Cpc6128) {
        // The 6128's, and the Plus's: COPY and CONTROL at the left of the
        // space bar, ENTER at its right, the cursor keys in the keypad.
        addKey(CpcKey::Escape, 0, 0, 1);
        line(lineOf(1, 0, digits), 0, {{CpcKey::Clr, 1}, {CpcKey::Del, 1}});
        addKey(CpcKey::Tab, 0, 1, 1.5);
        lineOf(1.5, 1, top);
        addKey(CpcKey::Return, 13.75, 1, 1.25, 2);
        addKey(CpcKey::CapsLock, 0, 2, 1.75);
        lineOf(1.75, 2, middle);
        addKey(CpcKey::Shift, 0, 3, 2.25);
        addKey(CpcKey::Shift, lineOf(2.25, 3, bottom), 3, 1.75, 1, "j21");
        line(0, 4, {{CpcKey::Control, 2.25}, {CpcKey::Copy, 1.75}, {CpcKey::Space, 8}, {CpcKey::Enter, 3}});
        const CpcKey pad[5][3] = {{CpcKey::F7, CpcKey::F8, CpcKey::F9},
                                  {CpcKey::F4, CpcKey::F5, CpcKey::F6},
                                  {CpcKey::F1, CpcKey::F2, CpcKey::F3},
                                  {CpcKey::F0, CpcKey::CursorUp, CpcKey::FDot},
                                  {CpcKey::CursorLeft, CpcKey::CursorDown, CpcKey::CursorRight}};
        for (int row = 0; row < 5; ++row)
            for (int column = 0; column < 3; ++column)
                addKey(pad[row][column], 15.3 + column, row, 1);
        joystickX = 18.8;
    } else {
        // The 464's and the 664's, as photographs of them measure: the
        // main keys further down, ENTER on the large key, CTRL beside the
        // space bar under "\", the cursor keys around COPY above the
        // keypad, which is level with the lower four rows. The 464's cross
        // stands a third of a row higher than the 664's pad.
        const double y = model == KeyboardModel::Cpc464 ? 2.35 : 2;
        addKey(CpcKey::Escape, 0, y, 1);
        line(lineOf(1, y, digits), y, {{CpcKey::Clr, 1}, {CpcKey::Del, 1.5}});
        addKey(CpcKey::Tab, 0, y + 1, 1.5);
        lineOf(1.5, y + 1, top);
        addKey(CpcKey::Return, 13.75, y + 1, 1.75, 2);
        addKey(CpcKey::CapsLock, 0, y + 2, 1.75);
        lineOf(1.75, y + 2, middle);
        addKey(CpcKey::Shift, 0, y + 3, 2.25);
        addKey(CpcKey::Shift, lineOf(2.25, y + 3, bottom), y + 3, 2.25, 1, "j21");
        line(3.25, y + 4, {{CpcKey::Space, 9}, {CpcKey::Control, 1}});
        constexpr double x = 16.5;
        if (model == KeyboardModel::Cpc464) {
            // Five keys in a cross.
            addKey(CpcKey::CursorUp, x + 1, 0, 1);
            line(x, 1, {{CpcKey::CursorLeft, 1}, {CpcKey::Copy, 1}, {CpcKey::CursorRight, 1}});
            addKey(CpcKey::CursorDown, x + 1, 2, 1);
        } else {
            // One pad, as on an MSX: the arrows round its edges, COPY in
            // its middle.
            addKey(CpcKey::CursorUp, x, 0, 3, 0.75);
            addKey(CpcKey::CursorLeft, x, 0.75, 0.85, 1.5);
            addKey(CpcKey::Copy, x + 0.85, 0.75, 1.3, 1.5);
            addKey(CpcKey::CursorRight, x + 2.15, 0.75, 0.85, 1.5);
            addKey(CpcKey::CursorDown, x, 2.25, 3, 0.75);
        }
        const CpcKey pad[4][3] = {{CpcKey::F7, CpcKey::F8, CpcKey::F9},
                                  {CpcKey::F4, CpcKey::F5, CpcKey::F6},
                                  {CpcKey::F1, CpcKey::F2, CpcKey::F3},
                                  {CpcKey::F0, CpcKey::FDot, CpcKey::Enter}};
        for (int row = 0; row < 4; ++row)
            for (int column = 0; column < 3; ++column)
                addKey(pad[row][column], x + column, y + 1 + row, 1);
        joystickX = 20;
        joystickY = 1;
        rows = y + 5;
    }
    // The joystick.
    auto* joystickLabel = new QLabel(tr("Joystick"), keyboard_);
    joystickLabel->setAlignment(Qt::AlignHCenter);
    joystickLabel->setGeometry(qRound(joystickX * kUnit), qRound(joystickY * kRow), 3 * kUnit, kRow - 4);
    joystickLabel->show();
    const double jx = joystickX, jy = joystickY;
    addKey(CpcKey::JoyUp, jx + 1, jy + 1, 1);
    addKey(CpcKey::JoyLeft, jx, jy + 2, 1);
    addKey(CpcKey::JoyRight, jx + 2, jy + 2, 1);
    addKey(CpcKey::JoyDown, jx + 1, jy + 3, 1);
    // The CPC's main fire button is the one its firmware calls "fire 2".
    addKey(CpcKey::JoyFire2, jx - 0.2, jy + 4, 1.6);
    addKey(CpcKey::JoyFire1, jx + 1.4, jy + 4, 1.6);
    addKey(CpcKey::JoyFire3, jx + 0.6, jy + 5, 1.6);
    keyboard_->setFixedSize(qRound((joystickX + 3.1) * kUnit), qRound(std::max(rows, joystickY + 6) * kRow));
    selectCpcKey(selectedKey_);
}

void SetupDialog::setKeyMap(const tuxape::KeyMap& map)
{
    keyMap_ = map;
    showKeyBindings();
}

void SetupDialog::selectCpcKey(int key)
{
    selectedKey_ = key >= 0 && key < tuxape::kCpcKeyCount ? key : -1;
    // Both SHIFT keys are one key.
    for (QAbstractButton* button : keyButtons_)
        button->setChecked(button->property("cpcKey").toInt() == selectedKey_);
    showKeyBindings();
}

// The six lists show the PC keys of the CPC key clicked, or nothing.
void SetupDialog::showKeyBindings()
{
    for (int state = 0; state < 2; ++state)
        for (int alternative = 0; alternative < 3; ++alternative) {
            QComboBox* combo = keyCombos_[state][alternative];
            if (!combo)
                continue;
            combo->setEnabled(selectedKey_ >= 0);
            const int pcKey =
                selectedKey_ < 0 ? 0 : keyMap_.pcKey(state != 0, static_cast<tuxape::CpcKey>(selectedKey_), alternative);
            int index = combo->findData(pcKey);
            if (index < 0) {
                // A key the list has no name for: shown by its number.
                combo->addItem(tr("Key #%1").arg(pcKey, 2, 16, QLatin1Char('0')), pcKey);
                index = combo->count() - 1;
            }
            combo->setCurrentIndex(index);
        }
}

bool SetupDialog::loadKeyboard(const QString& path)
{
    const auto data = tuxape::readFile(path.toStdString());
    tuxape::KeyMap map;
    if (!data || !map.load(*data))
        return false;
    keyboardFile_ = path;
    setKeyMap(map);
    return true;
}

bool SetupDialog::saveKeyboard(const QString& path)
{
    if (!tuxape::writeFile(path.toStdString(), keyMap_.save()))
        return false;
    keyboardFile_ = path;
    return true;
}

QWidget* SetupDialog::createOtherPage()
{
    auto* page = new QWidget;

    // ---- Symbiface II: to come ----
    auto* symbiface = new QGroupBox(tr("Symbiface II"));
    auto* symbifaceLayout = new QVBoxLayout(symbiface);
    auto* ide = notYet(new QCheckBox(tr("Enable IDE Devices")));
    ide->setObjectName("ckIDE");
    symbifaceLayout->addWidget(ide);
    for (const QString& title : {tr("Master"), tr("Slave")}) {
        auto* box = new QGroupBox(title);
        auto* kinds = new QHBoxLayout;
        for (const QString& text : {tr("None"), tr("Logical Drive"), tr("IDE File")})
            kinds->addWidget(notYet(new QRadioButton(text)));
        kinds->addStretch(1);
        auto* file = new QHBoxLayout;
        file->addWidget(notYet(new QLineEdit), 1);
        auto* browse = notYet(new QToolButton);
        browse->setText("...");
        file->addWidget(browse);
        auto* inside = new QVBoxLayout(box);
        inside->addLayout(kinds);
        inside->addLayout(file);
        symbifaceLayout->addWidget(box);
    }
    const struct {
        QString text;
        const char* name;
    } kDevices[] = {{tr("Enable Real-Time Clock"), "ckRTC"},
                    {tr("Enable PS/2 Mouse"), "ckPS2Mouse"},
                    {tr("Adjust Mouse for Screen Mode"), "ckAdjustMouse"}};
    for (const auto& device : kDevices) {
        auto* box = notYet(new QCheckBox(device.text));
        box->setObjectName(device.name);
        symbifaceLayout->addWidget(box);
    }
    symbifaceLayout->addStretch(1);

    // ---- Printer: what is on the printer's port ----
    auto* printerBox = new QGroupBox(tr("Printer"));
    const struct {
        QString text;
        const char* name;
        int row, column;
    } kModes[5] = {{tr("Disabled"), "rbPrnDisabled", 0, 0},
                   {tr("Digiblaster"), "rbPrnDigiblaster", 0, 1},
                   {tr("DMP2000"), "rbPrnPrinter", 1, 0},
                   {tr("File"), "rbPrnFile", 1, 1},
                   {tr("Assembler"), "rbPrnAssembler", 1, 2}};
    auto* modes = new QGridLayout;
    for (int mode = 0; mode < 5; ++mode) {
        printer_[mode] = new QRadioButton(kModes[mode].text);
        printer_[mode]->setObjectName(kModes[mode].name);
        modes->addWidget(printer_[mode], kModes[mode].row, kModes[mode].column);
    }
    printer_[Settings::PrinterHost]->setToolTip(tr("An Amstrad DMP2000: what is printed comes out on its sheet, in its window"));
    printer_[Settings::PrinterDigiblaster]->setToolTip(tr("A sound converter in the printer's place"));
    printer_[Settings::PrinterFile]->setToolTip(tr("What is printed is added to a file"));
    printer_[Settings::PrinterAssembler]->setToolTip(tr("What is printed goes to a tab of the assembler"));
    printer_[Settings::PrinterDisabled]->setChecked(true);
    printerFile_ = new QLineEdit;
    printerFile_->setObjectName("edPrinterFile");
    printerFile_->setPlaceholderText(tr("Printer Output"));
    auto* browsePrinter = new QToolButton;
    browsePrinter->setObjectName("bPrinterFile");
    browsePrinter->setText("...");
    auto* fileRow = new QHBoxLayout;
    fileRow->addWidget(printerFile_, 1);
    fileRow->addWidget(browsePrinter);
    // The DMP2000's switches and paper, in a window of their own.
    auto* dmp2000 = new QPushButton(tr("DMP2000..."));
    dmp2000->setObjectName("bDmp2000");
    dmp2000->setToolTip(tr("The DMP2000's paper, paper thickness lever and DIP switches"));
    modes->addWidget(dmp2000, 0, 2);
    connect(printer_[Settings::PrinterHost], &QRadioButton::toggled, dmp2000, &QPushButton::setEnabled);
    dmp2000->setEnabled(false);
    connect(dmp2000, &QPushButton::clicked, this, [this] {
        Dmp2000Dialog dialog(dmp2000_, this);
        if (dialog.exec() == QDialog::Accepted)
            dialog.store(dmp2000_);
    });
    auto* printerLayout = new QVBoxLayout(printerBox);
    printerLayout->addLayout(modes);
    printerLayout->addLayout(fileRow);
    // The file only matters when printing goes to one.
    const auto fileWanted = [this, browsePrinter] {
        const bool wanted = printer_[Settings::PrinterFile]->isChecked();
        printerFile_->setEnabled(wanted);
        browsePrinter->setEnabled(wanted);
    };
    for (QRadioButton* button : printer_)
        connect(button, &QRadioButton::toggled, this, fileWanted);
    fileWanted();
    connect(browsePrinter, &QToolButton::clicked, this, [this] {
        const QString path = QFileDialog::getSaveFileName(this, tr("Printer Output"), printerFile_->text(),
                                                          tr("Text files (*.txt);;All files (*)"), nullptr,
                                                          QFileDialog::DontConfirmOverwrite);
        if (!path.isEmpty())
            printerFile_->setText(QDir::toNativeSeparators(path));
    });

    // ---- Other devices: to come ----
    auto* devicesBox = new QGroupBox(tr("Other Devices"));
    auto* devicesLayout = new QHBoxLayout(devicesBox);
    devicesLayout->addWidget(notYet(new QLabel(tr("Dobbertin SmartWatch ROM Select:"))));
    auto* smartWatch = notYet(new QComboBox);
    smartWatch->setObjectName("cbSmartWatch");
    devicesLayout->addWidget(smartWatch, 1);

    auto* right = new QVBoxLayout;
    right->addWidget(printerBox);
    right->addWidget(devicesBox);
    right->addStretch(1);
    auto* layout = new QHBoxLayout(page);
    layout->addWidget(symbiface, 1);
    layout->addLayout(right, 1);
    return page;
}

QWidget* SetupDialog::createMemoryPage()
{
    auto* page = new QWidget;

    // ---- RAM ----
    auto* ramBox = new QGroupBox(tr("RAM"));
    const char* const ramNames[4] = {"rb64K", "rb128K", "rb256K", "rb4M"};
    const QString ramTexts[4] = {tr("64K"), tr("128K"), tr("64K + 256K RAM Expansion"), tr("4M Expansion")};
    auto* ramLayout = new QVBoxLayout(ramBox);
    ramLayout->setSpacing(3);
    for (int i = 0; i < 4; ++i) {
        ram_[i] = new QRadioButton(ramTexts[i]);
        ram_[i]->setObjectName(ramNames[i]);
        connect(ram_[i], &QRadioButton::toggled, this, &SetupDialog::updateTotalRam);
        ramLayout->addWidget(ram_[i]);
    }
    siliconDisc_ = new QCheckBox(tr("256K Silicon Disc"));
    siliconDisc_->setObjectName("ckSiliDisc");
    connect(siliconDisc_, &QCheckBox::toggled, this, &SetupDialog::updateTotalRam);
    ramLayout->addWidget(siliconDisc_);
    auto* line = new QFrame;
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Sunken);
    ramLayout->addWidget(line);
    totalRam_ = new QLabel;
    totalRam_->setObjectName("lTotalRAM");
    auto* totalRow = new QHBoxLayout;
    totalRow->addWidget(new QLabel(tr("Total:")));
    totalRow->addWidget(totalRam_);
    totalRow->addStretch(1);
    ramLayout->addLayout(totalRow);

    // ---- Cartridge and Multiface ----
    auto* cartridgeBox = new QGroupBox(tr("Cartridge"));
    enableCartridge_ = new QCheckBox(tr("Enable Cartridge"));
    enableCartridge_->setObjectName("ckEnableCart");
    cartridgeFile_ = new QLabel;
    cartridgeFile_->setObjectName("lCartridge");
    auto* browseCartridge = new QToolButton;
    browseCartridge->setObjectName("sbCartridge");
    browseCartridge->setText("...");
    connect(browseCartridge, &QToolButton::clicked, this, &SetupDialog::chooseCartridge);
    auto* cartridgeRow = new QHBoxLayout;
    cartridgeRow->addWidget(new QLabel(tr("File:")));
    cartridgeRow->addWidget(cartridgeFile_, 1);
    cartridgeRow->addWidget(browseCartridge);
    // TuxAPE's own, as ACE-DL.
    largeCartridges_ = new QCheckBox(tr("Cartridges over 512K"));
    largeCartridges_->setObjectName("ckLargeCart");
    largeCartridges_->setToolTip(tr("Up to 100 pages (1.5M) in slots of 512K, as ACE-DL has them: reading the last bytes "
                                    "of page 0 chooses the slot (&3FFF the first, &3FFE the second...). Without it, the "
                                    "first 512K"));
    auto* cartridgeLayout = new QVBoxLayout(cartridgeBox);
    cartridgeLayout->setSpacing(3);
    cartridgeLayout->addWidget(enableCartridge_);
    cartridgeLayout->addLayout(cartridgeRow);
    cartridgeLayout->addWidget(largeCartridges_);

    auto* multifaceBox = new QGroupBox(tr("Multiface"));
    enableMultiface_ = new QCheckBox(tr("Enable Multiface"));
    enableMultiface_->setObjectName("ckEnableMultiface");
    enableMultiface_->setToolTip(tr("A Multiface II on the expansion port: Settings > Multiface Stop (F11) is its red button"));
    multifaceFile_ = new QLabel;
    multifaceFile_->setObjectName("edMultiface");
    auto* browseMultiface = new QToolButton;
    browseMultiface->setObjectName("sbMultiface");
    browseMultiface->setText("...");
    connect(browseMultiface, &QToolButton::clicked, this, &SetupDialog::chooseMultifaceRom);
    auto* multifaceRow = new QHBoxLayout;
    multifaceRow->addWidget(new QLabel(tr("ROM:")));
    multifaceRow->addWidget(multifaceFile_, 1);
    multifaceRow->addWidget(browseMultiface);
    auto* multifaceLayout = new QVBoxLayout(multifaceBox);
    multifaceLayout->setSpacing(3);
    multifaceLayout->addWidget(enableMultiface_);
    multifaceLayout->addLayout(multifaceRow);

    // ---- ROMs ----
    auto* romsBox = new QGroupBox(tr("ROMs"));
    roms_ = new QTableWidget(0, 2);
    roms_->setObjectName("ogROMs");
    roms_->horizontalHeader()->hide();
    roms_->verticalHeader()->hide();
    roms_->horizontalHeader()->setStretchLastSection(true);
    roms_->verticalHeader()->setDefaultSectionSize(fontMetrics().height() + 6);
    roms_->setColumnWidth(0, fontMetrics().horizontalAdvance("Upper 00") + 16);
    roms_->setShowGrid(false);
    roms_->setSelectionBehavior(QAbstractItemView::SelectRows);
    roms_->setSelectionMode(QAbstractItemView::SingleSelection);
    roms_->setEditTriggers(QAbstractItemView::AllEditTriggers);
    roms_->setItemDelegateForColumn(1, new RomDelegate(this));

    rom32_ = new QCheckBox(tr("Enable 32 ROMs"));
    rom32_->setObjectName("ckEnable32");
    disableRoms_ = new QCheckBox(tr("Disable all ROMS"));
    disableRoms_->setObjectName("ckDisableROMs");
    onlyLower0And7_ = new QCheckBox(tr("Disable all but Lower, 0 and 7"));
    onlyLower0And7_->setObjectName("ckEnableL07");
    connect(rom32_, &QCheckBox::toggled, this, &SetupDialog::updateRomRows);
    auto* romChecks = new QHBoxLayout;
    romChecks->addWidget(rom32_);
    romChecks->addWidget(disableRoms_);
    romChecks->addWidget(onlyLower0And7_);
    romChecks->addStretch(1);
    romsNote_ = new QLabel(tr("In grey italics: the X-MEM's own ROMs (Expansions page), which take these places while the "
                              "card is in. What was chosen here is kept for when it is out."));
    romsNote_->setObjectName("lXmemTakes");
    romsNote_->setWordWrap(true);
    romsNote_->setVisible(false);
    auto* romsLayout = new QVBoxLayout(romsBox);
    romsLayout->addWidget(roms_, 1);
    romsLayout->addWidget(romsNote_);
    romsLayout->addLayout(romChecks);

    updateTotalRam();
    updateRomRows();

    auto* left = new QVBoxLayout;
    left->addWidget(ramBox);
    left->addWidget(cartridgeBox);
    left->addWidget(multifaceBox);
    left->addStretch(1);
    auto* layout = new QHBoxLayout(page);
    layout->addLayout(left);
    layout->addWidget(romsBox, 1);
    return page;
}

tuxape::RamExpansion SetupDialog::chosenRam() const
{
    for (int i = 0; i < 4; ++i)
        if (ram_[i]->isChecked())
            return static_cast<tuxape::RamExpansion>(i);
    return tuxape::RamExpansion::None;
}

void SetupDialog::setCartridge(const QString& cartridge)
{
    cartridge_ = cartridge;
    cartridgeFile_->setText(QFileInfo(QDir::fromNativeSeparators(cartridge)).fileName());
    cartridgeFile_->setToolTip(QDir::toNativeSeparators(cartridge));
}

// A cartridge from the ROM folders goes by its name, as ROM images do.
void SetupDialog::chooseCartridge()
{
    const QString romDir = QDir::cleanPath(QString::fromStdString(tuxape::defaultRomDir().string()));
    const QString path = QFileDialog::getOpenFileName(this, tr("Cartridge"), romDir, tr("Cartridges (*.cpr);;All files (*)"));
    if (path.isEmpty())
        return;
    setCartridge(nameOrPath(path));
    enableCartridge_->setChecked(true);
}

void SetupDialog::setMultifaceRom(const QString& rom)
{
    multifaceRom_ = rom;
    multifaceFile_->setText(QFileInfo(QDir::fromNativeSeparators(rom)).fileName());
    multifaceFile_->setToolTip(QDir::toNativeSeparators(rom));
}

void SetupDialog::chooseMultifaceRom()
{
    // The user's own ROM folder, if there is one, is where it is likely
    // to be.
    const QString own = QDir::cleanPath(QString::fromStdString(tuxape::userRomDir().string()));
    const QString romDir = QDir::cleanPath(QString::fromStdString(tuxape::defaultRomDir().string()));
    const QString path = QFileDialog::getOpenFileName(this, tr("Multiface ROM"), QDir(own).exists() ? own : romDir,
                                                      tr("ROM images (*.rom);;All files (*)"));
    if (path.isEmpty())
        return;
    setMultifaceRom(nameOrPath(path));
    enableMultiface_->setChecked(true);
}

void SetupDialog::updateTotalRam()
{
    // With what the cards of the Expansions page bring.
    uint8_t cardBanks = 0;
    for (int place = 0; cards_[0] && place < tuxape::kCardPlaces; ++place)
        if (card(place) == tuxape::Card::Xmem)
            cardBanks = xmem6128_->isChecked() ? 0xFE : 0xFF;
    totalRam_->setText(tr("%1K").arg(tuxape::Memory::ramSizeKb(chosenRam(), siliconDisc_->isChecked(), cardBanks)));
}

// One row for the firmware ROM and one for each slot of the ROM board.
void SetupDialog::updateRomRows()
{
    const int rows = 1 + (rom32_->isChecked() ? 32 : 16);
    const int before = roms_->rowCount();
    roms_->setRowCount(rows);
    for (int row = before; row < rows; ++row) {
        auto* slot = new QTableWidgetItem(row == 0 ? tr("Lower") : tr("Upper %1").arg(row - 1));
        slot->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled);
        roms_->setItem(row, 0, slot);
        roms_->setItem(row, 1, new QTableWidgetItem);
    }
}

QString SetupDialog::emptyRomText(int row)
{
    // With a cartridge WinAPE names the cartridge bank that shows instead;
    // TuxAPE has no cartridges yet.
    return row <= 1 ? tr("(Empty)") : tr("(Empty - Same as Upper 0)");
}

QString SetupDialog::rom(int row) const
{
    return row >= 0 && row <= tuxape::Memory::kRomSlots ? romNames_[row] : QString();
}

void SetupDialog::setRom(int row, const QString& name)
{
    if (row < 0 || row > tuxape::Memory::kRomSlots)
        return;
    // An image of the ROM folder goes by its bare name, as in WinAPE.ini.
    // So does one of the user's own folder, when that name finds it.
    const QFileInfo file(name);
    bool byName = false;
    if (file.isAbsolute() && file.suffix().compare("rom", Qt::CaseInsensitive) == 0) {
        const std::filesystem::path found =
            tuxape::findRom(file.completeBaseName().toStdString(), tuxape::defaultRomDir());
        std::error_code ignored;
        byName = !found.empty() && std::filesystem::equivalent(found, file.filesystemAbsoluteFilePath(), ignored);
    }
    romNames_[row] = byName ? file.completeBaseName() : name;
    if (roms_ && row < roms_->rowCount())
        roms_->viewport()->update();
}

void SetupDialog::chooseRom(int row)
{
    // The user's own ROM folder, if there is one, is where the file is
    // likely to be; then where the last one was.
    const QString own = QDir::cleanPath(QString::fromStdString(tuxape::userRomDir().string()));
    const QString romDir = QDir::cleanPath(QString::fromStdString(tuxape::defaultRomDir().string()));
    const bool again = !romFolder_.isEmpty() && QDir(romFolder_).exists();
    const QString folder = again ? romFolder_ : QDir(own).exists() ? own : romDir;
    const QString path = QFileDialog::getOpenFileName(this, tr("Select File..."), folder,
                                                      tr("ROM files (*.rom *.ROM);;All files (*)"));
    if (path.isEmpty())
        return;
    romFolder_ = QFileInfo(path).absolutePath();
    setRom(row, path);
}

// The speed slider or the frame count: whichever "Display Every" leaves in
// charge is the one that can be changed.
void SetupDialog::updateTiming()
{
    speedLabel_->setText(tr("%1%").arg(speed_->value()));
    const bool every = displayEvery_->isChecked();
    speed_->setEnabled(!every);
    speedLabel_->setEnabled(!every);
    displayEveryFrames_->setEnabled(every);
}

void SetupDialog::setSettings(const Settings& settings)
{
    monitor_[settings.monitorType]->setChecked(true);
    verticalHold_->setValue(settings.verticalHold);
    verticalHoldLabel_->setText(QString::number(settings.verticalHold));
    brightness_->setValue(settings.brightness);
    brightnessLabel_->setText(QString::number(settings.brightness));
    linearPalette_->setChecked(settings.linearPalette);
    pal_->setChecked(settings.palEmulation);
    crtShader_->setChecked(settings.crtShader);
    wholeRaster_->setChecked(settings.wholeRaster);
    wholeRaster_->setEnabled(!settings.crtShader);
    setLook(settings.crtLook);
    displaySync_->setChecked(settings.displaySync);
    welcome_->setChecked(settings.welcomePicture);
    throughX11_->setChecked(settings.windowsThroughX11);
    driveLed_->setChecked(settings.driveLed);
    showTrack_->setChecked(settings.showDriveCylinders);
    keysOnScreen_->setChecked(settings.keysOnScreen);
    keysCorner_->setCurrentIndex(settings.keysCorner);
    keysSize_[settings.keysLarge ? 1 : 0]->setChecked(true);
    const Settings::WindowOptions* options[2] = {&settings.windowed, &settings.fullScreen};
    for (int mode = 0; mode < 2; ++mode) {
        const bool values[6] = {options[mode]->halfSize,  options[mode]->renderBothLines, options[mode]->hideMouse,
                                options[mode]->hidePanel, options[mode]->hideMenus,       options[mode]->noRightClick};
        for (int i = 0; i < 6; ++i)
            windowOptions_[mode][i]->setChecked(values[i]);
    }
    updatePreview();

    soundOutput_[settings.soundOn ? 2 : 0]->setChecked(true);
    soundRate_[settings.soundRate < 33000 ? 0 : 1]->setChecked(true);
    soundBits_[settings.sound16Bit ? 1 : 0]->setChecked(true);
    soundChannels_[settings.soundStereo ? 1 : 0]->setChecked(true);
    soundVolume_->setValue(settings.soundVolume);
    tapeSounds_->setChecked(settings.tapeSounds);
    discSounds_->setChecked(settings.discSounds);
    printerSounds_->setChecked(settings.printerSounds);
    keyboardSounds_->setChecked(settings.keyboardSounds);
    noiseVolume_->setValue(settings.noiseVolume);
    noiseVolumeLabel_->setText(QString::number(settings.noiseVolume));
    flyback_->setChecked(settings.screenshotOnFlyback);
    amDrum_->setChecked(settings.amDrum);
    printer_[std::clamp(settings.printerMode, 0, 4)]->setChecked(true);
    dmp2000_ = settings;
    printerFile_->setText(QDir::toNativeSeparators(settings.printerFile));
    soundVolumeLabel_->setText(QString::number(settings.soundVolume));
    soundBufferSync_->setValue(settings.soundBufferSync);
    soundBufferSyncLabel_->setText(
        QStringLiteral("%1.%2").arg(settings.soundBufferSync / 10).arg(settings.soundBufferSync % 10));
    updateSoundOptions();

    joystick_->setChecked(settings.joystick);
    amxMouse_->setChecked(settings.amxMouse);
    keyboardFile_ = settings.keyboardFile;

    crtcType_->setCurrentIndex(settings.crtcType);
    enablePlus_->setChecked(settings.machine.plus);
    enableCartridge_->setChecked(settings.machine.cartridgeEnabled);
    largeCartridges_->setChecked(settings.machine.largeCartridges);
    enableMultiface_->setChecked(settings.machine.multifaceEnabled);
    setMultifaceRom(QString::fromStdString(settings.machine.multifaceRom));
    setCartridge(QString::fromStdString(settings.machine.cartridge));
    fastDisc_->setChecked(settings.fastDisc);
    fourDrives_->setChecked(settings.fourDrives);
    speed_->setValue(settings.speedPercent);
    turbo_->setChecked(settings.turbo);
    plusPpi_->setChecked(settings.plusPpi);
    displayEvery_->setChecked(settings.displayEvery);
    displayEveryFrames_->setValue(settings.displayEveryFrames);
    updateTiming();

    const tuxape::MachineConfig& machine = settings.machine;
    ram_[static_cast<int>(machine.ram)]->setChecked(true);
    siliconDisc_->setChecked(machine.siliconDisc);
    romNames_[0] = QString::fromStdString(machine.lowerRom);
    for (int slot = 0; slot < tuxape::Memory::kRomSlots; ++slot)
        romNames_[1 + slot] = QString::fromStdString(machine.upperRoms[static_cast<size_t>(slot)]);
    rom32_->setChecked(machine.rom32);
    disableRoms_->setChecked(machine.disableAllRoms);
    onlyLower0And7_->setChecked(machine.onlyLower0And7);
    for (int place = 0; place < tuxape::kCardPlaces; ++place)
        setCard(place, machine.cards[static_cast<size_t>(place)]);
    setXmemSwitches(machine.xmem);
    setXmemFlash(QString::fromStdString(machine.xmemFlash));
    setXmassDisc(QString::fromStdString(machine.xmassDisc));
    setDandanatorFile(QString::fromStdString(machine.dandanatorFile));
    setDandanatorBoot(machine.dandanatorBoot);
    updateCards();
    updateTotalRam();
    updateRomRows();
    roms_->viewport()->update();

    disabledPlugins_ = settings.disabledPlugins;
    fillPlugins();
    updateKeyboard();
}

// ---- Profiles ---------------------------------------------------------

namespace {

const QString kSelectProfile = QStringLiteral("<select file>");

}  // namespace

Dmp2000Dialog::Dmp2000Dialog(const Settings& settings, QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("DMP2000"));

    auto* paperBox = new QGroupBox(tr("Paper"));
    paper_ = new QComboBox;
    paper_->setObjectName("cbDmpPaper");
    paper_->addItems({tr("A4 sheet"), tr("Fan fold, 11 inches"), tr("Fan fold, 12 inches")});
    paper_->setCurrentIndex(std::clamp(settings.dmp2000Paper, 0, 2));
    lever_ = new QSpinBox;
    lever_->setObjectName("sbDmpLever");
    lever_->setRange(1, 5);
    lever_->setValue(settings.dmp2000Lever);
    lever_->setToolTip(tr("Set for the paper: at 1, for a single sheet, the needles strike hardest and print darkest; "
                          "further, for thicker paper, lighter"));
    auto* paperLayout = new QFormLayout(paperBox);
    paperLayout->addRow(tr("Paper:"), paper_);
    paperLayout->addRow(tr("Paper thickness lever:"), lever_);

    // The switches, as the manual names them; those it leaves unused are
    // not shown, and kept as they were.
    auto* switchesBox = new QGroupBox(tr("DIP Switches"));
    country_ = new QComboBox;
    country_->setObjectName("cbDmpCountry");
    country_->addItems({tr("USA"), tr("France"), tr("Germany"), tr("United Kingdom"), tr("Denmark"), tr("Sweden"),
                        tr("Italy"), tr("Spain")});
    country_->setCurrentIndex(settings.dmp2000Ds1 & 7);
    const int banks = settings.dmp2000Ds1 | settings.dmp2000Ds2 << 8;
    const struct {
        int bank, number;
        QString text;
    } kSwitches[] = {
        {1, 4, tr("Carriage return feeds a line too")},
        {1, 5, tr("No paper-out sensor")},
        {1, 6, tr("Page of 12 inches")},
        {1, 7, tr("Eighth bit always 0")},
        {1, 8, tr("Near Letter Quality")},
        {2, 1, tr("Slashed zero")},
        {2, 2, tr("Skip over the perforation")},
        {2, 4, tr("Characters defined kept in the buffer")},
        {2, 6, tr("Beeper")},
        {2, 7, tr("Condensed")},
        {2, 8, tr("Emphasized")},
    };
    auto* switchesLayout = new QFormLayout(switchesBox);
    switchesLayout->addRow(tr("DS1-1 to 3, characters:"), country_);
    int shown = 7;  // DS1-1 to 3
    for (const auto& s : kSwitches) {
        const int bit = (s.bank - 1) * 8 + s.number - 1;
        auto* box = new QCheckBox(tr("DS%1-%2: %3").arg(s.bank).arg(s.number).arg(s.text));
        box->setObjectName(QStringLiteral("ckDs%1_%2").arg(s.bank).arg(s.number));
        box->setChecked(banks >> bit & 1);
        switchesLayout->addRow(box);
        switches_.emplace_back(box, bit);
        shown |= 1 << bit;
    }
    unshown_ = banks & ~shown;

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(paperBox);
    layout->addWidget(switchesBox);
    layout->addWidget(buttons);
}

void Dmp2000Dialog::store(Settings& settings) const
{
    int banks = unshown_ | country_->currentIndex();
    for (const auto& [box, bit] : switches_)
        if (box->isChecked())
            banks |= 1 << bit;
    settings.dmp2000Ds1 = banks & 0xFF;
    settings.dmp2000Ds2 = banks >> 8 & 0x3FF;
    settings.dmp2000Paper = paper_->currentIndex();
    settings.dmp2000Lever = lever_->value();
}

ProfilePartsDialog::ProfilePartsDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Select Profile Settings"));
    tree_ = new QTreeWidget;
    tree_->setObjectName("tvSettings");
    tree_->setHeaderHidden(true);

    auto group = [this](const QString& name) {
        auto* item = new QTreeWidgetItem(tree_, {name});
        // Ticking a group ticks what is in it.
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
        return item;
    };
    auto leaf = [](QTreeWidgetItem* parent, const QString& name, unsigned part, bool ticked) {
        auto* item = new QTreeWidgetItem(parent, {name});
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setData(0, Qt::UserRole, part);
        item->setCheckState(0, ticked ? Qt::Checked : Qt::Unchecked);
    };
    // A profile is first of all a machine: that is what is ticked to begin
    // with.
    auto* display = group(tr("Display"));
    leaf(display, tr("Full Screen Settings"), Settings::FullScreenPart, false);
    leaf(display, tr("Monitor"), Settings::MonitorPart, false);
    leaf(display, tr("Windowed Settings"), Settings::WindowedPart, false);
    auto* general = group(tr("General"));
    leaf(general, tr("CRTC Type"), Settings::CrtcPart, true);
    leaf(general, tr("Emulation Speed"), Settings::SpeedPart, false);
    leaf(general, tr("Fast Disc Emulation"), Settings::FastDiscPart, false);
    auto* input = group(tr("Input"));
    leaf(input, tr("Joystick"), Settings::InputPart, false);
    auto* memory = group(tr("Memory"));
    leaf(memory, tr("RAM"), Settings::RamPart, true);
    // The cards of the Expansions page go with the ROMs: an X-MEM is the
    // machine's ROMs.
    leaf(memory, tr("ROMs and Expansion Cards"), Settings::RomsPart, true);
    auto* sound = group(tr("Sound"));
    leaf(sound, tr("Sound Output"), Settings::SoundPart, false);
    tree_->expandAll();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help);
    wireHelp(buttons->button(QDialogButtonBox::Help));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tree_, 1);
    layout->addWidget(buttons);
    resize(300, 290);
}

unsigned ProfilePartsDialog::parts() const
{
    unsigned parts = 0;
    for (int g = 0; g < tree_->topLevelItemCount(); ++g) {
        const QTreeWidgetItem* top = tree_->topLevelItem(g);
        for (int i = 0; i < top->childCount(); ++i)
            if (top->child(i)->checkState(0) == Qt::Checked)
                parts |= top->child(i)->data(0, Qt::UserRole).toUInt();
    }
    return parts;
}

// "(Current Settings)", the profiles that come with the program and the
// user's own, then a file of the user's choosing. Profiles for machines
// TuxAPE cannot be yet are listed but cannot be chosen.
void SetupDialog::fillProfiles()
{
    profile_->clear();
    profile_->addItem(tr("(Current Settings)"), QString());
    // In the order of their names, not of their file names: "464 Plus"
    // comes before "464 Plus with ParaDOS".
    // TuxAPE's own (.tpf), and WinAPE's (.wpf), which it reads as well.
    const QStringList kinds = {"*.tpf", "*.wpf"};
    QFileInfoList files = QDir(Settings::profileFolder()).entryInfoList(kinds, QDir::Files);
    // The user's are with TuxAPE's in a folder made by tools/make-dist.sh.
    if (QDir(Settings::userProfileFolder()) != QDir(Settings::profileFolder()))
        files += QDir(Settings::userProfileFolder()).entryInfoList(kinds, QDir::Files);
    std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b) {
        return a.completeBaseName().compare(b.completeBaseName(), Qt::CaseInsensitive) < 0;
    });
    for (const QFileInfo& file : files) {
        profile_->addItem(file.completeBaseName(), file.absoluteFilePath());
        if (!Settings::profileUsable(file.absoluteFilePath())) {
            const int index = profile_->count() - 1;
            profile_->setItemData(index, 0, Qt::UserRole - 1);  // no flags: greyed out
            profile_->setItemData(index, tr("Not available yet"), Qt::ToolTipRole);
        }
    }
    profile_->addItem(tr("Select File..."), kSelectProfile);
}

void SetupDialog::profileChosen(int index)
{
    QString path = profile_->itemData(index).toString();
    if (path == kSelectProfile) {
        path = QFileDialog::getOpenFileName(this, tr("Select File..."), Settings::profileFolder(),
                                            tr("Profiles (*.tpf *.wpf);;All files (*)"));
        if (path.isEmpty() || !loadProfile(path)) {
            profile_->setCurrentIndex(0);
            return;
        }
        // Listed from now on, just above "Select File...".
        const int place = profile_->count() - 1;
        profile_->insertItem(place, QDir::toNativeSeparators(path), path);
        profile_->setCurrentIndex(place);
    } else if (!path.isEmpty() && !loadProfile(path)) {
        profile_->setCurrentIndex(0);
    }
}

bool SetupDialog::loadProfile(const QString& path)
{
    Settings changed = settings();
    if (!changed.loadProfile(path))
        return false;
    setSettings(changed);
    return true;
}

bool SetupDialog::saveProfile(const QString& path, unsigned parts) const
{
    return settings().saveProfile(path, parts);
}

// The Save button: which settings, then which file.
void SetupDialog::saveProfileAs()
{
    ProfilePartsDialog partsDialog(this);
    if (partsDialog.exec() != QDialog::Accepted)
        return;
    // The user's profiles go beside the settings file: the folder of the
    // program's own may not be the user's to write in.
    QDir().mkpath(Settings::userProfileFolder());
    QString path = QFileDialog::getSaveFileName(this, tr("Save Profile"), Settings::userProfileFolder(),
                                                tr("TuxAPE profiles (*.tpf);;All files (*)"));
    if (path.isEmpty())
        return;
    if (QFileInfo(path).suffix().isEmpty())
        path += ".tpf";
    if (saveProfile(path, partsDialog.parts())) {
        const QString chosen = QFileInfo(path).absoluteFilePath();
        fillProfiles();
        int index = profile_->findData(chosen);
        if (index < 0) {
            index = profile_->count() - 1;
            profile_->insertItem(index, QDir::toNativeSeparators(chosen), chosen);
        }
        profile_->setCurrentIndex(index);
    }
}

void SetupDialog::showPage(Page page)
{
    if (tabs_->isTabEnabled(page))
        tabs_->setCurrentIndex(page);
}

Settings SetupDialog::settings() const
{
    // What none of the pages shows comes back as it was given.
    Settings settings = opened_;
    settings.crtcType = crtcType_->currentIndex();
    settings.fastDisc = fastDisc_->isChecked();
    settings.fourDrives = fourDrives_->isChecked();
    settings.speedPercent = speed_->value();
    settings.turbo = turbo_->isChecked();
    settings.plusPpi = plusPpi_->isChecked();
    settings.displayEvery = displayEvery_->isChecked();
    settings.displayEveryFrames = displayEveryFrames_->value();

    tuxape::MachineConfig& machine = settings.machine;
    machine.ram = chosenRam();
    machine.siliconDisc = siliconDisc_->isChecked();
    machine.plus = enablePlus_->isChecked();
    machine.cartridgeEnabled = enableCartridge_->isChecked();
    machine.largeCartridges = largeCartridges_->isChecked();
    machine.multifaceEnabled = enableMultiface_->isChecked();
    machine.multifaceRom = multifaceRom_.toStdString();
    machine.cartridge = cartridge_.toStdString();
    machine.lowerRom = romNames_[0].toStdString();
    for (int slot = 0; slot < tuxape::Memory::kRomSlots; ++slot)
        machine.upperRoms[static_cast<size_t>(slot)] = romNames_[1 + slot].toStdString();
    machine.rom32 = rom32_->isChecked();
    machine.disableAllRoms = disableRoms_->isChecked();
    machine.onlyLower0And7 = onlyLower0And7_->isChecked();
    for (int place = 0; place < tuxape::kCardPlaces; ++place)
        machine.cards[static_cast<size_t>(place)] = card(place);
    machine.xmem = xmemSwitches();
    machine.xmemFlash = xmemFlash_.toStdString();
    machine.xmassDisc = xmassDisc_.toStdString();
    machine.dandanatorFile = dandanatorFile_.toStdString();
    machine.dandanatorBoot = dandanatorBoot();

    settings.monitorType = chosenMonitor();
    settings.verticalHold = verticalHold_->value();
    settings.brightness = brightness_->value();
    settings.linearPalette = linearPalette_->isChecked();
    settings.palEmulation = pal_->isChecked();
    settings.crtShader = crtShader_->isChecked();
    settings.wholeRaster = wholeRaster_->isChecked();
    settings.crtLook = chosenLook();
    settings.displaySync = displaySync_->isChecked();
    settings.welcomePicture = welcome_->isChecked();
    settings.windowsThroughX11 = throughX11_->isChecked();
    settings.driveLed = driveLed_->isChecked();
    settings.showDriveCylinders = showTrack_->isChecked();
    settings.keysOnScreen = keysOnScreen_->isChecked();
    settings.keysCorner = keysCorner_->currentIndex();
    settings.keysLarge = keysSize_[1]->isChecked();
    Settings::WindowOptions* options[2] = {&settings.windowed, &settings.fullScreen};
    for (int mode = 0; mode < 2; ++mode) {
        options[mode]->halfSize = windowOptions_[mode][0]->isChecked();
        options[mode]->renderBothLines = windowOptions_[mode][1]->isChecked();
        options[mode]->hideMouse = windowOptions_[mode][2]->isChecked();
        options[mode]->hidePanel = windowOptions_[mode][3]->isChecked();
        options[mode]->hideMenus = windowOptions_[mode][4]->isChecked();
        options[mode]->noRightClick = windowOptions_[mode][5]->isChecked();
    }

    settings.soundOn = soundOutput_[2]->isChecked();
    settings.soundRate = soundRate_[0]->isChecked() ? 22050 : 44100;
    settings.sound16Bit = soundBits_[1]->isChecked();
    settings.soundStereo = soundChannels_[1]->isChecked();
    settings.soundVolume = soundVolume_->value();
    settings.tapeSounds = tapeSounds_->isChecked();
    settings.discSounds = discSounds_->isChecked();
    settings.printerSounds = printerSounds_->isChecked();
    settings.keyboardSounds = keyboardSounds_->isChecked();
    settings.noiseVolume = noiseVolume_->value();
    settings.screenshotOnFlyback = flyback_->isChecked();
    settings.amDrum = amDrum_->isChecked();
    for (int mode = 0; mode < 5; ++mode)
        if (printer_[mode]->isChecked())
            settings.printerMode = mode;
    settings.printerFile = QDir::fromNativeSeparators(printerFile_->text().trimmed());
    settings.dmp2000Ds1 = dmp2000_.dmp2000Ds1;
    settings.dmp2000Ds2 = dmp2000_.dmp2000Ds2;
    settings.dmp2000Paper = dmp2000_.dmp2000Paper;
    settings.dmp2000Lever = dmp2000_.dmp2000Lever;
    settings.soundBufferSync = soundBufferSync_->value();

    settings.joystick = joystick_->isChecked();
    settings.amxMouse = amxMouse_->isChecked();
    settings.keyboardFile = keyboardFile_;
    settings.disabledPlugins = disabledPlugins_;
    // Who is let in is kept at once, as it is given: this page does not
    // wait for OK for it.
    if (plugins_) {
        settings.trustedAuthors = plugins_->trustedAuthors();
        settings.allowedPlugins = plugins_->allowedPlugins();
        settings.pluginConsentAsked = true;
    }
    return settings;
}

// ---- Expansions: TuxAPE's own page ---------------------------------------

// The cards of the expansion port. A real machine takes them on a
// MotherX4 board, which has four places.
QWidget* SetupDialog::createExpansionsPage()
{
    auto* page = new QWidget;

    auto* board = new QGroupBox(tr("Expansion Port (MotherX4: four cards)"));
    board->setObjectName("gbCards");
    auto* places = new QGridLayout(board);
    for (int place = 0; place < tuxape::kCardPlaces; ++place) {
        auto* box = new QComboBox;
        box->setObjectName(QString("cbCard%1").arg(place + 1));
        box->addItem(tr("(Empty)"), static_cast<int>(tuxape::Card::None));
        box->addItem(tr("X-MEM - 512K RAM, 32 ROMs in flash memory"), static_cast<int>(tuxape::Card::Xmem));
        box->addItem(tr("X-MASS - IDE interface, disc of 512 MB"), static_cast<int>(tuxape::Card::Xmass));
        box->addItem(tr("Dandanator - cartridge of 512K, 32 slots in flash memory"),
                     static_cast<int>(tuxape::Card::Dandanator));
        cards_[place] = box;
        places->addWidget(new QLabel(tr("Slot %1:").arg(place + 1)), place, 0);
        places->addWidget(box, place, 1);
        connect(box, &QComboBox::activated, this, [this, place] {
            // The same card twice is not to be had: it moves.
            for (int other = 0; other < tuxape::kCardPlaces; ++other)
                if (other != place && card(other) != tuxape::Card::None && card(other) == card(place))
                    cards_[other]->setCurrentIndex(0);
            updateCards();
        });
    }
    places->setColumnStretch(1, 1);

    // The X-MEM: its three switches and its jumper, each with the two
    // positions the board has printed beside it.
    xmemBox_ = new QGroupBox(tr("X-MEM"));
    xmemBox_->setObjectName("gbXMEM");
    auto* switches = new QGridLayout;
    int row = 0;
    const auto twoWay = [&](const QString& title, const QString& off, const QString& on, const char* name,
                            const QString& what) {
        // The two buttons of a switch are a group of their own.
        auto* holder = new QWidget;
        auto* both = new QHBoxLayout(holder);
        both->setContentsMargins(0, 0, 0, 0);
        auto* first = new QRadioButton(off);
        auto* second = new QRadioButton(on);
        first->setObjectName(QString("%1Off").arg(name));
        second->setObjectName(QString("%1On").arg(name));
        first->setChecked(true);
        both->addWidget(first);
        both->addWidget(second);
        both->addStretch(1);
        auto* label = new QLabel(title);
        auto* hint = new QLabel(what);
        hint->setWordWrap(true);
        switches->addWidget(label, row, 0);
        switches->addWidget(holder, row, 1);
        switches->addWidget(hint, row, 2);
        ++row;
        connect(second, &QRadioButton::toggled, this, [this] {
            updateTotalRam();
            updateRomOwners();
        });
        return second;
    };
    xmem6128_ = twoWay(tr("CPC:"), tr("464"), tr("6128"), "rbXmemCpc",
                       tr("The RAM for a 464 or 664, or for a 6128, whose own second 64K is the first bank."));
    xmemBootRom_ = twoWay(tr("BOOT:"), tr("CPC"), tr("ROM"), "rbXmemBoot",
                          tr("The machine starts from its own firmware and BASIC, or from the card's."));
    xmemFree_ = twoWay(tr("ROM:"), tr("LOCK"), tr("FREE"), "rbXmemRom",
                       tr("On FREE the flash memory can be written, as a disc without its tab."));
    xmemReadYes_ = twoWay(tr("READ ROM (jumper):"), tr("NO"), tr("YES"), "rbXmemRead",
                          tr("On NO the machine sees none of the card's ROMs: to rescue one that no longer starts."));
    switches->setColumnStretch(2, 1);

    xmemFile_ = new QLabel;
    xmemFile_->setObjectName("lXmemFlash");
    xmemFile_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* chooseFile = new QPushButton(tr("Select File..."));
    chooseFile->setObjectName("bXmemFlash");
    connect(chooseFile, &QPushButton::clicked, this, &SetupDialog::chooseXmemFlash);
    auto* showRoms = new QPushButton(tr("ROMs..."));
    showRoms->setObjectName("bXmemRoms");
    showRoms->setToolTip(tr("What the flash memory holds"));
    connect(showRoms, &QPushButton::clicked, this, &SetupDialog::showXmemRoms);
    auto* file = new QHBoxLayout;
    file->addWidget(new QLabel(tr("Flash memory:")));
    file->addWidget(xmemFile_, 1);
    file->addWidget(showRoms);
    file->addWidget(chooseFile);
    auto* about = new QLabel(
        tr("The card's flash memory holds ROMs 1 to 31, in place of those of the Memory page; ROM 7 stays the "
           "machine's own, and so do the firmware and ROM 0 unless BOOT is on ROM. It is written from the machine, "
           "as on a real one: by the X-MEM disc's INSTALL and FLASHER, or firmware 3.15's |FLASH."));
    about->setWordWrap(true);
    auto* xmemLayout = new QVBoxLayout(xmemBox_);
    xmemLayout->addLayout(switches);
    xmemLayout->addLayout(file);
    xmemLayout->addWidget(about);

    // The X-MASS: its disc is a file.
    xmassBox_ = new QGroupBox(tr("X-MASS"));
    xmassBox_->setObjectName("gbXMASS");
    xmassFile_ = new QLabel;
    xmassFile_->setObjectName("lXmassDisc");
    xmassFile_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* chooseDisc = new QPushButton(tr("Select File..."));
    chooseDisc->setObjectName("bXmassDisc");
    connect(chooseDisc, &QPushButton::clicked, this, &SetupDialog::chooseXmassDisc);
    auto* disc = new QHBoxLayout;
    disc->addWidget(new QLabel(tr("Disc:")));
    disc->addWidget(xmassFile_, 1);
    disc->addWidget(chooseDisc);
    auto* aboutDisc = new QLabel(
        tr("An IDE disc at the SYMBiFACE II's addresses (&FD06-&FD0F). The file grows as the disc is written; it "
           "is made a FAT volume from the machine, by the X-MASS disc's FORMAT, and can then be read on a PC. The "
           "machine needs a DOS that knows such a disc, in a ROM: CubeMDOS, JarvisOS or UniDOS, in the X-MEM or on the "
           "Memory page."));
    aboutDisc->setWordWrap(true);
    auto* xmassLayout = new QVBoxLayout(xmassBox_);
    xmassLayout->addLayout(disc);
    xmassLayout->addWidget(aboutDisc);

    // The Dandanator: its cartridge is a file, and its two buttons, held as
    // the machine starts, are a choice of three.
    dandanatorBox_ = new QGroupBox(tr("Dandanator"));
    dandanatorBox_->setObjectName("gbDandanator");
    dandanatorLabel_ = new QLabel;
    dandanatorLabel_->setObjectName("lDandanatorFile");
    dandanatorLabel_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* chooseCartridge = new QPushButton(tr("Select File..."));
    chooseCartridge->setObjectName("bDandanatorFile");
    connect(chooseCartridge, &QPushButton::clicked, this, &SetupDialog::chooseDandanatorFile);
    auto* showSlots = new QPushButton(tr("Slots..."));
    showSlots->setObjectName("bDandanatorSlots");
    showSlots->setToolTip(tr("What the cartridge's flash memory holds"));
    connect(showSlots, &QPushButton::clicked, this, &SetupDialog::showDandanatorSlots);
    auto* cartridge = new QHBoxLayout;
    cartridge->addWidget(new QLabel(tr("Cartridge:")));
    cartridge->addWidget(dandanatorLabel_, 1);
    cartridge->addWidget(showSlots);
    cartridge->addWidget(chooseCartridge);
    auto* boots = new QHBoxLayout;
    boots->addWidget(new QLabel(tr("Start on:")));
    const char* bootNames[3] = {"rbDandanatorSlot0", "rbDandanatorSlot31", "rbDandanatorMachine"};
    const QString bootTexts[3] = {tr("Slot 0"), tr("Slot 31 (left button)"), tr("The machine's ROMs (middle button)")};
    for (int i = 0; i < 3; ++i) {
        dandanatorBoot_[i] = new QRadioButton(bootTexts[i]);
        dandanatorBoot_[i]->setObjectName(bootNames[i]);
        boots->addWidget(dandanatorBoot_[i]);
    }
    dandanatorBoot_[0]->setChecked(true);
    boots->addStretch(1);
    auto* aboutCartridge = new QLabel(
        tr("A cartridge of 512K of flash memory in 32 slots of 16K, a .des or .rom file. Its slots are shown in "
           "place of the machine's memory when a program asks, by Z80 instructions the cartridge watches for; the "
           "machine's ROM numbers are not used. The machine starts on its slot 0, or on its slot 31 or its own "
           "ROMs with a button held. What the machine writes to the flash is kept in the file."));
    aboutCartridge->setWordWrap(true);
    auto* dandanatorLayout = new QVBoxLayout(dandanatorBox_);
    dandanatorLayout->addLayout(cartridge);
    dandanatorLayout->addLayout(boots);
    dandanatorLayout->addWidget(aboutCartridge);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(board);
    QGroupBox* bodies[3] = {xmemBox_, xmassBox_, dandanatorBox_};
    const char* foldNames[3] = {"tbFoldXMEM", "tbFoldXMASS", "tbFoldDandanator"};
    for (int which = 0; which < 3; ++which) {
        auto* fold = new QToolButton;
        fold->setObjectName(foldNames[which]);
        fold->setText(bodies[which]->title());
        fold->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        fold->setAutoRaise(true);
        fold->setToolTip(tr("Fold or unfold"));
        QFont bold = fold->font();
        bold.setBold(true);
        fold->setFont(bold);
        bodies[which]->setTitle(QString());
        folds_[which] = fold;
        connect(fold, &QToolButton::clicked, this,
                [this, which] { setUnfolded(which, folds_[which]->arrowType() != Qt::DownArrow); });
        layout->addWidget(fold);
        layout->addWidget(bodies[which]);
        setUnfolded(which, false);
    }
    layout->addStretch(1);

    // However many frames are open, the page scrolls rather than squeeze them.
    auto* scroll = new QScrollArea;
    scroll->setObjectName("saExpansions");
    scroll->setWidget(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setAutoFillBackground(false);
    page->setAutoFillBackground(false);
    return scroll;
}

void SetupDialog::setUnfolded(int which, bool open)
{
    QGroupBox* bodies[3] = {xmemBox_, xmassBox_, dandanatorBox_};
    folds_[which]->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
    bodies[which]->setVisible(open);
}

tuxape::Card SetupDialog::card(int place) const
{
    if (place < 0 || place >= tuxape::kCardPlaces)
        return tuxape::Card::None;
    return static_cast<tuxape::Card>(cards_[place]->currentData().toInt());
}

void SetupDialog::setCard(int place, tuxape::Card card)
{
    if (place < 0 || place >= tuxape::kCardPlaces)
        return;
    for (int other = 0; other < tuxape::kCardPlaces; ++other)
        if (other != place && card != tuxape::Card::None && this->card(other) == card)
            cards_[other]->setCurrentIndex(0);
    cards_[place]->setCurrentIndex(qMax(0, cards_[place]->findData(static_cast<int>(card))));
    updateCards();
}

tuxape::Xmem::Switches SetupDialog::xmemSwitches() const
{
    return {xmem6128_->isChecked(), xmemBootRom_->isChecked(), xmemFree_->isChecked(), xmemReadYes_->isChecked()};
}

void SetupDialog::setXmemSwitches(const tuxape::Xmem::Switches& switches)
{
    const auto set = [](QRadioButton* on, bool value) {
        if (value)
            on->setChecked(true);
        else
            on->parentWidget()->findChild<QRadioButton*>(on->objectName().chopped(2) + "Off")->setChecked(true);
    };
    set(xmem6128_, switches.ram6128);
    set(xmemBootRom_, switches.bootRom);
    set(xmemFree_, switches.romFree);
    set(xmemReadYes_, switches.readRom);
}

namespace {

// What a place of an X-MEM's flash memory holds: its name and version, and
// its kind, which the list of them all gives too.
struct PlaceText {
    QString what;
    QString kind;
};

PlaceText placeText(const std::optional<std::vector<uint8_t>>& flash, int place)
{
    tuxape::Xmem::RomInfo info;
    const size_t start = static_cast<size_t>(place) * tuxape::Xmem::kRomSize;
    if (flash && flash->size() >= start + tuxape::Xmem::kRomSize)
        info = tuxape::Xmem::romInfo(std::span<const uint8_t>(*flash).subspan(start, tuxape::Xmem::kRomSize));
    if (!info.present)
        return {SetupDialog::tr("(empty)"), {}};
    if (info.firmware)
        return {SetupDialog::tr("a firmware"), {}};
    const QString kind = info.kind == 0x80 ? SetupDialog::tr("BASIC")
                         : info.kind == 0  ? SetupDialog::tr("foreground")
                         : info.kind == 1  ? SetupDialog::tr("background")
                                           : SetupDialog::tr("extension");
    return {SetupDialog::tr("%1  %2.%3%4")
                .arg(QString::fromStdString(info.name).trimmed())
                .arg(info.mark)
                .arg(info.version)
                .arg(info.modification),
            kind};
}

}  // namespace

// The flash memory as it will be: what its file holds, with what has been
// put in or erased from this window.
std::vector<uint8_t> SetupDialog::xmemImage() const
{
    std::vector<uint8_t> image(tuxape::Xmem::kFlashSize, 0xFF);
    if (const auto file = tuxape::readFile(xmemFlash_.toStdString()))
        std::copy_n(file->begin(), std::min(file->size(), image.size()), image.begin());
    for (const auto& [place, rom] : xmemEdits_) {
        const auto start = image.begin() + static_cast<ptrdiff_t>(place) * tuxape::Xmem::kRomSize;
        std::fill_n(start, tuxape::Xmem::kRomSize, uint8_t{0xFF});
        std::copy_n(rom.begin(), std::min<qsizetype>(rom.size(), tuxape::Xmem::kRomSize), start);
    }
    return image;
}

void SetupDialog::readXmemPlaces()
{
    const std::optional<std::vector<uint8_t>> flash = xmemImage();
    xmemPlaces_.clear();
    for (int place = 0; place < tuxape::Xmem::kRoms; ++place)
        xmemPlaces_ << placeText(flash, place).what;
    updateRomOwners();
}

bool SetupDialog::loadXmemRom(int place, const QString& file)
{
    if (place < 0 || place >= tuxape::Xmem::kRoms)
        return false;
    const auto rom = tuxape::readRom(file.toStdString());
    if (!rom || rom->empty())
        return false;
    xmemEdits_[place] = QByteArray(reinterpret_cast<const char*>(rom->data()),
                                   static_cast<qsizetype>(std::min<size_t>(rom->size(), tuxape::Xmem::kRomSize)));
    readXmemPlaces();
    return true;
}

void SetupDialog::eraseXmemRom(int place)
{
    if (place < 0 || place >= tuxape::Xmem::kRoms)
        return;
    xmemEdits_[place] = QByteArray();
    readXmemPlaces();
}

QStringList SetupDialog::xmemRoms() const
{
    const std::optional<std::vector<uint8_t>> flash = xmemImage();
    const auto line = [&](const QString& title, int place) {
        const PlaceText text = placeText(flash, place);
        return text.kind.isEmpty() ? tr("%1: %2").arg(title, text.what) : tr("%1: %2 (%3)").arg(title, text.what, text.kind);
    };
    // The two places the card keeps for the ROMs it boots with, then the
    // ROMs by their numbers; ROM 7 is the machine's.
    QStringList lines = {line(tr("Lower"), tuxape::Xmem::kLowerPlace), line(tr("0"), tuxape::Xmem::kBasicPlace)};
    for (int rom = 1; rom < tuxape::Xmem::kRoms; ++rom)
        if (rom != tuxape::Xmem::kLowerPlace)
            lines << line(QString::number(rom), rom);
    return lines;
}

bool SetupDialog::xmemTakesRow(int row) const
{
    if (!cards_[0] || !xmemReadYes_ || !xmemReadYes_->isChecked())
        return false;
    bool fitted = false;
    for (int place = 0; place < tuxape::kCardPlaces; ++place)
        fitted = fitted || card(place) == tuxape::Card::Xmem;
    if (!fitted || row < 0 || row > tuxape::Xmem::kRoms)
        return false;
    // Row 0 is the lower ROM, row n ROM n - 1.
    if (row <= 1)
        return xmemBootRom_->isChecked();
    return row - 1 != tuxape::Xmem::kLowerPlace;
}

QString SetupDialog::xmemRowText(int row) const
{
    const int place = row == 0 ? tuxape::Xmem::kLowerPlace : row - 1;
    return tr("X-MEM: %1").arg(xmemPlaces_.value(place, tr("(empty)")));
}

// The Memory page's list shows whose each ROM is, and says why some rows
// are greyed while any is.
void SetupDialog::updateRomOwners()
{
    if (!roms_ || !romsNote_)
        return;
    romsNote_->setVisible(xmemTakesRow(2));
    roms_->viewport()->update();
}

void SetupDialog::showXmemRoms()
{
    QDialog window(this);
    window.setObjectName("XmemRoms");
    window.setWindowTitle(tr("X-MEM ROMs"));
    auto* list = new QListWidget;
    list->setObjectName("lbXmemRoms");
    list->addItems(xmemRoms());
    auto* about = new QLabel(tr("What the flash memory holds. Lower and 0 are the ROMs the card boots with; ROM 7 is "
                                "always the machine's own. A ROM put in a place here, or a place erased, is in the "
                                "card once the Setup window is closed with OK."));
    about->setWordWrap(true);
    auto* load = new QPushButton(tr("Load ROM File..."));
    load->setObjectName("bXmemLoadRom");
    auto* erase = new QPushButton(tr("Erase"));
    erase->setObjectName("bXmemEraseRom");
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    buttons->addButton(load, QDialogButtonBox::ActionRole);
    buttons->addButton(erase, QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    // The list's rows: the lower ROM (the flash's place 7), ROM 0, then ROMs
    // 1 to 31 without the seventh.
    const auto place = [list] {
        const int row = list->currentRow();
        return row < 0 ? -1 : row == 0 ? tuxape::Xmem::kLowerPlace : row <= tuxape::Xmem::kLowerPlace ? row - 1 : row;
    };
    const auto shown = [this, list, load, erase] {
        const int row = list->currentRow();
        list->clear();
        list->addItems(xmemRoms());
        list->setCurrentRow(row);
        load->setEnabled(row >= 0);
        erase->setEnabled(row >= 0);
    };
    connect(list, &QListWidget::currentRowChanged, &window, [load, erase](int row) {
        load->setEnabled(row >= 0);
        erase->setEnabled(row >= 0);
    });
    connect(load, &QPushButton::clicked, &window, [this, &window, place, shown] {
        const QString own = QDir::cleanPath(QString::fromStdString(tuxape::userRomDir().string()));
        const QString romDir = QDir::cleanPath(QString::fromStdString(tuxape::defaultRomDir().string()));
        const bool again = !romFolder_.isEmpty() && QDir(romFolder_).exists();
        const QString file = QFileDialog::getOpenFileName(&window, tr("Load ROM File"),
                                                          again ? romFolder_ : QDir(own).exists() ? own : romDir,
                                                          tr("ROM files (*.rom *.ROM);;All files (*)"));
        if (file.isEmpty())
            return;
        romFolder_ = QFileInfo(file).absolutePath();
        if (!loadXmemRom(place(), file))
            QMessageBox::warning(&window, window.windowTitle(), tr("Cannot read %1.").arg(QDir::toNativeSeparators(file)));
        shown();
    });
    connect(erase, &QPushButton::clicked, &window, [this, place, shown] {
        eraseXmemRom(place());
        shown();
    });
    load->setEnabled(false);
    erase->setEnabled(false);
    auto* layout = new QVBoxLayout(&window);
    layout->addWidget(about);
    layout->addWidget(list, 1);
    layout->addWidget(buttons);
    window.resize(420, 560);
    window.exec();
}

void SetupDialog::setDandanatorFile(const QString& file)
{
    dandanatorFile_ = file;
    dandanatorLabel_->setText(file.isEmpty() ? tr("(no cartridge: the machine starts on its own ROMs)") : QDir::toNativeSeparators(file));
    dandanatorLabel_->setToolTip(QDir::toNativeSeparators(file));
}

tuxape::Dandanator::Boot SetupDialog::dandanatorBoot() const
{
    if (dandanatorBoot_[1]->isChecked())
        return tuxape::Dandanator::Boot::Slot31;
    if (dandanatorBoot_[2]->isChecked())
        return tuxape::Dandanator::Boot::Machine;
    return tuxape::Dandanator::Boot::Cartridge;
}

void SetupDialog::setDandanatorBoot(tuxape::Dandanator::Boot boot)
{
    dandanatorBoot_[static_cast<int>(boot)]->setChecked(true);
}

QStringList SetupDialog::dandanatorSlots() const
{
    std::vector<uint8_t> flash(tuxape::Dandanator::kSize, 0xFF);
    if (const auto file = tuxape::readFile(dandanatorFile_.toStdString()))
        std::copy_n(file->begin(), std::min(file->size(), flash.size()), flash.begin());
    QStringList lines;
    for (int slot = 0; slot < tuxape::Dandanator::kSlots; ++slot) {
        const std::span<const uint8_t> page = std::span<const uint8_t>(flash).subspan(
            static_cast<size_t>(slot) * tuxape::Dandanator::kSlotSize, tuxape::Dandanator::kSlotSize);
        QString what;
        if (std::all_of(page.begin(), page.end(), [](uint8_t b) { return b == 0xFF; })) {
            what = tr("(empty)");
        } else {
            // A ROM's header, when the slot holds one; else its first bytes
            // are a program or data only the cartridge's own code knows.
            const tuxape::Xmem::RomInfo info = tuxape::Xmem::romInfo(page);
            what = info.present && !info.firmware && !info.name.empty()
                       ? tr("ROM %1").arg(QString::fromStdString(info.name).trimmed())
                       : tr("in use");
        }
        lines << tr("Slot %1: %2").arg(slot, 2).arg(what);
    }
    return lines;
}

void SetupDialog::chooseDandanatorFile()
{
    const QString file = QFileDialog::getOpenFileName(this, tr("Dandanator Cartridge"),
                                                      dandanatorFile_.isEmpty() ? QString() : QFileInfo(dandanatorFile_).absolutePath(),
                                                      tr("Dandanator cartridges (*.des *.rom *.bin);;All files (*)"));
    if (!file.isEmpty())
        setDandanatorFile(file);
}

void SetupDialog::showDandanatorSlots()
{
    QDialog window(this);
    window.setObjectName("DandanatorSlots");
    window.setWindowTitle(tr("Dandanator Slots"));
    auto* list = new QListWidget;
    list->setObjectName("lbDandanatorSlots");
    list->addItems(dandanatorSlots());
    auto* about = new QLabel(tr("The 32 slots of 16K of the cartridge's flash memory. The machine sees one in place of "
                                "its memory when a program asks for it, in one of two zones: zone 0 at &0000 or "
                                "&8000, zone 1 at &4000 or &C000. The debugger shows which are in place."));
    about->setWordWrap(true);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &window, &QDialog::reject);
    auto* layout = new QVBoxLayout(&window);
    layout->addWidget(about);
    layout->addWidget(list, 1);
    layout->addWidget(buttons);
    window.resize(420, 560);
    window.exec();
}

void SetupDialog::setXmassDisc(const QString& file)
{
    xmassDisc_ = file;
    xmassFile_->setText(QDir::toNativeSeparators(file));
    xmassFile_->setToolTip(QDir::toNativeSeparators(file));
}

void SetupDialog::setXmemFlash(const QString& file)
{
    // Another file is another card's worth of ROMs: what was put in the
    // first from here does not go with it.
    if (file != xmemFlash_)
        xmemEdits_.clear();
    xmemFlash_ = file;
    xmemFile_->setText(QDir::toNativeSeparators(file));
    xmemFile_->setToolTip(QDir::toNativeSeparators(file));
    // What it holds, for the Memory page's list.
    readXmemPlaces();
}

// A card's own settings are there to be changed while the card is in a
// place. An X-MEM put in without a file for its flash memory gets the
// usual one, beside the settings.
void SetupDialog::updateCards()
{
    bool xmem = false, xmass = false;
    for (int place = 0; place < tuxape::kCardPlaces; ++place) {
        xmem = xmem || card(place) == tuxape::Card::Xmem;
        xmass = xmass || card(place) == tuxape::Card::Xmass;
    }
    xmemBox_->setEnabled(xmem);
    if (xmem && xmemFlash_.isEmpty())
        setXmemFlash(Settings::xmemFlashFile());
    // And an X-MASS its disc.
    xmassBox_->setEnabled(xmass);
    bool dandanator = false;
    for (int place = 0; place < tuxape::kCardPlaces; ++place)
        dandanator = dandanator || card(place) == tuxape::Card::Dandanator;
    dandanatorBox_->setEnabled(dandanator);
    // A card put in opens its frame, one taken out closes it.
    const bool fitted[3] = {xmem, xmass, dandanator};
    for (int which = 0; which < 3; ++which) {
        if (foldFitted_[which] != static_cast<int>(fitted[which]))
            setUnfolded(which, fitted[which]);
        foldFitted_[which] = fitted[which];
    }
    if (xmass && xmassDisc_.isEmpty())
        setXmassDisc(Settings::xmassDiscFile());
    updateTotalRam();
    updateRomOwners();
}

// A card's file may be one that is not there yet: the card then starts
// with nothing in it, and the file is made when it is first written.
QString SetupDialog::chooseCardFile(const QString& title, const QString& now, const QString& kinds)
{
    QFileDialog dialog(this, title, QFileInfo(now).absolutePath(), kinds);
    dialog.setAcceptMode(QFileDialog::AcceptOpen);
    dialog.setFileMode(QFileDialog::AnyFile);
    dialog.selectFile(QFileInfo(now).fileName());
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty())
        return {};
    return dialog.selectedFiles().first();
}

void SetupDialog::chooseXmemFlash()
{
    const QString file = chooseCardFile(tr("X-MEM Flash Memory"), xmemFlash_.isEmpty() ? Settings::xmemFlashFile() : xmemFlash_,
                                        tr("Flash memory (*.flash *.rom *.bin);;All files (*)"));
    if (!file.isEmpty())
        setXmemFlash(file);
}

void SetupDialog::chooseXmassDisc()
{
    const QString file = chooseCardFile(tr("X-MASS Disc"), xmassDisc_.isEmpty() ? Settings::xmassDiscFile() : xmassDisc_,
                                        tr("Disc images (*.img *.ima *.dsk *.bin);;All files (*)"));
    if (!file.isEmpty())
        setXmassDisc(file);
}

// ---- Plugins: TuxAPE's own page -----------------------------------------

QWidget* SetupDialog::createPluginsPage()
{
    auto* page = new QWidget;

    auto* listBox = new QGroupBox(tr("Installed Plugins"));
    pluginList_ = new QTreeWidget;
    pluginList_->setObjectName("lvPlugins");
    pluginList_->setRootIsDecorated(false);
    pluginList_->setUniformRowHeights(true);
    pluginList_->setHeaderLabels({tr("On"), tr("Plugin"), tr("Version"), tr("From")});
    pluginList_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    pluginList_->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    pluginList_->header()->setStretchLastSection(false);
    connect(pluginList_, &QTreeWidget::currentItemChanged, this, [this] { showPluginInfo(); });
    // A box ticked or not is a setting like the others: it waits for OK.
    connect(pluginList_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        const QString id = item->data(0, Qt::UserRole).toString();
        disabledPlugins_.removeAll(id);
        if (item->checkState(0) != Qt::Checked)
            disabledPlugins_ << id;
        showPluginInfo();
    });

    installPlugin_ = new QPushButton(tr("Install from ZIP..."));
    installPlugin_->setObjectName("bInstallPlugin");
    connect(installPlugin_, &QPushButton::clicked, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, tr("Install Plugin"), QString(),
                                                          tr("Plugins (*.zip);;All files (*)"));
        if (!path.isEmpty())
            askInstallPlugin(path);
    });
    removePlugin_ = new QPushButton(tr("Remove"));
    removePlugin_->setObjectName("bRemovePlugin");
    connect(removePlugin_, &QPushButton::clicked, this, [this] {
        const PluginInfo* info = plugins_ ? plugins_->plugin(selectedPlugin()) : nullptr;
        if (!info)
            return;
        const QString name = info->name;
        if (QMessageBox::question(this, windowTitle(),
                                  tr("Remove %1?\n\nIts folder is deleted:\n%2")
                                      .arg(name, QDir::toNativeSeparators(info->folder)))
            != QMessageBox::Yes)
            return;
        QString error;
        if (!removePlugin(selectedPlugin(), &error))
            QMessageBox::warning(this, windowTitle(), tr("%1 could not be removed: %2.").arg(name, error));
    });
    // A plugin put in the folder by hand, or one whose author is not
    // trusted, waits for the user's word.
    letInPlugin_ = new QPushButton(tr("Let In..."));
    letInPlugin_->setObjectName("bLetInPlugin");
    letInPlugin_->setToolTip(tr("Lets in the plugin chosen, which is not signed by an author TuxAPE trusts"));
    connect(letInPlugin_, &QPushButton::clicked, this, [this] {
        const PluginInfo* info = plugins_ ? plugins_->plugin(selectedPlugin()) : nullptr;
        if (info && info->waitsForConsent && askConsent(*info, QString(), false))
            letIn(*info);
    });
    auto* openFolder = new QPushButton(tr("Open Plugins Folder"));
    openFolder->setObjectName("bPluginFolder");
    connect(openFolder, &QPushButton::clicked, this, [] {
        const QString folder = PluginManager::folder();
        if (!folder.isEmpty() && QDir().mkpath(folder))
            QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
    });
    auto* hint = new QLabel(tr("A plugin's .zip file dropped on this page is installed too. "
                               "One installed over an older version replaces it."));
    hint->setWordWrap(true);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(installPlugin_);
    buttons->addWidget(removePlugin_);
    buttons->addWidget(letInPlugin_);
    buttons->addStretch(1);
    buttons->addWidget(openFolder);
    auto* listLayout = new QVBoxLayout(listBox);
    listLayout->addWidget(pluginList_, 1);
    listLayout->addLayout(buttons);
    listLayout->addWidget(hint);

    pluginBox_ = new QGroupBox;
    pluginBox_->setObjectName("gbPlugin");
    pluginInfo_ = new QLabel;
    pluginInfo_->setObjectName("lPluginInfo");
    pluginInfo_->setWordWrap(true);
    pluginInfo_->setTextFormat(Qt::RichText);
    pluginInfo_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pluginInfo_->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    auto* infoLayout = new QVBoxLayout(pluginBox_);
    infoLayout->addWidget(pluginInfo_);

    auto* layout = new QVBoxLayout(page);
    layout->addWidget(listBox, 1);
    layout->addWidget(pluginBox_);
    fillPlugins();
    return page;
}

void SetupDialog::setPlugins(PluginManager* plugins)
{
    if (plugins_)
        disconnect(plugins_, nullptr, this, nullptr);
    plugins_ = plugins;
    if (plugins_)
        connect(plugins_, &PluginManager::changed, this, &SetupDialog::fillPlugins);
    fillPlugins();
}

QString SetupDialog::selectedPlugin() const
{
    const QTreeWidgetItem* item = pluginList_->currentItem();
    return item ? item->data(0, Qt::UserRole).toString() : QString();
}

void SetupDialog::selectPlugin(const QString& id)
{
    for (int row = 0; row < pluginList_->topLevelItemCount(); ++row)
        if (pluginList_->topLevelItem(row)->data(0, Qt::UserRole).toString() == id)
            pluginList_->setCurrentItem(pluginList_->topLevelItem(row));
}

void SetupDialog::fillPlugins()
{
    const QString chosen = selectedPlugin();
    {
        const QSignalBlocker blocker(pluginList_);
        pluginList_->clear();
        if (plugins_) {
            for (const PluginInfo& info : plugins_->plugins()) {
                auto* item = new QTreeWidgetItem(pluginList_, {QString(), info.name, info.version, info.author});
                item->setData(0, Qt::UserRole, info.id);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
                item->setCheckState(0, disabledPlugins_.contains(info.id) ? Qt::Unchecked : Qt::Checked);
                if (info.id == chosen)
                    pluginList_->setCurrentItem(item);
            }
        }
        if (!pluginList_->currentItem() && pluginList_->topLevelItemCount() > 0)
            pluginList_->setCurrentItem(pluginList_->topLevelItem(0));
    }
    installPlugin_->setEnabled(plugins_ != nullptr);
    showPluginInfo();
}

void SetupDialog::showPluginInfo()
{
    const PluginInfo* info = plugins_ ? plugins_->plugin(selectedPlugin()) : nullptr;
    removePlugin_->setEnabled(info != nullptr);
    letInPlugin_->setEnabled(info && info->waitsForConsent);
    if (!info) {
        pluginBox_->setTitle(tr("No Plugin"));
        pluginInfo_->setText(plugins_ ? tr("A plugin comes as a .zip file. Install from ZIP unpacks it into the plugins "
                                           "folder, where one can also be put by hand:<br>%1")
                                            .arg(QDir::toNativeSeparators(PluginManager::folder()).toHtmlEscaped())
                                      : QString());
        return;
    }
    QString status;
    if (!info->problem.isEmpty())
        status = tr("Cannot be used: %1.").arg(info->problem);
    else if (disabledPlugins_.contains(info->id))
        status = info->loaded ? tr("Loaded. It is unloaded at OK: its box is not ticked.")
                              : tr("Not loaded: its box is not ticked.");
    else if (info->loaded)
        status = tr("Loaded. It is in the Plugins menu.");
    else
        status = plugins_->started() ? tr("Loaded at OK.") : tr("Loaded when TuxAPE starts.");
    const auto row = [](const QString& label, const QString& value) {
        return value.isEmpty() ? QString()
                               : QString("<tr><td>%1&nbsp;&nbsp;</td><td>%2</td></tr>").arg(label, value.toHtmlEscaped());
    };
    pluginBox_->setTitle(info->name);
    pluginInfo_->setText(
        (info->description.isEmpty() ? QString() : "<p>" + info->description.toHtmlEscaped() + "</p>") + "<table>"
        + row(tr("Status"), status) + row(tr("Signed"), signatureText(*info)) + row(tr("Licence"), info->licence)
        + row(tr("Needs"), tr("TuxAPE plugin API %1").arg(info->api))
        + row(tr("Installed in"), QDir::toNativeSeparators(info->folder)) + "</table>");
}

bool SetupDialog::installPlugin(const QString& archive, QString* error)
{
    if (!plugins_)
        return false;
    const auto info = PluginManager::inspect(archive, error);
    if (!info || !plugins_->install(archive, error))
        return false;
    selectPlugin(info->id);
    return true;
}

bool SetupDialog::removePlugin(const QString& id, QString* error)
{
    if (!plugins_ || !plugins_->remove(id, error))
        return false;
    disabledPlugins_.removeAll(id);
    return true;
}

QString SetupDialog::signatureText(const PluginInfo& info) const
{
    const QString key = info.signerKey.isEmpty() ? QString() : pluginsign::fingerprint(info.signerKey);
    switch (info.seal) {
    case PluginInfo::Seal::Trusted:
        return tr("by %1, an author TuxAPE trusts (key %2)").arg(info.signer, key);
    case PluginInfo::Seal::Unknown:
        return info.allowed ? tr("by %1 (key %2), an author you have not said to trust; you let this version in")
                                  .arg(info.signer, key)
                            : tr("by %1 (key %2), an author you have not said to trust").arg(info.signer, key);
    case PluginInfo::Seal::Broken:
        return tr("its signature does not match its files: they were changed after it was made");
    case PluginInfo::Seal::Unsigned:
        break;
    }
    return info.allowed ? tr("not signed; you let this version in") : tr("not signed");
}

bool SetupDialog::askConsent(const PluginInfo& info, const QString& file, bool installing)
{
    const bool signedByUnknown = info.seal == PluginInfo::Seal::Unknown;
    QMessageBox box(QMessageBox::Warning, installing ? tr("Install Plugin") : tr("Let In Plugin"),
                    installing ? tr("Install %1 %2?").arg(info.name, info.version)
                               : tr("Let %1 %2 in?").arg(info.name, info.version),
                    QMessageBox::NoButton, this);
    const QString where = installing ? QDir::toNativeSeparators(PluginManager::folder() + '/' + info.id)
                                     : QDir::toNativeSeparators(info.folder);
    const QString about = (file.isEmpty() ? QString() : file + "\n\n")
                          + tr("Licence: %1\nMade for: %2\nIn: %3")
                                .arg(info.licence.isEmpty() ? tr("not said") : info.licence, info.platforms.join(", "), where);
    const QString warning =
        signedByUnknown
            ? tr("It is signed by %1, with the key %2. TuxAPE has not been told to trust this author. A plugin is a "
                 "program: it can do on this computer all that TuxAPE can. Trust them only if you know them, and the "
                 "key is theirs: they can tell you its fingerprint. Their plugins are let in from then on.")
                  .arg(info.signer, pluginsign::fingerprint(info.signerKey))
            : tr("It is not signed: nothing tells who made it, nor that it is still as they made it. A plugin is a "
                 "program: it can do on this computer all that TuxAPE can. Let it in only if you trust where it "
                 "comes from. A later version will be asked about again.");
    box.setInformativeText(about + "\n\n" + warning);
    QPushButton* agree = box.addButton(signedByUnknown ? (installing ? tr("Trust %1 and Install").arg(info.signer)
                                                                     : tr("Trust %1").arg(info.signer))
                                                       : (installing ? tr("Install Anyway") : tr("Let In Anyway")),
                                       QMessageBox::AcceptRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == agree;
}

void SetupDialog::letIn(const PluginInfo& info)
{
    if (!plugins_)
        return;
    if (info.seal == PluginInfo::Seal::Unknown)
        plugins_->trustAuthor({info.signer, info.signerKey});
    else if (info.seal == PluginInfo::Seal::Unsigned)
        plugins_->allow(info.id, info.digest);
}

void SetupDialog::askInstallPlugin(const QString& archive)
{
    const QString file = QFileInfo(archive).fileName();
    QString error;
    const auto info = plugins_ ? plugins_->check(archive, &error) : std::nullopt;
    // What cannot be used, or has been changed since it was signed, is not
    // installed.
    if (!info || (!info->problem.isEmpty() && !info->waitsForConsent)) {
        QMessageBox::warning(this, windowTitle(),
                             tr("%1 cannot be installed: %2.").arg(file, info ? info->problem : error));
        return;
    }
    if (info->waitsForConsent) {
        if (!askConsent(*info, file, true))
            return;
        letIn(*info);
    } else {
        // Signed by an author TuxAPE trusts: said, and asked once.
        QMessageBox box(QMessageBox::Question, tr("Install Plugin"), tr("Install %1 %2?").arg(info->name, info->version),
                        QMessageBox::NoButton, this);
        box.setInformativeText(tr("%1\n\nSigned %2.\nLicence: %3\nMade for: %4\nGoes into: %5")
                                   .arg(file, signatureText(*info), info->licence.isEmpty() ? tr("not said") : info->licence,
                                        info->platforms.join(", "),
                                        QDir::toNativeSeparators(PluginManager::folder() + '/' + info->id)));
        QPushButton* install = box.addButton(tr("Install"), QMessageBox::AcceptRole);
        box.addButton(QMessageBox::Cancel);
        box.setDefaultButton(install);
        box.exec();
        if (box.clickedButton() != install)
            return;
    }
    if (!installPlugin(archive, &error)) {
        QMessageBox::warning(this, windowTitle(), tr("%1 could not be installed: %2.").arg(file, error));
        return;
    }
    // Installed, it may still not have loaded: its library says why.
    const PluginInfo* installed = plugins_->plugin(info->id);
    if (installed && !installed->problem.isEmpty())
        QMessageBox::warning(this, windowTitle(),
                             tr("%1 is installed but cannot be used: %2.").arg(installed->name, installed->problem));
}

void SetupDialog::dragEnterEvent(QDragEnterEvent* event)
{
    if (plugins_ && tabs_->currentIndex() == Plugins && event->mimeData()->hasUrls())
        event->acceptProposedAction();
}

void SetupDialog::dropEvent(QDropEvent* event)
{
    for (const QUrl& url : event->mimeData()->urls())
        if (url.isLocalFile() && url.toLocalFile().endsWith(".zip", Qt::CaseInsensitive))
            askInstallPlugin(url.toLocalFile());
    event->acceptProposedAction();
}

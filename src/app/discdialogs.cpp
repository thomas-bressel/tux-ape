#include "discdialogs.h"

#include "help.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QTabBar>
#include <QTimer>
#include <QVBoxLayout>

#include "discmanager.h"
#include "gotekpanel.h"

FormatDialog::FormatDialog(QWidget* parent)
    : QDialog(parent)
{
    setWindowTitle(tr("Format Disc Image"));

    format_ = new QComboBox(this);
    for (const tuxape::DiscFormat& format : tuxape::discFormats())
        format_->addItem(QString::fromLatin1(format.name));
    format_->setCurrentText(QString::fromLatin1(tuxape::defaultDiscFormat().name));
    clear_ = new QCheckBox(tr("Clear unused tracks"), this);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::Help, this);
    wireHelp(buttons->button(QDialogButtonBox::Help));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* form = new QFormLayout;
    form->addRow(tr("Format:"), format_);
    form->addRow(QString(), clear_);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(form);
    layout->addWidget(buttons);
}

const tuxape::DiscFormat& FormatDialog::format() const
{
    return tuxape::discFormats()[static_cast<size_t>(format_->currentIndex())];
}

bool FormatDialog::clearUnused() const
{
    return clear_->isChecked();
}

DriveSetupDialog::DriveSetupDialog(DiscManager* discs, QWidget* parent)
    : QDialog(parent)
    , discs_(discs)
{
    setWindowTitle(tr("TuxAPE - Drive Setup"));

    // ---- the drive page, shared by the A: and B: tabs ----
    tabs_ = new QTabBar(this);
    tabs_->addTab(tr("&A:"));
    tabs_->addTab(tr("&B:"));
    if (discs_->fourDrives()) {
        tabs_->addTab(tr("&C:"));
        tabs_->addTab(tr("&D:"));
    }

    auto* page = new QFrame(this);
    page->setFrameShape(QFrame::StyledPanel);

    none_ = new QRadioButton(tr("None"), page);
    auto* floppyA = new QRadioButton(tr("Floppy A:"), page);
    auto* floppyB = new QRadioButton(tr("Floppy B:"), page);
    diskFile_ = new QRadioButton(tr("Disk File"), page);
    // A Gotek with HxC's firmware and its USB key, in place of the drive.
    gotek_ = new QRadioButton(tr("&Gotek (HxC)"), page);
    gotek_->setObjectName("rGotek");
    // Real floppy drives are not supported.
    floppyA->setEnabled(false);
    floppyB->setEnabled(false);
    auto* source = new QHBoxLayout;
    source->addWidget(none_);
    source->addWidget(floppyA);
    source->addWidget(floppyB);
    source->addWidget(diskFile_);
    source->addWidget(gotek_);
    source->addStretch(1);

    gotekBox_ = new QFrame(page);
    gotekBox_->setObjectName("gotekBox");
    auto* gotekLayout = new QVBoxLayout(gotekBox_);
    gotekLayout->setContentsMargins(0, 4, 0, 4);
    gotekKey_ = new QLabel(gotekBox_);
    gotekKey_->setWordWrap(true);
    gotekKey_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    auto* chooseKey = new QPushButton(tr("USB &Key..."), gotekBox_);
    chooseKey->setObjectName("bGotekKey");
    chooseKey->setToolTip(tr("The folder that stands for the Gotek's USB key: its disc images (HFE or DSK), "
                             "and with the HxC Manager AUTOBOOT.HFE and HXCSDFE.CFG"));
    auto* keyRow = new QHBoxLayout;
    keyRow->addWidget(gotekKey_, 1);
    keyRow->addWidget(chooseKey);
    gotekPanel_ = new GotekPanel(gotekBox_);
    gotekImage_ = new QLabel(gotekBox_);
    gotekImage_->setWordWrap(true);
    auto* panelRow = new QHBoxLayout;
    panelRow->addWidget(gotekPanel_);
    panelRow->addWidget(gotekImage_, 1);
    gotekLayout->addLayout(keyRow);
    gotekLayout->addLayout(panelRow);

    // The format only matters for real floppies, whose layout cannot be
    // detected.
    auto* format = new QComboBox(page);
    for (const tuxape::DiscFormat& f : tuxape::discFormats())
        format->addItem(QString::fromLatin1(f.name));
    format->setCurrentText(QString::fromLatin1(tuxape::defaultDiscFormat().name));
    format->setEnabled(false);
    auto* open = new QPushButton(tr("&Open"), page);
    auto* formatRow = new QHBoxLayout;
    formatRow->addWidget(new QLabel(tr("Format:"), page));
    formatRow->addWidget(format, 1);
    formatRow->addWidget(open);

    description_ = new QLabel(page);
    description_->setWordWrap(true);
    description_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    description_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    description_->setMinimumHeight(fontMetrics().lineSpacing() * 4);

    singleSided_ = new QCheckBox(tr("Allow &Single-sided read"), page);
    temporaryWrites_ = new QCheckBox(tr("Allow Temporary &Writes"), page);
    promptToSave_ = new QCheckBox(tr("&Prompt to Save Changes"), page);
    edit_ = new QPushButton(tr("&Edit"), page);
    edit_->setObjectName("bEdit");
    flip_ = new QPushButton(tr("&Flip"), page);

    auto* options = new QVBoxLayout;
    options->addWidget(singleSided_);
    options->addWidget(temporaryWrites_);
    options->addWidget(promptToSave_);
    auto* pageButtons = new QVBoxLayout;
    pageButtons->addWidget(edit_);
    pageButtons->addWidget(flip_);
    pageButtons->addStretch(1);
    auto* bottom = new QHBoxLayout;
    bottom->addLayout(options, 1);
    bottom->addLayout(pageButtons);

    auto* pageLayout = new QVBoxLayout(page);
    pageLayout->addLayout(source);
    pageLayout->addLayout(formatRow);
    pageLayout->addWidget(gotekBox_);
    pageLayout->addWidget(new QLabel(tr("Information:"), page));
    pageLayout->addWidget(description_, 1);
    pageLayout->addLayout(bottom);

    auto* left = new QVBoxLayout;
    left->setSpacing(0);
    left->addWidget(tabs_);
    left->addWidget(page, 1);

    // ---- the buttons down the right-hand side ----
    auto* ok = new QPushButton(tr("&OK"), this);
    ok->setDefault(true);
    auto* cancel = new QPushButton(tr("&Cancel"), this);
    auto* help = new QPushButton(tr("&Help"), this);
    help->setObjectName("bHelp");
    wireHelp(help);
    auto* swap = new QPushButton(tr("&Swap"), this);
    auto* right = new QVBoxLayout;
    right->addWidget(ok);
    right->addWidget(cancel);
    right->addWidget(help);
    right->addStretch(1);
    right->addWidget(swap);

    auto* layout = new QHBoxLayout(this);
    layout->addLayout(left, 1);
    layout->addLayout(right);
    resize(470, sizeHint().height());

    // ---- behaviour ----
    for (int d = 0; d < DiscManager::kDrives; ++d)
        singleSidedChoice_[d] = discs_->singleSidedRead(d);
    temporaryWrites_->setChecked(discs_->allowTemporaryWrites());
    promptToSave_->setChecked(discs_->promptToSave());

    connect(tabs_, &QTabBar::currentChanged, this, &DriveSetupDialog::refresh);
    connect(discs_, &DiscManager::changed, this, &DriveSetupDialog::refresh);
    connect(singleSided_, &QCheckBox::toggled, this, [this](bool on) { singleSidedChoice_[drive()] = on; });
    connect(open, &QPushButton::clicked, this, [this] { emit openRequested(drive()); });
    connect(none_, &QRadioButton::clicked, this, [this] {
        emit removeRequested(drive());
        refresh();  // the owner may have declined
    });
    connect(gotek_, &QRadioButton::clicked, this, [this] {
        emit gotekRequested(drive());
        refresh();  // the owner may have declined
    });
    connect(chooseKey, &QPushButton::clicked, this, [this] { emit gotekKeyRequested(); });
    connect(gotekPanel_, &GotekPanel::pressed, this, [this](int buttons) { emit gotekPressed(buttons); });
    // What the Gotek shows changes as the machine uses it.
    auto* watch = new QTimer(this);
    connect(watch, &QTimer::timeout, this, &DriveSetupDialog::refreshGotek);
    watch->start(200);
    connect(flip_, &QPushButton::clicked, this, [this] { emit flipRequested(drive()); });
    connect(edit_, &QPushButton::clicked, this, [this] { emit editRequested(drive()); });
    connect(swap, &QPushButton::clicked, this, &DriveSetupDialog::swapRequested);
    connect(ok, &QPushButton::clicked, this, &DriveSetupDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &DriveSetupDialog::reject);

    refresh();
}

int DriveSetupDialog::drive() const
{
    return tabs_->currentIndex();
}

void DriveSetupDialog::refresh()
{
    const DiscManager::Info info = discs_->info(drive());
    const bool gotek = discs_->gotekDrive() == drive();
    // The three choose by hand, the radio buttons being shown as the drive
    // is, not as they were clicked.
    none_->setAutoExclusive(false);
    diskFile_->setAutoExclusive(false);
    gotek_->setAutoExclusive(false);
    none_->setChecked(!gotek && !info.present);
    diskFile_->setChecked(!gotek && info.present);
    gotek_->setChecked(gotek);
    none_->setAutoExclusive(true);
    diskFile_->setAutoExclusive(true);
    gotek_->setAutoExclusive(true);
    diskFile_->setEnabled(!gotek && info.present);
    singleSided_->setChecked(singleSidedChoice_[drive()]);
    edit_->setEnabled(info.present && !gotek);
    flip_->setEnabled(!gotek);
    gotekBox_->setVisible(gotek);
    refreshGotek();

    if (gotek && !info.present) {
        description_->setText(tr("The Gotek serves no image: choose its USB key, or an image with its buttons"));
        return;
    }
    if (!info.present) {
        description_->setText(tr("No disk selected for drive"));
        return;
    }
    QString text = info.path.isEmpty() ? tr("(not saved to a file)") : QDir::toNativeSeparators(info.path);
    text += QLatin1Char('\n') + info.description;
    if (info.readOnly)
        text += QLatin1Char('\n') + tr("Read only");
    description_->setText(text);
}

void DriveSetupDialog::refreshGotek()
{
    if (discs_->gotekDrive() != drive())
        return;
    const DiscManager::GotekState state = discs_->gotekState();
    const QString key = discs_->gotekKey();
    gotekKey_->setText(state.keyIn ? tr("USB key: %1").arg(QDir::toNativeSeparators(key))
                                   : tr("No USB key in the Gotek"));
    QString image;
    if (!state.keyIn)
        image = tr("No key");
    else if (state.directAccess)
        image = tr("Direct access: a program on the CPC is reading the key (track 255)");
    else if (state.image.isEmpty())
        image = tr("Slot %1 of %2: no image").arg(state.slot).arg(state.slotCount);
    else
        image = tr("Slot %1 of %2: %3").arg(state.slot).arg(state.slotCount).arg(state.image);
    gotekImage_->setText(image);
    gotekPanel_->setState(state.digits, image);
}

void DriveSetupDialog::accept()
{
    for (int d = 0; d < DiscManager::kDrives; ++d)
        discs_->setSingleSidedRead(d, singleSidedChoice_[d]);
    discs_->setAllowTemporaryWrites(temporaryWrites_->isChecked());
    discs_->setPromptToSave(promptToSave_->isChecked());
    QDialog::accept();
}

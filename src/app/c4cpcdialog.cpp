#include "c4cpcdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include "core/cpc.h"
#include "emulator.h"
#include "help.h"

C4cpcDialog::C4cpcDialog(Emulator* emulator, QWidget* parent)
    : QDialog(parent)
    , emulator_(emulator)
{
    setWindowTitle(tr("TuxAPE - C4CPC"));

    fitted_ = new QCheckBox(tr("C4CPC in the &cartridge port"), this);
    fitted_->setObjectName("cC4cpc");
    fitted_->setToolTip(tr("A cartridge with 512K of RAM, filled from its micro SD card: the machine becomes a "
                           "Plus, and starts on the cartridge its switches choose"));

    card_ = new QLabel(this);
    card_->setWordWrap(true);
    card_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    chooseCard_ = new QPushButton(tr("Micro SD &Card..."), this);
    chooseCard_->setObjectName("bC4cpcCard");
    chooseCard_->setToolTip(tr("The folder that stands for its micro SD card: _C4CPC/0 to _C4CPC/F, one cartridge "
                               "(CPR or BIN) in each"));
    auto* cardRow = new QHBoxLayout;
    cardRow->addWidget(card_, 1);
    cardRow->addWidget(chooseCard_);

    // The switches, as on the board: 1 to 4, on when ticked.
    auto* block = new QFrame(this);
    block->setFrameShape(QFrame::StyledPanel);
    auto* blockRow = new QHBoxLayout(block);
    blockRow->addWidget(new QLabel(tr("ON"), block));
    for (int n = 0; n < 4; ++n) {
        switches_[n] = new QCheckBox(QString::number(n + 1), block);
        switches_[n]->setObjectName(QStringLiteral("cC4cpcSwitch%1").arg(n + 1));
        switches_[n]->setToolTip(tr("Switch %1: %2 to the slot's number").arg(n + 1).arg(1 << n));
        blockRow->addWidget(switches_[n]);
    }
    slot_ = new QLabel(this);
    slot_->setWordWrap(true);
    auto* switchRow = new QHBoxLayout;
    switchRow->addWidget(block);
    switchRow->addWidget(slot_, 1);

    loaded_ = new QLabel(this);
    loaded_->setWordWrap(true);

    reset_ = new QPushButton(tr("&Reset"), this);
    reset_->setObjectName("bC4cpcReset");
    reset_->setToolTip(tr("The C4CPC's reset button: the cartridge its switches choose is loaded, the machine "
                          "starts on it"));
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close | QDialogButtonBox::Help, this);
    buttons->addButton(reset_, QDialogButtonBox::ActionRole);
    wireHelp(buttons->button(QDialogButtonBox::Help));
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

    auto* form = new QFormLayout;
    form->addRow(tr("Micro SD card:"), cardRow);
    form->addRow(tr("Switches:"), switchRow);
    form->addRow(tr("Loaded:"), loaded_);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(fitted_);
    layout->addLayout(form);
    layout->addWidget(new QLabel(tr("The switches are read at power on and by Reset, as on the cartridge."), this));
    layout->addWidget(buttons);

    connect(fitted_, &QCheckBox::toggled, this, [this] { send(); });
    for (QCheckBox* box : switches_)
        connect(box, &QCheckBox::toggled, this, [this] { send(); });
    connect(chooseCard_, &QPushButton::clicked, this, &C4cpcDialog::chooseCard);
    connect(reset_, &QPushButton::clicked, this, &C4cpcDialog::resetPressed);
    // What it loaded changes as its menu is used.
    auto* watch = new QTimer(this);
    connect(watch, &QTimer::timeout, this, &C4cpcDialog::refresh);
    watch->start(500);
    refresh();
}

int C4cpcDialog::switchValue() const
{
    int value = 0;
    for (int n = 0; n < 4; ++n)
        value |= switches_[n]->isChecked() ? 1 << n : 0;
    return value;
}

void C4cpcDialog::send()
{
    if (refreshing_)
        return;
    emit changed(fitted_->isChecked(), card_->property("path").toString(), switchValue());
    refresh();
}

void C4cpcDialog::refresh()
{
    const tuxape::MachineConfig machine = emulator_->machine();
    struct Seen {
        bool fitted = false;
        QString slotFile, loaded;
    };
    const Seen seen = emulator_->withMachine([&](tuxape::Cpc& cpc) {
        Seen out;
        if (tuxape::C4cpc* c4cpc = cpc.c4cpc()) {
            out.fitted = true;
            out.slotFile = QString::fromStdString(c4cpc->slotFile(machine.c4cpcSwitches).filename().string());
            out.loaded = QString::fromStdString(c4cpc->loaded());
        }
        return out;
    });
    refreshing_ = true;
    fitted_->setChecked(machine.c4cpc && machine.isPlus());
    const QString card = QString::fromStdString(machine.c4cpcCard);
    card_->setProperty("path", card);
    card_->setText(card.isEmpty() ? tr("No card") : QDir::toNativeSeparators(card));
    for (int n = 0; n < 4; ++n)
        switches_[n]->setChecked(machine.c4cpcSwitches & (1 << n));
    refreshing_ = false;
    const QString slot = QString::number(machine.c4cpcSwitches, 16).toUpper();
    slot_->setText(!seen.fitted ? tr("Slot %1").arg(slot)
                   : seen.slotFile.isEmpty() ? tr("Slot %1: no cartridge in _C4CPC/%1").arg(slot)
                                             : tr("Slot %1: %2").arg(slot, seen.slotFile));
    loaded_->setText(!seen.fitted ? tr("(not in the port)") : seen.loaded.isEmpty() ? tr("nothing") : seen.loaded);
    reset_->setEnabled(seen.fitted);
}

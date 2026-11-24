#include "fdcdialog.h"

#include <QApplication>
#include <QClipboard>
#include <QFontDatabase>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include "contrast.h"
#include "core/cpc.h"
#include "emulator.h"

namespace {

using tuxape::Fdc;

QString hex2(unsigned value)
{
    return QString("%1").arg(value & 0xFF, 2, 16, QLatin1Char('0')).toUpper();
}

QString bytes(const uint8_t* data, int count)
{
    QStringList out;
    for (int i = 0; i < count; ++i)
        out << hex2(data[i]);
    return out.join(' ');
}

// Milliseconds with three decimals, from microseconds.
QString ms(int64_t micro)
{
    return QString::number(static_cast<double>(micro) / 1000.0, 'f', 3) + " ms";
}

// A command's bytes, five to a line.
QString fieldLines(const QStringList& parts)
{
    QStringList lines;
    for (qsizetype i = 0; i < parts.size(); i += 5)
        lines << parts.mid(i, 5).join("  ");
    return lines.join('\n');
}

bool isReadWrite(uint8_t first)
{
    switch (first & 0x1F) {
    case 2: case 5: case 6: case 9: case 12: case 13: case 17: case 25: case 29:
        return true;
    default:
        return false;
    }
}

}  // namespace

QString FdcDialog::commandName(uint8_t first)
{
    switch (first & 0x1F) {
    case 2: return tr("Read Track (Read Diagnostic)");
    case 3: return tr("Specify");
    case 4: return tr("Sense Drive");
    case 5: return tr("Write Data");
    case 6: return tr("Read Data");
    case 7: return tr("Recalibrate");
    case 8: return tr("Sense Interrupt");
    case 9: return tr("Write Deleted Data");
    case 10: return tr("Read ID");
    case 12: return tr("Read Deleted Data");
    case 13: return tr("Format Track");
    case 15: return tr("Seek");
    case 17: return tr("Scan Equal");
    case 25: return tr("Scan Low or Equal");
    case 29: return tr("Scan High or Equal");
    default: return tr("Invalid (or Version)");
    }
}

// The names of a command's bytes, as the datasheet gives them.
QStringList FdcDialog::commandFields(uint8_t first, int length)
{
    QStringList names;
    switch (first & 0x1F) {
    case 2: case 5: case 6: case 9: case 12:
        names = {"CMD", "HD/US", "C", "H", "R", "N", "EOT", "GPL", "DTL"};
        break;
    case 17: case 25: case 29:
        names = {"CMD", "HD/US", "C", "H", "R", "N", "EOT", "GPL", "STP"};
        break;
    case 13: names = {"CMD", "HD/US", "N", "SC", "GPL", "D"}; break;
    case 3: names = {"CMD", "SRT/HUT", "HLT/ND"}; break;
    case 15: names = {"CMD", "HD/US", "NCN"}; break;
    case 4: case 7: case 10: names = {"CMD", "HD/US"}; break;
    default: names = {"CMD"}; break;
    }
    while (names.size() < length)
        names << "?";
    return names.mid(0, length);
}

// ST0 to ST3, each set bit by its name.
QString FdcDialog::statusBits(int which, uint8_t value)
{
    static const char* const names[4][8] = {
        {"US0", "US1", "HD", "NR", "EC", "SE", nullptr, nullptr},
        {"MA", "NW", "ND", nullptr, "OR", "DE", nullptr, "EN"},
        {"MD", "BC", "SN", "SH", "WC", "DD", "CM", nullptr},
        {"US0", "US1", "HD", "TS", "T0", "RDY", "WP", "FT"},
    };
    QStringList set;
    if (which == 0) {
        static const char* const codes[4] = {"NT", "AT", "IC", "RC"};
        set << QString("%1").arg(codes[value >> 6]);
    }
    for (int bit = 7; bit >= 0; --bit) {
        if (which == 0 && bit < 3)
            continue;  // the unit and head, said below
        if ((value >> bit & 1) && names[which][bit])
            set << names[which][bit];
    }
    QString text = hex2(value) + "  " + set.join(' ');
    if (which == 0 || which == 3)
        text += "  " + tr("(drive %1, head %2)").arg(value & 3).arg(value >> 2 & 1);
    return text.trimmed();
}

FdcDialog::FdcDialog(Emulator* emulator, QWidget* parent)
    : QDialog(parent)
    , emulator_(emulator)
{
    setObjectName("FdcDialog");
    setWindowTitle(tr("TuxAPE - Disc Controller"));
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    const auto value = [&](const char* name) {
        auto* label = new QLabel;
        label->setObjectName(name);
        label->setFont(fixed);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        return label;
    };

    controller_ = new QLabel;
    controller_->setObjectName("lController");
    controller_->setWordWrap(true);

    // The main status register.
    auto* statusBox = new QGroupBox(tr("Main Status Register (&&FB7E)"));
    auto* statusGrid = new QGridLayout(statusBox);
    status_ = value("lStatus");
    statusGrid->addWidget(status_, 0, 0);
    static const char* const bitNames[8] = {"RQM", "DIO", "EXM", "CB", "D3B", "D2B", "D1B", "D0B"};
    static const char* const bitHints[8] = {
        QT_TR_NOOP("Request for master: the data register is ready"),
        QT_TR_NOOP("Data input/output: set, the CPU reads; clear, it writes"),
        QT_TR_NOOP("Execution mode: data bytes are exchanged"),
        QT_TR_NOOP("Controller busy with a command"),
        QT_TR_NOOP("Drive 3 seeking, or its seek not yet sensed"),
        QT_TR_NOOP("Drive 2 seeking, or its seek not yet sensed"),
        QT_TR_NOOP("Drive 1 seeking, or its seek not yet sensed"),
        QT_TR_NOOP("Drive 0 seeking, or its seek not yet sensed"),
    };
    for (int i = 0; i < 8; ++i) {
        bits_[i] = value(QString("lBit%1").arg(bitNames[i]).toLatin1().constData());
        bits_[i]->setToolTip(tr(bitHints[i]));
        statusGrid->addWidget(bits_[i], 0, i + 1);
    }
    phase_ = value("lPhase");
    phase_->setWordWrap(true);
    statusGrid->addWidget(phase_, 1, 0, 1, 9);
    warning_ = new QLabel;
    warning_->setObjectName("lWarning");
    warning_->setWordWrap(true);
    QFont bold = warning_->font();
    bold.setBold(true);
    warning_->setFont(bold);
    statusGrid->addWidget(warning_, 2, 0, 1, 9);

    // The command and its result, ST0 to ST3.
    auto* commandBox = new QGroupBox(tr("Command"));
    auto* commandGrid = new QGridLayout(commandBox);
    command_ = value("lCommand");
    result_ = value("lResult");
    commandGrid->addWidget(new QLabel(tr("Command:")), 0, 0, Qt::AlignTop);
    commandGrid->addWidget(command_, 0, 1);
    commandGrid->addWidget(new QLabel(tr("Result:")), 1, 0, Qt::AlignTop);
    commandGrid->addWidget(result_, 1, 1);
    for (int i = 0; i < 4; ++i) {
        st_[i] = value(QString("lST%1").arg(i).toLatin1().constData());
        commandGrid->addWidget(new QLabel(QString("ST%1:").arg(i)), 2 + i, 0);
        commandGrid->addWidget(st_[i], 2 + i, 1);
    }
    st_[0]->setToolTip(tr("NT normal, AT abnormal, IC invalid command, RC ready changed; SE seek end, EC equipment check, NR not ready"));
    st_[1]->setToolTip(tr("EN end of cylinder, DE data error (CRC), OR overrun, ND no data, NW not writable, MA missing address mark"));
    st_[2]->setToolTip(tr("CM control mark (deleted data), DD data error in the data field, WC wrong cylinder, SH scan equal hit, SN scan not satisfied, BC bad cylinder, MD missing data address mark"));
    st_[3]->setToolTip(tr("From the last Sense Drive: FT fault, WP write protected, RDY ready, T0 track 0, TS two sides"));
    commandGrid->setColumnStretch(1, 1);

    // The timing.
    auto* timeBox = new QGroupBox(tr("Timing"));
    auto* timeGrid = new QGridLayout(timeBox);
    specify_ = value("lSpecify");
    specify_->setWordWrap(true);
    motor_ = value("lMotor");
    head_ = value("lHead");
    byte_ = value("lByte");
    wait_ = value("lWait");
    const QString rows[5] = {tr("Specify:"), tr("Motor:"), tr("Under the heads:"), tr("Data byte:"), tr("Waiting for:")};
    QLabel* fields[5] = {specify_, motor_, head_, byte_, wait_};
    for (int i = 0; i < 5; ++i) {
        timeGrid->addWidget(new QLabel(rows[i]), i, 0, Qt::AlignTop);
        timeGrid->addWidget(fields[i], i, 1);
    }
    timeGrid->setColumnStretch(1, 1);

    // The drives.
    drives_ = new QTableWidget(2, 7);
    drives_->setObjectName("twDrives");
    drives_->setHorizontalHeaderLabels({tr("Disc"), tr("Head on"), tr("FDC track (PCN)"), tr("Seek"),
                                        tr("Interrupt"), tr("Sector under"), tr("Disc size")});
    drives_->setVerticalHeaderLabels({"A:", "B:"});
    drives_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    drives_->setSelectionMode(QAbstractItemView::NoSelection);
    drives_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    drives_->horizontalHeader()->setStretchLastSection(true);
    drives_->setFont(fixed);

    // The last commands.
    auto* logBox = new QGroupBox(tr("Last Commands (newest first)"));
    auto* logLayout = new QVBoxLayout(logBox);
    log_ = new QTableWidget(0, 6);
    log_->setObjectName("twLog");
    log_->setHorizontalHeaderLabels({tr("Given"), tr("Took"), tr("Command"), tr("Bytes"), tr("Result"), tr("Data")});
    log_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    log_->setSelectionBehavior(QAbstractItemView::SelectRows);
    log_->verticalHeader()->setVisible(false);
    log_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    log_->horizontalHeader()->setStretchLastSection(true);
    log_->setFont(fixed);
    auto* copy = new QPushButton(tr("&Copy"));
    copy->setObjectName("bCopy");
    copy->setToolTip(tr("Copy the commands as text, to paste in a bug report"));
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(logText()); });
    logLayout->addWidget(log_);
    auto* logButtons = new QHBoxLayout;
    logButtons->addStretch(1);
    logButtons->addWidget(copy);
    logLayout->addLayout(logButtons);

    auto* top = new QHBoxLayout;
    auto* left = new QVBoxLayout;
    left->addWidget(statusBox);
    left->addWidget(commandBox);
    left->addStretch(1);
    auto* right = new QVBoxLayout;
    right->addWidget(timeBox);
    right->addStretch(1);
    top->addLayout(left, 1);
    top->addLayout(right, 1);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(controller_);
    layout->addLayout(top);
    layout->addWidget(drives_);
    layout->addWidget(logBox, 1);
    resize(1000, 820);

    // It follows the machine while it runs; when it stops, at once.
    timer_ = new QTimer(this);
    connect(timer_, &QTimer::timeout, this, [this] {
        if (isVisible() && !emulator_->isPaused())
            refresh();
    });
    timer_->start(100);
    connect(emulator_, &Emulator::stopped, this, [this] {
        if (isVisible())
            refresh();
    });
    refresh();
}

void FdcDialog::showEvent(QShowEvent* event)
{
    QDialog::showEvent(event);
    refresh();
}

void FdcDialog::refresh()
{
    struct Seen {
        Fdc::View view;
        std::vector<Fdc::LoggedCommand> log;
        uint64_t now = 0;
        bool fitted = true;
    };
    const tuxape::CpcModel model = emulator_->model();
    const Seen seen = emulator_->withMachine([](tuxape::Cpc& cpc) {
        Seen s;
        s.now = cpc.microseconds();
        s.view = cpc.fdc().view(s.now);
        s.log = cpc.fdc().log();
        s.fitted = cpc.discInterface();
        return s;
    });
    const Fdc::View& v = seen.view;
    now_ = seen.now;
    logged_ = seen.log;

    // The controller fitted.
    const bool plus = model == tuxape::CpcModel::Plus464 || model == tuxape::CpcModel::Plus6128;
    if (!seen.fitted)
        controller_->setText(tr("This machine has no disc controller (a 464 without its DDI-1, or a 464 Plus): what follows is not seen by its programs."));
    else if (plus)
        controller_->setText(tr("6128 Plus: a Zilog Z0765A with a SED9420C data separator, /DACK tied to +5 V. It works as the CPC's does; "
                                "its AMSDOS sends SPECIFY 03 AF 03, the head unloaded after about 474 ms."));
    else
        controller_->setText(tr("CPC: a NEC uPD765AC or AC-2 with an FDC9216 data separator, or a UMC UM8272A with a SED9420C, "
                                "/DACK to +5 V through a resistor. Its AMSDOS sends SPECIFY 03 A1 03, the head unloaded after about 28 ms. "
                                "Only US0 is wired: drives 2 and 3 are A and B."));

    // The main status register.
    status_->setText(hex2(v.status));
    static const char* const bitNames[8] = {"RQM", "DIO", "EXM", "CB", "D3B", "D2B", "D1B", "D0B"};
    for (int i = 0; i < 8; ++i) {
        const bool set = v.status >> (7 - i) & 1;
        // On or off by a mark as well as by the text's weight.
        bits_[i]->setText(QString(set ? "■ %1" : "□ %1").arg(bitNames[i]));
        QFont font = bits_[i]->font();
        font.setBold(set);
        bits_[i]->setFont(font);
    }
    QString phase;
    switch (v.phase) {
    case Fdc::View::Phase::Command:
        phase = v.commandCount == 0 ? tr("Waiting for a command.")
                                    : tr("Taking the parameters of %1: %2 of %3 given.")
                                          .arg(commandName(v.command[0]))
                                          .arg(v.commandCount)
                                          .arg(v.commandLength);
        break;
    case Fdc::View::Phase::Execution:
        switch (v.stage) {
        case Fdc::View::Stage::Search:
            phase = tr("Execution: waiting for sector %1 to come round.").arg(hex2(v.r));
            break;
        case Fdc::View::Stage::Transfer:
            phase = v.reading ? tr("Execution: the CPU reads the data (%1 of %2 bytes).").arg(v.transferred).arg(v.transferLength)
                              : tr("Execution: the CPU writes the data (%1 of %2 bytes).").arg(v.transferred).arg(v.transferLength);
            break;
        case Fdc::View::Stage::ReadId: phase = tr("Execution: waiting for the next ID field."); break;
        case Fdc::View::Stage::FormatIndex: phase = tr("Execution: waiting for the index hole to format."); break;
        case Fdc::View::Stage::FormatIds: phase = tr("Execution: taking the sectors' IDs to format."); break;
        case Fdc::View::Stage::Finish: phase = tr("Execution ended: the result comes next."); break;
        default: phase = tr("Execution."); break;
        }
        break;
    case Fdc::View::Phase::Result:
        phase = tr("Result of %1: %2 of %3 bytes taken.").arg(commandName(v.command[0])).arg(v.resultCount).arg(v.resultLength);
        break;
    }
    phase_->setText(phase);

    // What a routine may trip on.
    QStringList warnings;
    // A seek not yet sensed: still stepping, or its interrupt not taken.
    bool seeksPending = v.status & 0x0F;
    for (const auto& unit : v.units)
        seeksPending = seeksPending || unit.interruptPending;
    if (v.phase == Fdc::View::Phase::Execution && seeksPending && isReadWrite(v.command[0]))
        warnings << tr("Sick mode: a read or write runs while a seek is not yet sensed. The steps pause, "
                       "and the drive may lose its track. Sense Interrupt until no seek is left to sense.");
    if (v.byteAge >= 0 && !v.fast)
        if (v.byteAge > 24)
            warnings << tr("The byte waiting is about to be lost: %1 µs of 32.").arg(v.byteAge);
    if (!v.specified && seen.fitted)
        warnings << tr("SPECIFY not given since the reset: the step rate and head times are the controller's own.");
    QPalette colours = warning_->palette();
    colours.setColor(QPalette::WindowText, readable(QColor(0xB0, 0x20, 0x20), palette().color(QPalette::Window)));
    warning_->setPalette(colours);
    warning_->setText(warnings.isEmpty() ? QString() : "⚠ " + warnings.join("\n⚠ "));
    warning_->setVisible(!warnings.isEmpty());

    // The command and its result.
    if (v.phase == Fdc::View::Phase::Command && v.commandCount == 0 && !logged_.empty()) {
        // Between commands: the last one.
        const Fdc::LoggedCommand& last = logged_.back();
        const QStringList names = commandFields(last.command[0], last.length);
        QStringList parts;
        for (int i = 0; i < last.length; ++i)
            parts << names.value(i) + "=" + hex2(last.command[i]);
        command_->setText(tr("%1 (the last)").arg(commandName(last.command[0])) + "\n" + fieldLines(parts));
        result_->setText(last.resultLength ? bytes(last.result, last.resultLength) : tr("(none: it has no result phase)"));
        if (last.resultLength >= 3) {
            st_[0]->setText(statusBits(0, last.result[0]));
            st_[1]->setText(statusBits(1, last.result[1]));
            st_[2]->setText(statusBits(2, last.result[2]));
        } else if (last.resultLength >= 1 && (last.command[0] & 0x1F) != 4) {
            st_[0]->setText(statusBits(0, last.result[0]));
            st_[1]->setText("-");
            st_[2]->setText("-");
        }
    } else {
        const int given = v.phase == Fdc::View::Phase::Command ? v.commandCount : v.commandLength;
        const QStringList names = commandFields(v.command[0], v.commandLength);
        QStringList parts;
        for (int i = 0; i < v.commandLength; ++i)
            parts << names.value(i) + "=" + (i < given ? hex2(v.command[i]) : QString("--"));
        command_->setText(commandName(v.command[0]) + "\n" + fieldLines(parts));
        if (v.phase == Fdc::View::Phase::Result) {
            QStringList out;
            for (int i = 0; i < v.resultLength; ++i)
                out << (i < v.resultCount ? "[" + hex2(v.result[i]) + "]" : hex2(v.result[i]));
            result_->setText(out.join(' ') + "  " + tr("([taken])"));
        } else {
            result_->setText(tr("(not yet)"));
        }
        st_[0]->setText(statusBits(0, static_cast<uint8_t>(v.st0 | v.head << 2 | v.unit)));
        st_[1]->setText(statusBits(1, v.st1));
        st_[2]->setText(statusBits(2, v.st2));
    }
    st_[3]->setText(v.haveSt3 ? statusBits(3, v.st3) : tr("(no Sense Drive yet)"));

    // The timing.
    if (v.specified) {
        const int srt = v.specify[0] >> 4, hut = v.specify[0] & 15, hlt = v.specify[1] >> 1;
        QString text = tr("%1 %2: steps every %3 ms, head unloaded after %4 ms, loaded in %5 ms, %6")
                           .arg(hex2(v.specify[0]), hex2(v.specify[1]))
                           .arg((16 - srt) * 2)
                           .arg((hut ? hut : 16) * 32)
                           .arg((hlt ? hlt : 128) * 4)
                           .arg(v.specify[1] & 1 ? tr("no DMA") : tr("DMA (which the CPC does not wire)"));
        if (v.specify[0] == 0xA1 && v.specify[1] == 0x03)
            text += "  " + tr("(AMSDOS on a CPC)");
        else if (v.specify[0] == 0xAF && v.specify[1] == 0x03)
            text += "  " + tr("(AMSDOS on a Plus)");
        specify_->setText(text);
    } else {
        specify_->setText(tr("(not given since the reset)"));
    }
    motor_->setText(v.motor ? tr("on for %1").arg(ms(static_cast<int64_t>(v.motorOnFor))) : tr("off"));
    if (v.position >= 0)
        head_->setText(tr("byte %1 of 6250, the index hole in %2").arg(v.position).arg(ms((6250 - v.position) * 32)));
    else
        head_->setText(tr("(the disc is not turning)"));
    if (v.stage == Fdc::View::Stage::Transfer) {
        if (v.fast)
            byte_->setText(tr("%1 of %2 (fast mode: no time limit)").arg(v.transferred).arg(v.transferLength));
        else if (v.byteAge >= 0)
            byte_->setText(tr("%1 of %2, waiting for %3 µs: lost in %4 µs").arg(v.transferred).arg(v.transferLength)
                               .arg(v.byteAge).arg(std::max<int64_t>(0, 32 - v.byteAge)));
        else
            byte_->setText(tr("%1 of %2, the next one coming").arg(v.transferred).arg(v.transferLength));
    } else {
        byte_->setText(tr("(no data being moved)"));
    }
    wait_->setText(v.untilEvent >= 0 ? ms(v.untilEvent) : tr("(nothing)"));

    // The drives.
    const int count = v.fourDrives ? 4 : 2;
    drives_->setRowCount(count);
    drives_->setFixedHeight(drives_->horizontalHeader()->sizeHint().height()
                            + count * drives_->verticalHeader()->defaultSectionSize() + 2 * drives_->frameWidth());
    drives_->setVerticalHeaderLabels({"A:", "B:", "C:", "D:"});
    for (int d = 0; d < count; ++d) {
        const auto& drive = v.drives[d];
        const auto& unit = v.units[d];
        const auto set = [&](int column, const QString& text) {
            auto* item = drives_->item(d, column);
            if (!item) {
                item = new QTableWidgetItem;
                drives_->setItem(d, column, item);
            }
            item->setText(text);
        };
        set(0, !drive.disc ? tr("none") : drive.writeProtected ? tr("in, protected") : tr("in"));
        set(1, tr("track %1").arg(drive.cylinder));
        set(2, QString::number(unit.presentCylinder));
        set(3, unit.seeking ? tr("%1 left").arg(ms(unit.seekLeft)) : QString("-"));
        set(4, unit.interruptPending ? tr("pending (ST0 %1)").arg(hex2(unit.interruptStatus)) : QString("-"));
        set(5, drive.sectorUnder >= 0 ? tr("%1 of %2").arg(drive.sectorUnder + 1).arg(drive.sectors) : QString("-"));
        set(6, drive.disc ? tr("%1 tracks, %2 side(s)").arg(drive.cylinders).arg(drive.sides) : QString("-"));
    }

    // The last commands, newest first.
    log_->setRowCount(static_cast<int>(logged_.size()));
    for (size_t i = 0; i < logged_.size(); ++i) {
        const Fdc::LoggedCommand& c = logged_[logged_.size() - 1 - i];
        const int row = static_cast<int>(i);
        const QString cells[6] = {
            "-" + ms(static_cast<int64_t>(now_ - c.start)),
            !c.finished ? tr("running") : c.resultLength ? QString::number(c.end - c.start) + " µs" : QString("-"),
            commandName(c.command[0]),
            bytes(c.command, c.length),
            c.resultLength ? bytes(c.result, c.resultLength) : QString("-"),
            c.bytes ? QString::number(c.bytes) : QString("-"),
        };
        for (int column = 0; column < 6; ++column) {
            auto* item = log_->item(row, column);
            if (!item) {
                item = new QTableWidgetItem;
                log_->setItem(row, column, item);
            }
            item->setText(cells[column]);
        }
    }
}

QString FdcDialog::text(const QString& name) const
{
    if (name == "Status") return status_->text();
    if (name == "Phase") return phase_->text();
    if (name == "Command") return command_->text();
    if (name == "Result") return result_->text();
    if (name.startsWith("ST") && name.size() == 3) return st_[name.at(2).digitValue() & 3]->text();
    if (name == "Specify") return specify_->text();
    if (name == "Motor") return motor_->text();
    if (name == "Head") return head_->text();
    if (name == "Byte") return byte_->text();
    if (name == "Wait") return wait_->text();
    if (name == "Controller") return controller_->text();
    if (name == "Warning") return warning_->text();
    return {};
}

QString FdcDialog::logText() const
{
    QStringList lines;
    lines << tr("Given (ms ago)\tTook (µs)\tCommand\tBytes\tResult\tData bytes");
    for (auto it = logged_.rbegin(); it != logged_.rend(); ++it) {
        lines << QString("%1\t%2\t%3\t%4\t%5\t%6")
                     .arg(static_cast<double>(now_ - it->start) / 1000.0, 0, 'f', 3)
                     .arg(it->finished && it->resultLength ? QString::number(it->end - it->start) : QString("-"))
                     .arg(commandName(it->command[0]), bytes(it->command, it->length),
                          it->resultLength ? bytes(it->result, it->resultLength) : QString("-"))
                     .arg(it->bytes);
    }
    return lines.join('\n');
}

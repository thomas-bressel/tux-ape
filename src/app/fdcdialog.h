#pragma once

#include <QDialog>
#include <QString>
#include <QStringList>

#include "core/fdc.h"

class Emulator;
class QLabel;
class QTableWidget;
class QTimer;

// TuxAPE's own debugging window for the disc controller (the uPD765A of
// the 664, the 6128, the 6128 Plus and the DDI-1) and its drives: what a
// disc routine sees of it, and what it does not see, to follow a loader
// or one's own routine.
//
// - The controller fitted: the chips the machine had, and what differs
//   between a CPC and a Plus. They work alike; what differs is the wiring
//   of /DACK and the SPECIFY that AMSDOS sends (head unloaded after about
//   28 ms on a CPC, 474 ms on a Plus).
// - The main status register, bit by bit, and the phase it says, as
//   roudoudou's measured datasheet names them.
// - The command in hand: its bytes as they are given, each named, and its
//   result as it is taken; ST0 to ST3 decoded.
// - The timing: SPECIFY's step rate and head times, the motor, the byte of
//   the track under the heads, the byte waiting and the microseconds left
//   before it is lost, what the execution waits for.
// - The drives: the disc, the head's track and the controller's idea of
//   it, the seek in progress and the interrupt not yet sensed, the sector
//   under the heads.
// - The last 64 commands, with when they were given, how long they took,
//   their bytes, their result and the data they moved; to copy as text.
//
// It follows the machine while it runs, and shows it as it is when it is
// paused or stepped.
class FdcDialog : public QDialog {
    Q_OBJECT

public:
    explicit FdcDialog(Emulator* emulator, QWidget* parent = nullptr);

    void refresh();

    // What the window says, for tests: a field by its name ("Status",
    // "Phase", "Command", "Result", "ST0" to "ST3", "Specify", "Motor",
    // "Head", "Byte", "Wait", "Controller", "Warning").
    QString text(const QString& name) const;
    // The log as the Copy button puts it on the clipboard, newest first.
    QString logText() const;

    // A command's name, its bytes named, and a status register decoded.
    static QString commandName(uint8_t first);
    static QStringList commandFields(uint8_t first, int length);
    static QString statusBits(int which, uint8_t value);

protected:
    void showEvent(QShowEvent* event) override;

private:
    Emulator* emulator_;
    QTimer* timer_ = nullptr;
    QLabel* controller_ = nullptr;
    QLabel* status_ = nullptr;
    QLabel* bits_[8] = {};
    QLabel* phase_ = nullptr;
    QLabel* command_ = nullptr;
    QLabel* result_ = nullptr;
    QLabel* st_[4] = {};
    QLabel* specify_ = nullptr;
    QLabel* motor_ = nullptr;
    QLabel* head_ = nullptr;
    QLabel* byte_ = nullptr;
    QLabel* wait_ = nullptr;
    QLabel* warning_ = nullptr;
    QTableWidget* drives_ = nullptr;
    QTableWidget* log_ = nullptr;
    std::vector<tuxape::Fdc::LoggedCommand> logged_;
    uint64_t now_ = 0;
};

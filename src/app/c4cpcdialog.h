#pragma once

#include <QDialog>

class Emulator;
class QCheckBox;
class QLabel;
class QPushButton;

// The C4CPC (core/c4cpc.h): whether it is in the cartridge port, its micro
// SD card (a folder), its four switches and the slot they choose, what
// that slot holds and what was loaded last, and its reset button. Changes
// are asked of the owner, who keeps them in the settings.
class C4cpcDialog : public QDialog {
    Q_OBJECT

public:
    explicit C4cpcDialog(Emulator* emulator, QWidget* parent = nullptr);

    // What the window shows, from the machine.
    void refresh();

signals:
    // In or out, its card, its switches (the slot they choose).
    void changed(bool fitted, const QString& card, int switches);
    void chooseCard();
    // Its reset button.
    void resetPressed();

private:
    Emulator* emulator_;
    QCheckBox* fitted_;
    QLabel* card_;
    QCheckBox* switches_[4];
    QLabel* slot_;
    QLabel* loaded_;
    QPushButton* reset_;
    QPushButton* chooseCard_;
    bool refreshing_ = false;

    int switchValue() const;
    void send();
};

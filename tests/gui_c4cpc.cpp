// The C4CPC window (File menu): the cartridge put in the port, the machine
// a Plus on its switches' slot; the switches kept and read at Reset; taken
// out; a CPR file put in its place. Runs without a display
// (QT_QPA_PLATFORM=offscreen).
//
//   gui_c4cpc [prefix]   also saves the window as <prefix>c4cpc.png

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QMenuBar>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>

#include "c4cpcdialog.h"
#include "check.h"
#include "core/cpc.h"
#include "core/files.h"
#include "core/inifile.h"
#include "emulator.h"
#include "mainwindow.h"
#include "settings.h"

namespace {

// A cartridge of one page, its bytes all `fill`.
std::vector<uint8_t> cpr(uint8_t fill)
{
    std::vector<uint8_t> file = {'R', 'I', 'F', 'F', 0x0C, 0x40, 0, 0, 'A', 'M', 'S', '!', 'c', 'b', '0', '0', 0, 0x40, 0, 0};
    file.insert(file.end(), 0x4000, fill);
    return file;
}

QString loaded(Emulator& emulator)
{
    return emulator.withMachine([](tuxape::Cpc& cpc) {
        return cpc.c4cpc() ? QString::fromStdString(cpc.c4cpc()->loaded()) : QString();
    });
}

}  // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    const QString prefix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    QTemporaryDir folder;
    Settings::setFile(folder.filePath("TuxAPE.ini"));
    const QString card = folder.filePath("card");
    QDir().mkpath(card + "/_C4CPC/0");
    QDir().mkpath(card + "/_C4CPC/F");
    tuxape::writeFile((card + "/_C4CPC/0/zero.cpr").toStdString(), cpr(0x00));
    tuxape::writeFile((card + "/_C4CPC/F/menu.cpr").toStdString(), cpr(0x0F));
    tuxape::writeFile(folder.filePath("other.cpr").toStdString(), cpr(0x55));

    Emulator emulator;
    if (!emulator.setupMachine(tuxape::CpcModel::Cpc6128).isEmpty()) {
        std::printf("ROM images not found; skipping\n");
        return 77;
    }
    MainWindow window(&emulator);
    window.show();
    emulator.start();
    // The card it will take.
    Settings settings = window.settings();
    settings.machine.c4cpcCard = card.toStdString();
    window.applySettings(settings);

    // The File menu opens its window.
    QAction* open = nullptr;
    for (QAction* action : window.findChildren<QAction*>())
        if (action->text() == "C4C&PC Cartridge...")
            open = action;
    CHECK(open != nullptr);
    if (!open)
        return checkSummary("gui_c4cpc");
    open->trigger();
    QTest::qWait(200);
    auto* dialog = window.findChild<C4cpcDialog*>();
    CHECK(dialog && dialog->isVisible());
    if (!dialog)
        return checkSummary("gui_c4cpc");
    auto* fitted = dialog->findChild<QCheckBox*>("cC4cpc");
    QCheckBox* switches[4];
    for (int n = 0; n < 4; ++n)
        switches[n] = dialog->findChild<QCheckBox*>(QStringLiteral("cC4cpcSwitch%1").arg(n + 1));
    auto* reset = dialog->findChild<QPushButton*>("bC4cpcReset");
    CHECK(fitted && !fitted->isChecked() && reset && !reset->isEnabled());

    // Put in: the machine is a Plus, on slot F, all switches on.
    fitted->click();
    QTest::qWait(200);
    CHECK(emulator.machine().c4cpc && emulator.machine().isPlus());
    CHECK(loaded(emulator) == "menu.cpr");
    CHECK(switches[0]->isChecked() && switches[3]->isChecked());
    CHECK(reset->isEnabled());
    if (!prefix.isEmpty())
        dialog->grab().save(prefix + "c4cpc.png");

    // The switches are kept, and read at Reset.
    for (QCheckBox* box : switches)
        box->click();
    QTest::qWait(100);
    CHECK_EQ(emulator.machine().c4cpcSwitches, 0);
    CHECK(loaded(emulator) == "menu.cpr");
    reset->click();
    QTest::qWait(100);
    CHECK(loaded(emulator) == "zero.cpr");
    {
        tuxape::IniFile ini;
        CHECK(ini.load(Settings::file().toStdString()));
        CHECK(ini.getBool("ROMs", "C4CPC", false) || ini.getBool("Configuration", "C4CPC", false));
        CHECK_EQ(ini.getInt("ROMs", "C4CPC Switches", ini.getInt("Configuration", "C4CPC Switches", -1)), 0);
    }

    // A cartridge file in its place.
    CHECK(window.insertCartridgeFile(folder.filePath("other.cpr")));
    CHECK(!emulator.machine().c4cpc);
    CHECK(emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.c4cpc() == nullptr; }));
    QTest::qWait(600);
    CHECK(!fitted->isChecked());

    // In again, then out: the Plus's own cartridge back.
    fitted->click();
    QTest::qWait(100);
    CHECK(loaded(emulator) == "zero.cpr");
    fitted->click();
    QTest::qWait(100);
    CHECK(!emulator.machine().c4cpc);

    emulator.stop();
    return checkSummary("gui_c4cpc");
}

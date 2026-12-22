// The Gotek in the windows: chosen in Drive Setup (F2) for drive A or B, its
// USB key a folder, its front in the control bar with its digits and its
// buttons, kept in the settings, taken out by a disc file put in its drive.
// Runs without a display (QT_QPA_PLATFORM=offscreen).
//
//   gui_gotek [prefix]   also saves Drive Setup with the Gotek in drive A,
//                        and the control bar, as <prefix>gotek_setup.png
//                        and <prefix>gotek_bar.png

#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QRadioButton>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>

#include "check.h"
#include "core/disc.h"
#include "core/discfiles.h"
#include "core/files.h"
#include "core/inifile.h"
#include "core/setup.h"
#include "discdialogs.h"
#include "discmanager.h"
#include "emulator.h"
#include "gotekpanel.h"
#include "mainwindow.h"
#include "settings.h"

namespace {

void writeDisc(const QString& path, const char* file)
{
    tuxape::Disc disc;
    disc.format(tuxape::defaultDiscFormat());
    tuxape::DiscFiles files(disc);
    tuxape::AmsdosHeader header;
    header.type = 2;
    header.length = 100;
    std::vector<uint8_t> bytes = tuxape::makeAmsdosHeader(file, header);
    bytes.insert(bytes.end(), 100, 0x55);
    files.write(file, bytes);
    tuxape::writeFile(path.toStdString(), path.endsWith(".hfe") ? disc.toHfe() : disc.toDsk());
}

}  // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    const QString prefix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    QTemporaryDir folder;
    Settings::setFile(folder.filePath("TuxAPE.ini"));
    // A key: three images by name (no configuration file).
    const QString key = folder.filePath("key");
    QDir().mkpath(key);
    writeDisc(key + "/Alpha.dsk", "ALPHA");
    writeDisc(key + "/Beta.hfe", "BETA");
    writeDisc(key + "/Gamma.dsk", "GAMMA");
    const QString loose = folder.filePath("loose.dsk");
    writeDisc(loose, "LOOSE");

    Emulator emulator;
    if (!emulator.setupMachine(tuxape::CpcModel::Cpc6128).isEmpty()) {
        std::printf("ROM images not found; skipping\n");
        return 77;
    }
    MainWindow window(&emulator);
    window.show();
    emulator.start();
    DiscManager* discs = window.findChild<DiscManager*>();
    CHECK(discs != nullptr);
    if (!discs)
        return checkSummary("gui_gotek");
    QWidget* front = window.findChild<QWidget*>("gotekFront");
    CHECK(front && !front->isVisible());

    // Chosen for drive A in Drive Setup, its key given.
    discs->insert(0, loose);
    CHECK(discs->info(0).present);
    discs->setGotek(0);
    CHECK_EQ(discs->gotekDrive(), 0);
    CHECK(!discs->info(0).present);  // the 3" drive's disc went
    CHECK(discs->setGotekKey(key).isEmpty());
    DiscManager::GotekState state = discs->gotekState();
    CHECK(state.keyIn && state.slotCount == 3 && state.image == "Alpha.dsk" && state.digits == "000");
    CHECK(discs->info(0).present && discs->info(0).path.endsWith("Alpha.dsk"));
    CHECK(!discs->setGotekKey(folder.filePath("no such folder")).isEmpty());

    // The settings keep it.
    {
        tuxape::IniFile ini;
        CHECK(ini.load(Settings::file().toStdString()));
        CHECK_EQ(ini.getInt("Drives", "Gotek Drive", -1), 0);
        CHECK(QString::fromStdString(ini.get("Drives", "Gotek Key")) == key);
    }

    // Its front in the control bar, and its buttons.
    QTest::qWait(150);
    CHECK(front && front->isVisible());
    auto* panel = window.findChild<GotekPanel*>();
    CHECK(panel && panel->digits() == "000");
    QToolButton* right = panel ? panel->findChild<QToolButton*>("bGotekRight") : nullptr;
    CHECK(right != nullptr);
    if (right)
        right->click();
    state = discs->gotekState();
    CHECK(state.digits == "001" && state.image == "Beta.hfe");
    QTest::qWait(150);
    CHECK(panel && panel->digits() == "001");
    if (QToolButton* left = panel ? panel->findChild<QToolButton*>("bGotekLeft") : nullptr)
        left->click();
    CHECK(discs->gotekState().digits == "000");
    if (QToolButton* both = panel ? panel->findChild<QToolButton*>("bGotekBoth") : nullptr) {
        discs->pressGotek(2);
        both->click();
    }
    CHECK(discs->gotekState().digits == "000");
    // The CPC reads the image it serves.
    emulator.autoType(QStringLiteral("cat\n"));
    QTest::qWait(2500);
    // (The catalogue is checked by the core's test; here, that the drive
    // was used and is quiet now.)
    CHECK(!discs->gotekState().directAccess);

    // Drive Setup shows it.
    {
        DriveSetupDialog dialog(discs);
        dialog.show();
        QTest::qWait(300);
        auto* choice = dialog.findChild<QRadioButton*>("rGotek");
        QWidget* box = dialog.findChild<QWidget*>("gotekBox");
        CHECK(choice && choice->isChecked());
        CHECK(box && box->isVisible());
        if (box) {
            bool keyShown = false;
            for (QLabel* label : box->findChildren<QLabel*>())
                keyShown = keyShown || label->text().contains(QDir::toNativeSeparators(key));
            CHECK(keyShown);
        }
        if (!prefix.isEmpty())
            dialog.grab().save(prefix + "gotek_setup.png");
    }
    if (!prefix.isEmpty() && front)
        window.findChild<QWidget*>("gotekFront")->parentWidget()->grab().save(prefix + "gotek_bar.png");

    // In drive B: it moves, its key with it; drive A is a 3" drive again.
    discs->setGotek(1);
    state = discs->gotekState();
    CHECK(state.drive == 1 && state.keyIn && state.image == "Alpha.dsk");
    CHECK(!discs->info(0).present);
    // A disc file put in its drive takes it out.
    CHECK(discs->insert(1, loose).isEmpty());
    CHECK_EQ(discs->gotekDrive(), -1);
    CHECK(discs->info(1).present && discs->info(1).path == loose);
    QTest::qWait(150);
    CHECK(front && !front->isVisible());
    {
        tuxape::IniFile ini;
        CHECK(ini.load(Settings::file().toStdString()));
        CHECK_EQ(ini.getInt("Drives", "Gotek Drive", 0), -1);
    }

    emulator.stop();
    return checkSummary("gui_gotek");
}

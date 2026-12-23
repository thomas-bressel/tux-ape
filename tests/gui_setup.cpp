// The Setup window and the settings behind it: what is kept in TuxAPE.ini,
// what the General page shows and gives back, and what reaches the machine.
// Runs without a display (QT_QPA_PLATFORM=offscreen).
//
//   gui_setup [prefix]   also saves pictures of the Setup window's pages
//                        as <prefix>general.png, <prefix>display.png,
//                        <prefix>sound.png, <prefix>memory.png,
//                        <prefix>input.png and <prefix>profile.png, and
//                        the DMP2000's window as <prefix>dmp2000.png

#include <array>
#include <cmath>

#include <cstdio>

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QSlider>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QWheelEvent>

#include "check.h"
#include "test_profiles.h"
#include "contrast.h"
#include "core/inifile.h"
#include "core/screen_text.h"
#include "core/keymap.h"
#include "emulator.h"
#include "hostjoystick.h"
#include "mainwindow.h"
#include "screenwidget.h"
#include "settings.h"
#include "setupdialog.h"

namespace {

// WinAPE's own files (its profiles, WinAPE.ini, its keyboard layout), which
// TuxAPE reads as they stand: on this machine only, a build machine has
// none.
bool haveWinApe()
{
    return QFileInfo::exists(QStringLiteral(TUXAPE_WINAPE_DIR "/WinAPE.ini"));
}

QAction* actionNamed(MainWindow& window, const char* text)
{
    for (QAction* action : window.findChildren<QAction*>())
        if (action->text().remove(QLatin1Char('&')) == QLatin1String(text))
            return action;
    return nullptr;
}

void testSettingsFile(const QString& path)
{
    // Nothing saved yet: the defaults.
    Settings settings;
    settings.crtcType = 3;
    settings.load();
    CHECK(settings == Settings());
    CHECK_EQ(settings.crtcType, 0);
    CHECK_EQ(settings.speedPercent, 100);
    CHECK(!settings.fastDisc);
    CHECK(!settings.displayEvery);

    // The file is one WinAPE could have written.
    CHECK(settings.save());
    tuxape::IniFile ini;
    CHECK(ini.load(path.toStdString()));
    CHECK(ini.get("Configuration", "CRTC Type") == "0");
    CHECK(ini.get("Configuration", "Emulation Speed") == "100");
    CHECK(ini.get("Configuration", "Frame Skip") == "0");
    CHECK(ini.get("Drives", "Fast Disc") == "false");

    settings.crtcType = 1;
    settings.fastDisc = true;
    settings.speedPercent = 250;
    settings.displayEvery = true;
    settings.displayEveryFrames = 7;
    CHECK(settings.save());
    Settings again;
    again.load();
    CHECK(again == settings);

    // Values out of range are brought back into it, and what this version
    // does not know about survives a save.
    ini.setInt("Configuration", "CRTC Type", 9);
    ini.setInt("Configuration", "Emulation Speed", 1);
    ini.setInt("Configuration", "Frame Skip", 400);
    ini.set("Configuration", "Monitor Type", "2");
    ini.set("ROMS", "Lower", "OS6128");
    CHECK(ini.save(path.toStdString()));
    again.load();
    CHECK_EQ(again.crtcType, 4);
    CHECK_EQ(again.speedPercent, 5);
    CHECK(again.displayEvery);
    CHECK_EQ(again.displayEveryFrames, 50);
    CHECK(again.save());
    CHECK(ini.load(path.toStdString()));
    CHECK(ini.get("Configuration", "Monitor Type") == "2");
    CHECK(ini.get("ROMS", "Lower") == "OS6128");
    CHECK(ini.get("Configuration", "CRTC Type") == "4");

    QFile::remove(path);
}

// RAM and ROMs, under the names WinAPE.ini and its profiles give them.
// Under Wayland with XWayland at hand, the box that has TuxAPE start
// through XWayland, to put its windows back where they were; it is read
// before the application is made. Nowhere else. Withdrawn for now
// (Settings::kWindowsThroughX11Offered): the box is not shown.
void testThroughX11()
{
    const QByteArray wayland = qgetenv("WAYLAND_DISPLAY"), display = qgetenv("DISPLAY");
    qputenv("WAYLAND_DISPLAY", "wayland-test");
    qputenv("DISPLAY", ":99");
    CHECK(Settings::windowsThroughX11Possible());
    Settings settings;
    CHECK(!settings.windowsThroughX11);
    {
        SetupDialog dialog(settings);
        auto* box = dialog.findChild<QCheckBox*>("ckThroughX11");
        CHECK(box && box->isHidden() == !Settings::kWindowsThroughX11Offered && !box->isChecked());
        if (box)
            box->setChecked(true);
        CHECK(dialog.settings().windowsThroughX11 && dialog.settings().save());
    }
    CHECK(Settings::windowsThroughX11Wanted());
    Settings read;
    read.load();
    CHECK(read.windowsThroughX11);
    read.windowsThroughX11 = false;
    CHECK(read.save() && !Settings::windowsThroughX11Wanted());
    qunsetenv("WAYLAND_DISPLAY");
    CHECK(!Settings::windowsThroughX11Possible());
    {
        SetupDialog dialog(settings);
        auto* box = dialog.findChild<QCheckBox*>("ckThroughX11");
        CHECK(box && box->isHidden());
    }
    if (!wayland.isNull())
        qputenv("WAYLAND_DISPLAY", wayland);
    if (display.isNull())
        qunsetenv("DISPLAY");
    else
        qputenv("DISPLAY", display);
}

void testMachineInSettingsFile(const QString& path)
{
    using tuxape::CpcModel;
    using tuxape::RamExpansion;

    Settings settings;
    settings.load();
    CHECK(settings.machine == tuxape::stockMachine(CpcModel::Cpc6128));
    CHECK(settings.save());
    tuxape::IniFile ini;
    CHECK(ini.load(path.toStdString()));
    CHECK(ini.get("Configuration", "Extended RAM") == "1");
    CHECK(ini.get("Configuration", "Silicon Disc") == "false");
    CHECK(ini.get("ROMS", "Lower") == "OS6128");
    CHECK(ini.get("ROMS", "Upper(0)") == "BASIC1-1");
    CHECK(ini.has("ROMS", "Upper(1)") && ini.get("ROMS", "Upper(1)").empty());
    CHECK(ini.get("ROMS", "Upper(7)") == "AMSDOS");
    CHECK(ini.has("ROMS", "Upper(31)"));
    CHECK(ini.get("ROMS", "Enable 32 ROMs") == "false");
    CHECK(ini.get("ROMS", "Disable All") == "false");
    CHECK(ini.get("ROMS", "Enable L07") == "false");

    settings.machine = tuxape::stockMachine(CpcModel::Cpc464);
    settings.machine.ram = RamExpansion::Dk256;
    settings.machine.siliconDisc = true;
    settings.machine.upperRoms[6] = "/somewhere/Maxam 1.5.rom";
    settings.machine.upperRoms[20] = "PARADOS";
    settings.machine.rom32 = true;
    settings.machine.onlyLower0And7 = true;
    CHECK(settings.save());
    Settings again;
    again.load();
    CHECK(again == settings);
    CHECK(ini.load(path.toStdString()));
    CHECK(ini.get("Configuration", "Extended RAM") == "2");
    CHECK(ini.get("ROMS", "Upper(7)").empty());  // the 464 has no disc ROM

    // One of WinAPE's profiles, as it stands: what it leaves out is empty.
    if (haveWinApe()) {
        QFile::remove(path);
        CHECK(QFile::copy(QStringLiteral(TUXAPE_WINAPE_DIR "/Profile/CPC464 with ParaDOS.wpf"), path));
        again = settings;
        again.load();
        CHECK(again.machine.ram == RamExpansion::None);
        CHECK(!again.machine.siliconDisc);
        CHECK(again.machine.lowerRom == "OS464");
        CHECK(again.machine.upperRoms[0] == "BASIC1-0");
        CHECK(again.machine.upperRoms[6].empty());
        CHECK(again.machine.upperRoms[7] == "ParaDOS 1-2");
        CHECK(!again.machine.rom32);
        CHECK(!again.machine.onlyLower0And7);
    }

    // A file that says nothing of the ROMs leaves the CPC6128's.
    ini = tuxape::IniFile();
    ini.setInt("Configuration", "Extended RAM", 3);
    CHECK(ini.save(path.toStdString()));
    again.load();
    CHECK(again.machine.ram == RamExpansion::Yarek4M);
    CHECK(again.machine.lowerRom == "OS6128");
    CHECK(again.machine.upperRoms[7] == "AMSDOS");

    QFile::remove(path);
}

void testMemoryPage(const QString& picture)
{
    // Without ROM images (a build machine has none), what needs them is
    // left out.
    const bool haveRoms = !tuxape::findRom("AMSDOS", tuxape::defaultRomDir()).empty();
    using tuxape::RamExpansion;

    Settings settings;
    settings.machine.upperRoms[20] = "PARADOS";
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Memory);
    dialog.show();

    auto* tabs = dialog.findChild<QTabWidget*>("PageControl");
    QRadioButton* ram[4] = {dialog.findChild<QRadioButton*>("rb64K"), dialog.findChild<QRadioButton*>("rb128K"),
                            dialog.findChild<QRadioButton*>("rb256K"), dialog.findChild<QRadioButton*>("rb4M")};
    auto* siliconDisc = dialog.findChild<QCheckBox*>("ckSiliDisc");
    auto* total = dialog.findChild<QLabel*>("lTotalRAM");
    auto* roms = dialog.findChild<QTableWidget*>("ogROMs");
    auto* rom32 = dialog.findChild<QCheckBox*>("ckEnable32");
    auto* disableRoms = dialog.findChild<QCheckBox*>("ckDisableROMs");
    auto* onlyL07 = dialog.findChild<QCheckBox*>("ckEnableL07");
    const bool found = tabs && ram[0] && ram[1] && ram[2] && ram[3] && siliconDisc && total && roms && rom32
                       && disableRoms && onlyL07;
    CHECK(found);
    if (!found)
        return;
    CHECK(tabs->isTabEnabled(SetupDialog::Memory));
    CHECK_EQ(tabs->currentIndex(), SetupDialog::Memory);

    // RAM: the four choices, the Silicon Disc, and what they come to.
    CHECK(ram[1]->isChecked());
    CHECK(ram[2]->text() == "64K + 256K RAM Expansion");
    CHECK(!siliconDisc->isChecked());
    CHECK(total->text() == "128K");
    ram[0]->setChecked(true);
    CHECK(total->text() == "64K");
    ram[2]->setChecked(true);
    CHECK(total->text() == "320K");
    siliconDisc->setChecked(true);
    CHECK(total->text() == "576K");
    ram[3]->setChecked(true);
    CHECK(total->text() == "4160K");

    // ROMs: the firmware and sixteen slots, or thirty-two.
    CHECK_EQ(roms->rowCount(), 17);
    CHECK(roms->item(0, 0)->text() == "Lower");
    CHECK(roms->item(1, 0)->text() == "Upper 0");
    CHECK(roms->item(16, 0)->text() == "Upper 15");
    CHECK(dialog.rom(0) == "OS6128");
    CHECK(dialog.rom(1) == "BASIC1-1");
    CHECK(dialog.rom(2).isEmpty());
    CHECK(dialog.rom(8) == "AMSDOS");
    CHECK(SetupDialog::emptyRomText(0) == "(Empty)");
    CHECK(SetupDialog::emptyRomText(1) == "(Empty)");
    CHECK(SetupDialog::emptyRomText(5) == "(Empty - Same as Upper 0)");
    rom32->setChecked(true);
    CHECK_EQ(roms->rowCount(), 33);
    CHECK(roms->item(32, 0)->text() == "Upper 31");
    CHECK(dialog.rom(21) == "PARADOS");  // was there all along
    rom32->setChecked(false);
    CHECK_EQ(roms->rowCount(), 17);

    // A cell is edited with a list: nothing, the images of the ROM folder,
    // or a file to be chosen.
    roms->setCurrentCell(3, 1);  // going to a cell opens its list
    auto* combo = roms->findChild<QComboBox*>();
    CHECK(combo != nullptr);
    if (combo) {
        CHECK(combo->itemText(0) == "(Empty - Same as Upper 0)");
        CHECK(combo->itemText(combo->count() - 1) == "Select File...");
        CHECK_EQ(combo->currentIndex(), 0);
        const int amsdos = combo->findText("AMSDOS");
        CHECK(!haveRoms || amsdos > 0);
        CHECK(!haveRoms || combo->findText("PARADOS_1-2+") > 0);
        CHECK(combo->findText("CPC_PLUS") < 0);
        combo->setCurrentIndex(amsdos);
        emit combo->activated(amsdos);
        CHECK(!haveRoms || dialog.rom(3) == "AMSDOS");
    }

    // An image of the ROM folder goes by its bare name; any other file by
    // its path.
    const QString romDir = QString::fromStdString(tuxape::defaultRomDir().string());
    dialog.setRom(9, romDir + "/dos/PARADOS.ROM");
    CHECK(!haveRoms || dialog.rom(9) == "PARADOS");
    dialog.setRom(10, "/elsewhere/Maxam.rom");
    CHECK(dialog.rom(10) == "/elsewhere/Maxam.rom");
    dialog.setRom(8, QString());
    dialog.setRom(0, "OS464");
    dialog.setRom(1, "BASIC1-0");
    disableRoms->setChecked(true);
    onlyL07->setChecked(true);

    const tuxape::MachineConfig machine = dialog.settings().machine;
    CHECK(machine.ram == RamExpansion::Yarek4M);
    CHECK(machine.siliconDisc);
    CHECK(machine.lowerRom == "OS464");
    CHECK(machine.upperRoms[0] == "BASIC1-0");
    CHECK(!haveRoms || machine.upperRoms[2] == "AMSDOS");
    CHECK(machine.upperRoms[7].empty());
    CHECK(!haveRoms || machine.upperRoms[8] == "PARADOS");
    CHECK(machine.upperRoms[9] == "/elsewhere/Maxam.rom");
    CHECK(machine.upperRoms[20] == "PARADOS");
    CHECK(!machine.rom32);
    CHECK(machine.disableAllRoms);
    CHECK(machine.onlyLower0And7);
    // The other pages' settings come back untouched.
    CHECK_EQ(dialog.settings().crtcType, settings.crtcType);
    CHECK_EQ(dialog.settings().speedPercent, settings.speedPercent);

    // The Multiface is there to enable (see gui_multiface).
    for (const char* name : {"ckEnableMultiface", "sbMultiface"}) {
        const QWidget* widget = dialog.findChild<QWidget*>(name);
        CHECK(widget && widget->isEnabled());
    }

    if (!picture.isEmpty()) {
        SetupDialog fresh((Settings()));
        fresh.showPage(SetupDialog::Memory);
        fresh.show();
        QApplication::processEvents();
        CHECK(fresh.grab().save(picture));
    }
}

// The Input page's keyboard is the machine's: the 464's and the 664's with
// the cursor keys around COPY above the keypad and ENTER on the large key,
// the 6128's and the Plus's with COPY beside CONTROL; in the language of
// the firmware, which can be chosen there among those of the ROM folders.
void testKeyboards(const QString& prefix)
{
    using tuxape::CpcModel;
    const struct {
        CpcModel model;
        const char* title;
        const char* large;
        const char* control;
        const char* f7;
        const char* picture;
    } kModels[] = {
        {CpcModel::Cpc464, "CPC 464", "ENTER", "CTRL", "7", "input_464.png"},
        {CpcModel::Cpc664, "CPC 664", "ENTER", "CTRL", "f7", "input_664.png"},
        {CpcModel::Cpc6128, "CPC 6128", "RETURN", "CONTROL", "f7", nullptr},
        {CpcModel::Plus6128, "Plus", "RETURN", "CONTROL", "f7", "input_plus.png"},
    };
    for (const auto& test : kModels) {
        Settings settings;
        settings.machine = tuxape::stockMachine(test.model);
        SetupDialog dialog(settings);
        dialog.showPage(SetupDialog::Input);
        dialog.show();
        QApplication::processEvents();
        auto* title = dialog.findChild<QLabel*>("lKeyboardModel");
        auto* keyboard = dialog.findChild<QWidget*>("pKeyboard");
        const auto key = [&](tuxape::CpcKey k) {
            return keyboard->findChild<QAbstractButton*>(QStringLiteral("k%1").arg(static_cast<int>(k)));
        };
        CHECK(title && title->text().contains(test.title));
        CHECK_EQ(keyboard->findChildren<QAbstractButton*>().size(), 81);
        QAbstractButton* copy = key(tuxape::CpcKey::Copy);
        QAbstractButton* f7 = key(tuxape::CpcKey::F7);
        QAbstractButton* control = key(tuxape::CpcKey::Control);
        CHECK(copy && f7 && control && key(tuxape::CpcKey::Return));
        if (!copy || !f7 || !control || !key(tuxape::CpcKey::Return))
            continue;
        CHECK(key(tuxape::CpcKey::Return)->text() == test.large);
        CHECK(control->text() == test.control);
        CHECK(f7->text() == test.f7);
        const bool older = test.model == CpcModel::Cpc464 || test.model == CpcModel::Cpc664;
        // COPY above the keypad, or at the left of the space bar.
        CHECK(older ? copy->geometry().bottom() < f7->geometry().top() && copy->x() > control->x()
                    : copy->y() > f7->y() && copy->x() > control->x() && copy->x() < key(tuxape::CpcKey::Space)->x());
        if (!prefix.isEmpty() && test.picture)
            CHECK(dialog.grab().save(prefix + test.picture));
    }

    // Another language: its firmware on the Memory page, with its BASIC when
    // the file has it; and back.
    Settings settings;
    settings.machine = tuxape::stockMachine(CpcModel::Cpc6128);
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Input);
    dialog.show();
    auto* language = dialog.findChild<QComboBox*>("cbKeyboardLanguage");
    CHECK(language && language->currentText().startsWith("English"));
    if (!language)
        return;
    QStringList offered;
    for (int i = 0; i < language->count(); ++i)
        offered << language->itemText(i) + " = " + language->itemData(i).toString();
    std::printf("languages for the 6128: %s\n", qPrintable(offered.join(", ")));
    const int french = language->findText("French (AZERTY)");
    if (french < 0) {
        std::printf("no French firmware for the 6128 in the ROM folders: not tried\n");
        return;
    }
    const QString name = language->itemData(french).toString();
    language->setCurrentIndex(french);
    emit language->activated(french);
    CHECK(dialog.rom(0) == name);
    CHECK(dialog.rom(1) == name);  // a file of 32K: the French BASIC after the firmware
    auto* keyboard = dialog.findChild<QWidget*>("pKeyboard");
    const auto text = [&](tuxape::CpcKey k) {
        auto* button = keyboard->findChild<QAbstractButton*>(QStringLiteral("k%1").arg(static_cast<int>(k)));
        return button ? button->text() : QString();
    };
    CHECK(text(tuxape::CpcKey::Q) == "A" && text(tuxape::CpcKey::Num2) == QString::fromUtf8("2\né"));
    CHECK(dialog.settings().machine.lowerRom == name.toStdString());
    QApplication::processEvents();
    if (!prefix.isEmpty())
        CHECK(dialog.grab().save(prefix + "input_fr.png"));
    const int english = language->findText("English (QWERTY)");
    language->setCurrentIndex(english);
    emit language->activated(english);
    CHECK(dialog.rom(0) == "OS6128" && dialog.rom(1) == "BASIC1-1");
    CHECK(text(tuxape::CpcKey::Q) == "Q");

    // A Plus: its cartridge is its firmware; the Spanish one has Spanish
    // words on its keys.
    Settings plus;
    plus.machine = tuxape::stockMachine(CpcModel::Plus6128);
    SetupDialog plusDialog(plus);
    plusDialog.showPage(SetupDialog::Input);
    auto* plusLanguage = plusDialog.findChild<QComboBox*>("cbKeyboardLanguage");
    const int spanish = plusLanguage ? plusLanguage->findText("Spanish (QWERTY with Ñ)") : -1;
    if (spanish < 0) {
        std::printf("no Spanish cartridge in the ROM folders: not tried\n");
        return;
    }
    plusLanguage->setCurrentIndex(spanish);
    emit plusLanguage->activated(spanish);
    CHECK(plusDialog.settings().machine.cartridge == plusLanguage->itemData(spanish).toString().toStdString());
    CHECK(plusDialog.settings().machine.lowerRom == plus.machine.lowerRom);
    auto* copy = plusDialog.findChild<QWidget*>("pKeyboard")->findChild<QAbstractButton*>(
        QStringLiteral("k%1").arg(static_cast<int>(tuxape::CpcKey::Copy)));
    CHECK(copy && copy->text() == "COPIA");
    if (!prefix.isEmpty()) {
        plusDialog.show();
        QApplication::processEvents();
        CHECK(plusDialog.grab().save(prefix + "input_plus_es.png"));
    }
}

// Profiles: TuxAPE's own (.tpf), WinAPE's read as they stand (.wpf), and
// ones saved from here.
void testProfiles(const QString& folder, const QString& picture)
{
    using tuxape::CpcModel;
    const QString profiles = folder + "/test profiles";
    CHECK(Settings::profileFolder() == profiles);
    CHECK(Settings::profileUsable(profiles + "/CPC6128.tpf"));
    CHECK(Settings::profileUsable(profiles + "/6128 Plus.tpf"));
    CHECK(!Settings::profileUsable(profiles + "/no such profile.tpf"));
    CHECK(!haveWinApe() || Settings::profileUsable(QStringLiteral(TUXAPE_WINAPE_DIR "/Profile/CPC6128.wpf")));

    Settings settings;
    settings.crtcType = 2;
    settings.speedPercent = 200;
    settings.fastDisc = true;
    SetupDialog dialog(settings);
    dialog.show();
    auto* combo = dialog.findChild<QComboBox*>("cbProfile");
    auto* save = dialog.findChild<QPushButton*>("bSaveProfile");
    CHECK(combo && combo->isEnabled());
    CHECK(save && save->isEnabled());
    if (!combo)
        return;

    // The list: the current settings, the profiles of the folder in
    // alphabetical order, a file to choose.
    CHECK_EQ(combo->count(), 7);
    CHECK(combo->itemText(0) == "(Current Settings)");
    CHECK(combo->itemText(1) == "464 Plus");
    CHECK(combo->itemText(3) == "CPC464");
    CHECK(combo->itemText(5) == "CPC6128 with ParaDOS");
    CHECK(combo->itemText(6) == "Select File...");
    CHECK_EQ(combo->currentIndex(), 0);
    const auto* model = qobject_cast<QStandardItemModel*>(combo->model());
    CHECK(model != nullptr);
    if (model) {
        CHECK(model->item(1)->isEnabled());
        CHECK(model->item(3)->isEnabled());
        CHECK(model->item(5)->isEnabled());
        CHECK(model->item(6)->isEnabled());
    }

    // Choosing one changes what it holds and nothing else.
    auto choose = [&](const char* name) {
        const int index = combo->findText(name);
        CHECK(index > 0);
        combo->setCurrentIndex(index);
        emit combo->activated(index);
    };
    choose("CPC464");
    Settings shown = dialog.settings();
    CHECK(shown.machine == tuxape::stockMachine(CpcModel::Cpc464));
    CHECK_EQ(shown.crtcType, 0);       // the profile says type 0
    CHECK_EQ(shown.speedPercent, 200);  // and nothing of this
    CHECK(shown.fastDisc);
    choose("CPC6128 with ParaDOS");
    shown = dialog.settings();
    CHECK(shown.machine.ram == tuxape::RamExpansion::Internal);
    CHECK(shown.machine.lowerRom == "OS6128");
    CHECK(shown.machine.upperRoms[7] == "PARADOS_1-2");
    CHECK(tuxape::findRom("AMSDOS", tuxape::defaultRomDir()).empty()
          || !tuxape::findRom(shown.machine.upperRoms[7], tuxape::defaultRomDir()).empty());
    // The pages follow.
    auto* total = dialog.findChild<QLabel*>("lTotalRAM");
    CHECK(total && total->text() == "128K");
    CHECK(dialog.rom(8) == "PARADOS_1-2");

    // A file that is not there changes nothing.
    CHECK(!dialog.loadProfile(folder + "/missing.tpf"));
    CHECK(dialog.settings() == shown);

    // Which settings a profile is to hold: the machine, unless told
    // otherwise.
    ProfilePartsDialog partsDialog;
    partsDialog.show();
    CHECK_EQ(partsDialog.parts(), Settings::CrtcPart | Settings::RamPart | Settings::RomsPart);
    auto* tree = partsDialog.findChild<QTreeWidget*>("tvSettings");
    CHECK(tree && tree->topLevelItemCount() == 5);
    if (tree && tree->topLevelItemCount() == 5) {
        CHECK(tree->topLevelItem(2)->text(0) == "Input");
        CHECK(tree->topLevelItem(4)->text(0) == "Sound");
        tree->topLevelItem(4)->setCheckState(0, Qt::Checked);
        CHECK_EQ(partsDialog.parts(), Settings::CrtcPart | Settings::RamPart | Settings::RomsPart | Settings::SoundPart);
        tree->topLevelItem(4)->setCheckState(0, Qt::Unchecked);
        CHECK(tree->topLevelItem(0)->text(0) == "Display");
        CHECK(tree->topLevelItem(1)->text(0) == "General");
        CHECK(tree->topLevelItem(3)->text(0) == "Memory");
        CHECK(tree->topLevelItem(0)->checkState(0) == Qt::Unchecked);
        CHECK(tree->topLevelItem(1)->checkState(0) == Qt::PartiallyChecked);
        CHECK(tree->topLevelItem(3)->checkState(0) == Qt::Checked);
        // Ticking a group ticks all of it.
        for (int group : {0, 1, 2, 4})
            tree->topLevelItem(group)->setCheckState(0, Qt::Checked);
        CHECK_EQ(partsDialog.parts(), Settings::AllParts);
        for (int group : {0, 2, 3, 4})
            tree->topLevelItem(group)->setCheckState(0, Qt::Unchecked);
        CHECK_EQ(partsDialog.parts(), Settings::CrtcPart | Settings::SpeedPart | Settings::FastDiscPart);
        if (!picture.isEmpty()) {
            QApplication::processEvents();
            CHECK(partsDialog.grab().save(picture));
        }
    }

    // A profile saved with only the machine in it...
    const QString path = folder + "/My machine.tpf";
    dialog.setRom(5, "PARADOS");
    CHECK(dialog.saveProfile(path, Settings::RamPart | Settings::RomsPart));
    tuxape::IniFile ini;
    CHECK(ini.load(path.toStdString()));
    CHECK(ini.get("Configuration", "Extended RAM") == "1");
    CHECK(ini.get("ROMS", "Lower") == "OS6128");
    CHECK(ini.get("ROMS", "Upper(4)") == "PARADOS");
    CHECK(!ini.has("Configuration", "CRTC Type"));
    CHECK(!ini.has("Configuration", "Emulation Speed"));
    CHECK(!ini.has("Drives", "Fast Disc"));
    // ...brings that machine back and leaves the rest.
    Settings other;
    other.crtcType = 4;
    other.machine = tuxape::stockMachine(CpcModel::Cpc464);
    SetupDialog second(other);
    CHECK(second.loadProfile(path));
    CHECK(second.settings().machine == dialog.settings().machine);
    CHECK_EQ(second.settings().crtcType, 4);
    CHECK_EQ(second.settings().speedPercent, 100);

    // The user's own profiles are kept beside the settings file and listed
    // with the others.
    CHECK(Settings::userProfileFolder() == QFileInfo(Settings::file()).absolutePath() + "/Profile");
    CHECK(QDir().mkpath(Settings::userProfileFolder()));
    CHECK(dialog.saveProfile(Settings::userProfileFolder() + "/Big machine.tpf", Settings::AllParts));
    {
        SetupDialog later((Settings()));
        auto* list = later.findChild<QComboBox*>("cbProfile");
        CHECK(list && list->count() == 8);
        if (list && list->count() == 8) {
            CHECK(list->itemText(3) == "Big machine");  // after "6128 Plus", before "CPC464"
            CHECK(list->itemText(4) == "CPC464");
            list->setCurrentIndex(3);
            emit list->activated(3);
            CHECK(later.settings() == dialog.settings());
        }
    }
    QFile::remove(Settings::userProfileFolder() + "/Big machine.tpf");
}

// The Display page: the monitor, the vertical hold, the brightness, and what
// the window shows around the picture.
void testDisplayPage(const QImage& frame, const QString& picture)
{
    // The defaults are WinAPE's: in full screen nothing but the picture.
    // But for the mouse pointer, which WinAPE hides and TuxAPE leaves.
    const Settings defaults;
    CHECK_EQ(defaults.monitorType, 0);
    CHECK(defaults.linearPalette);
    CHECK(defaults.windowed.renderBothLines && !defaults.windowed.hideMouse);
    CHECK(!defaults.windowed.hidePanel && !defaults.windowed.hideMenus && !defaults.windowed.halfSize);
    CHECK(defaults.fullScreen.hidePanel && defaults.fullScreen.hideMenus && !defaults.fullScreen.hideMouse);

    Settings settings;
    settings.verticalHold = -5;
    SetupDialog dialog(settings);
    dialog.setPreview(frame);
    dialog.showPage(SetupDialog::Display);
    dialog.show();
    auto* tabs = dialog.findChild<QTabWidget*>("PageControl");
    CHECK(tabs && tabs->currentIndex() == SetupDialog::Display);

    auto* colour = dialog.findChild<QRadioButton*>("rbColour");
    auto* green = dialog.findChild<QRadioButton*>("rbGreen");
    auto* grey = dialog.findChild<QRadioButton*>("rbGreyscale");
    auto* hold = dialog.findChild<QSlider*>("slVSync");
    auto* holdLabel = dialog.findChild<QLabel*>("lVSync");
    auto* bright = dialog.findChild<QSlider*>("slBright");
    auto* brightLabel = dialog.findChild<QLabel*>("lBright");
    auto* linear = dialog.findChild<QCheckBox*>("ckLinearPalette");
    auto* preview = dialog.findChild<QLabel*>("iScreen");
    auto* halfSize = dialog.findChild<QCheckBox*>("ckHalfSize");
    auto* hidePanel = dialog.findChild<QCheckBox*>("ckHidePanel");
    auto* hidePanelFs = dialog.findChild<QCheckBox*>("ckHidePanelFS");
    auto* bothLinesFs = dialog.findChild<QCheckBox*>("ckRenderBothFS");
    auto* noRightClick = dialog.findChild<QCheckBox*>("ckNoRightClick");
    const bool found = colour && green && grey && hold && holdLabel && bright && brightLabel && linear && preview
                       && halfSize && hidePanel && hidePanelFs && bothLinesFs && noRightClick;
    CHECK(found);
    if (!found)
        return;

    CHECK(colour->isChecked());
    CHECK_EQ(hold->value(), -5);
    CHECK(holdLabel->text() == "-5");
    CHECK_EQ(bright->value(), 0);
    CHECK(brightLabel->text() == "0");
    CHECK(linear->isChecked());
    CHECK(!halfSize->isChecked() && !hidePanel->isChecked() && hidePanelFs->isChecked());
    CHECK(bothLinesFs->isChecked());
    CHECK(dialog.settings() == settings);

    // The piece of picture shown follows the monitor chosen: on a green
    // screen nothing has any red or blue.
    auto shown = [&] { return preview->pixmap(Qt::ReturnByValue).toImage().convertToFormat(QImage::Format_RGB32); };
    auto count = [&](auto&& test) {
        const QImage image = shown();
        int matching = 0;
        for (int y = 0; y < image.height(); y += 3)
            for (int x = 0; x < image.width(); x += 3)
                matching += test(image.pixel(x, y)) ? 1 : 0;
        return matching;
    };
    CHECK(!shown().isNull());
    CHECK(count([](QRgb p) { return qBlue(p) > 0x40; }) > 100);  // the firmware's blue paper
    green->setChecked(true);
    CHECK_EQ(count([](QRgb p) { return qRed(p) != 0 || qBlue(p) != 0; }), 0);
    CHECK(count([](QRgb p) { return qGreen(p) > 0x10; }) > 100);
    grey->setChecked(true);
    CHECK_EQ(count([](QRgb p) { return qRed(p) != qGreen(p) || qGreen(p) != qBlue(p); }), 0);
    // Brighter is brighter: the paper, nearly black in grey, comes up.
    const int before = count([](QRgb p) { return qGreen(p) > 0x40; });
    bright->setValue(60);
    CHECK(brightLabel->text() == "60");
    CHECK(count([](QRgb p) { return qGreen(p) > 0x40; }) > before);

    hold->setValue(12);
    CHECK(holdLabel->text() == "12");
    linear->setChecked(false);
    halfSize->setChecked(true);
    hidePanel->setChecked(true);
    hidePanelFs->setChecked(false);
    bothLinesFs->setChecked(false);
    noRightClick->setChecked(true);
    const Settings changed = dialog.settings();
    CHECK_EQ(changed.monitorType, 2);
    CHECK_EQ(changed.brightness, 60);
    CHECK_EQ(changed.verticalHold, 12);
    CHECK(!changed.linearPalette);
    CHECK(changed.windowed.halfSize && changed.windowed.hidePanel && changed.windowed.noRightClick);
    CHECK(changed.windowed.renderBothLines && !changed.windowed.hideMouse && !changed.windowed.hideMenus);
    CHECK(!changed.fullScreen.hidePanel && !changed.fullScreen.renderBothLines && changed.fullScreen.hideMenus);

    // Kept under WinAPE's keys, and brought back.
    CHECK(changed.save());
    tuxape::IniFile ini;
    CHECK(ini.load(Settings::file().toStdString()));
    CHECK(ini.get("Configuration", "Monitor Type") == "2");
    CHECK(ini.get("Configuration", "Monitor Brightness") == "60");
    CHECK(ini.get("Configuration", "VHOLD Position") == "12");
    CHECK(ini.get("Configuration", "Linear Palette") == "false");
    CHECK(ini.get("Configuration", "Half Size") == "true");
    CHECK(ini.get("Configuration", "Half Size FS") == "false");
    CHECK(ini.get("Configuration", "Hide Panel") == "true");
    CHECK(ini.get("Configuration", "Hide Panel FS") == "false");
    CHECK(ini.get("Configuration", "Render Both FS") == "false");
    CHECK(ini.get("Configuration", "No Right Click") == "true");
    Settings again;
    again.load();
    CHECK(again == changed);
    QFile::remove(Settings::file());

    // What does not exist yet is greyed out.
    for (const char* name : {"ckDXStretch", "rb8bitFS", "rb16bitFS"}) {
        const QWidget* widget = dialog.findChild<QWidget*>(name);
        CHECK(widget && !widget->isEnabled());
    }
    // The drive's light and its cylinder are there to tick.
    for (const char* name : {"ckPAL", "ckDriveLED", "ckShowTrack"}) {
        const auto* box = dialog.findChild<QCheckBox*>(name);
        CHECK(box && box->isEnabled() && !box->isChecked());
    }

    if (!picture.isEmpty()) {
        SetupDialog fresh((Settings()));
        fresh.setPreview(frame);
        fresh.showPage(SetupDialog::Display);
        fresh.show();
        QApplication::processEvents();
        CHECK(fresh.grab().save(picture));
    }
}

// The Sound page: where the sound goes and how it is made.
void testSoundPage(const QString& picture)
{
    const Settings defaults;
    CHECK(defaults.soundOn && defaults.sound16Bit && defaults.soundStereo);
    CHECK_EQ(defaults.soundRate, 44100);
    // The CPC at 7, its noises beside it at 15, all of them heard.
    CHECK_EQ(defaults.soundVolume, 7);
    CHECK_EQ(defaults.noiseVolume, 15);
    CHECK(defaults.tapeSounds && defaults.discSounds && defaults.printerSounds && defaults.keyboardSounds && defaults.amDrum);

    Settings settings;
    settings.soundVolume = 9;
    settings.soundBufferSync = 4;
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Sound);
    dialog.show();

    auto* none = dialog.findChild<QRadioButton*>("rbNone");
    auto* speaker = dialog.findChild<QRadioButton*>("rbSpeaker");
    auto* card = dialog.findChild<QRadioButton*>("rbDirectSound");
    auto* rate22 = dialog.findChild<QRadioButton*>("rb22");
    auto* rate44 = dialog.findChild<QRadioButton*>("rb44");
    auto* bits8 = dialog.findChild<QRadioButton*>("rb8bit");
    auto* bits16 = dialog.findChild<QRadioButton*>("rb16bit");
    auto* mono = dialog.findChild<QRadioButton*>("rbMono");
    auto* stereo = dialog.findChild<QRadioButton*>("rbStereo");
    auto* volume = dialog.findChild<QSlider*>("slVolume");
    auto* volumeLabel = dialog.findChild<QLabel*>("lVolume");
    auto* sync = dialog.findChild<QSlider*>("slBufferSync");
    auto* syncLabel = dialog.findChild<QLabel*>("lBufferSync");
    const bool found = none && speaker && card && rate22 && rate44 && bits8 && bits16 && mono && stereo && volume
                       && volumeLabel && sync && syncLabel;
    CHECK(found);
    if (!found)
        return;

    CHECK(card->isChecked() && rate44->isChecked() && bits16->isChecked() && stereo->isChecked());
    CHECK(!speaker->isEnabled());  // no PC speaker here
    CHECK_EQ(volume->value(), 9);
    CHECK(volumeLabel->text() == "9");
    CHECK_EQ(sync->value(), 4);
    CHECK(syncLabel->text() == "0.4");
    CHECK(dialog.settings() == settings);

    // Without the sound card its options mean nothing.
    none->setChecked(true);
    CHECK(!rate22->isEnabled() && !bits8->isEnabled() && !mono->isEnabled() && !volume->isEnabled());
    CHECK(!dialog.settings().soundOn);
    card->setChecked(true);
    CHECK(rate22->isEnabled() && volume->isEnabled());

    rate22->setChecked(true);
    bits8->setChecked(true);
    mono->setChecked(true);
    volume->setValue(3);
    sync->setValue(15);
    CHECK(syncLabel->text() == "1.5");
    const Settings changed = dialog.settings();
    CHECK(changed.soundOn);
    CHECK_EQ(changed.soundRate, 22050);
    CHECK(!changed.sound16Bit && !changed.soundStereo);
    CHECK_EQ(changed.soundVolume, 3);
    CHECK_EQ(changed.soundBufferSync, 15);

    // Kept under WinAPE's keys where it has them.
    CHECK(changed.save());
    tuxape::IniFile ini;
    CHECK(ini.load(Settings::file().toStdString()));
    CHECK(ini.get("Configuration", "Sound Mode") == "2");
    CHECK(ini.get("Configuration", "Sound Bits") == "8");
    CHECK(ini.get("Configuration", "Sound Stereo") == "false");
    CHECK(ini.get("Configuration", "Sound Volume") == "3");
    CHECK(ini.get("Configuration", "Sound Frame Delay") == "1.5");
    Settings again;
    again.load();
    CHECK(again == changed);
    // WinAPE.ini as it comes: the sound card, 8 bits, stereo, full volume.
    if (haveWinApe()) {
        QFile::remove(Settings::file());
        CHECK(QFile::copy(QStringLiteral(TUXAPE_WINAPE_DIR "/WinAPE.ini"), Settings::file()));
        again.load();
        CHECK(again.soundOn && !again.sound16Bit && again.soundStereo);
        CHECK_EQ(again.soundVolume, 15);
        CHECK_EQ(again.soundBufferSync, 0);
        QFile::remove(Settings::file());
    }

    // The drives can be heard too.
    for (const char* name : {"ckDiscSound"}) {
        const QWidget* widget = dialog.findChild<QWidget*>(name);
        CHECK(widget && widget->isEnabled());
    }
    // The tape can be heard while it loads.
    {
        const auto* tapeSound = dialog.findChild<QCheckBox*>("ckTapeSound");
        CHECK(tapeSound && tapeSound->isEnabled() && tapeSound->isChecked());
    }
    // The DMP2000 too, as it leaves the factory; kept with the other sounds,
    // and read where it was kept before, with the DMP2000's settings.
    {
        auto* printerSound = dialog.findChild<QCheckBox*>("ckPrinterSound");
        CHECK(printerSound && printerSound->isEnabled() && printerSound->isChecked());
        if (printerSound) {
            printerSound->setChecked(false);
            Settings quiet = dialog.settings();
            CHECK(!quiet.printerSounds);
            CHECK(quiet.save());
            Settings read;
            read.load();
            CHECK(!read.printerSounds);
            printerSound->setChecked(true);
            QFile ini(Settings::file());
            CHECK(ini.open(QIODevice::WriteOnly | QIODevice::Truncate));
            ini.write("[DMP2000]\nSounds=0\n");
            ini.close();
            Settings old;
            old.load();
            CHECK(!old.printerSounds);
            QFile::remove(Settings::file());
        }
    }
    // The keyboard is heard unless told not to be; the noises have a volume
    // of their own, beside the CPC's, which means nothing without the card.
    {
        auto* keyboardSound = dialog.findChild<QCheckBox*>("ckKeyboardSound");
        auto* noises = dialog.findChild<QSlider*>("slNoiseVolume");
        auto* noisesLabel = dialog.findChild<QLabel*>("lNoiseVolume");
        CHECK(keyboardSound && noises && noisesLabel);
        if (keyboardSound && noises && noisesLabel) {
            CHECK(keyboardSound->isEnabled() && keyboardSound->isChecked());
            CHECK_EQ(noises->value(), 15);
            CHECK(noisesLabel->text() == "15");
            CHECK_EQ(noises->isEnabled(), card->isChecked());
            keyboardSound->setChecked(false);
            noises->setValue(4);
            CHECK(noisesLabel->text() == "4");
            CHECK(dialog.settings().save());
            Settings read;
            read.load();
            CHECK(!read.keyboardSounds && read.noiseVolume == 4);
            keyboardSound->setChecked(true);
            noises->setValue(15);
            QFile::remove(Settings::file());
        }
    }

    if (!picture.isEmpty()) {
        SetupDialog fresh((Settings()));
        fresh.showPage(SetupDialog::Sound);
        fresh.show();
        QApplication::processEvents();
        CHECK(fresh.grab().save(picture));
    }
}

// A ROM image from a file of the user's choosing ("Select File..."). The
// file window takes the focus from the cell's list, and the table closes
// and deletes a list that has lost it: the window must not be opened by
// the list, which would not be there any more when it returns.
void testRomFile(const QString& folder)
{
    const QString file = folder + "/Chosen.rom";
    {
        QFile image(file);
        CHECK(image.open(QIODevice::WriteOnly));
        image.write(QByteArray(16384, '\xFF'));
    }
    // The user's own ROM folder, when there is one, is where the window
    // starts; then where a file was last taken.
    const QString own = folder + "/own";
    CHECK(QDir().mkpath(own + "/drawing"));
    const QByteArray ownBefore = qgetenv("TUXAPE_USER_ROM_DIR");
    qputenv("TUXAPE_USER_ROM_DIR", own.toLocal8Bit());

    SetupDialog dialog{Settings()};
    dialog.showPage(SetupDialog::Memory);
    dialog.show();
    auto* roms = dialog.findChild<QTableWidget*>("ogROMs");
    CHECK(roms != nullptr);
    if (!roms)
        return;

    // What the file window is asked when it comes: nothing (it is closed)
    // or the file named.
    QString answer, startedIn;
    int windows = 0;
    QTimer watch;
    QObject::connect(&watch, &QTimer::timeout, [&] {
        auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        if (!files)
            return;
        watch.stop();
        ++windows;
        startedIn = files->directory().absolutePath();
        auto* name = files->findChild<QLineEdit*>("fileNameEdit");
        if (answer.isEmpty() || !name)
            return files->close(), void();
        name->setText(answer);
        static_cast<QDialog*>(files)->accept();
    });
    const auto choose = [&](int row, const QString& what) {
        answer = what;
        dialog.activateWindow();  // back from the file window
        CHECK(QTest::qWaitForWindowActive(&dialog));
        roms->setCurrentCell(row, 1);  // going to a cell opens its list
        QPointer<QComboBox> list = roms->findChild<QComboBox*>();
        CHECK(list != nullptr);
        if (!list)
            return;
        CHECK(list->hasFocus());
        watch.start(20);
        QTest::keyClick(list, Qt::Key_End);  // the last of the list, as from the keyboard
        CHECK(QTest::qWaitFor([&] { return !watch.isActive(); }, 5000));
        watch.stop();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        CHECK(list.isNull());  // the list is closed either way
        roms->setCurrentCell(row, 0);
    };

    choose(3, file);
    CHECK_EQ(windows, 1);
    CHECK(startedIn == own);
    CHECK(dialog.rom(3) == file);

    // No file chosen: the place keeps what it had.
    choose(3, QString());
    CHECK_EQ(windows, 2);
    CHECK(startedIn == folder);  // where the last one was
    CHECK(dialog.rom(3) == file);
    choose(4, QString());
    CHECK_EQ(windows, 3);
    CHECK(dialog.rom(4).isEmpty());

    // A file of the user's folder that its name finds goes by that name,
    // as those of the list do.
    const QString drawing = own + "/drawing/Draw.ROM";
    CHECK(QFile::copy(file, drawing));
    choose(5, drawing);
    CHECK_EQ(windows, 4);
    CHECK(dialog.rom(5) == "Draw");
    CHECK(dialog.rom(3) == file);

    if (ownBefore.isNull())
        qunsetenv("TUXAPE_USER_ROM_DIR");
    else
        qputenv("TUXAPE_USER_ROM_DIR", ownBefore);
}

// The Dandanator's frame on the Expansions page: its cartridge's file and
// the button held at a reset, kept in the settings file; its slots listed;
// and in the machine, the cartridge read from that file.
void testDandanatorFrame(const QString& folder)
{
    using tuxape::Card;
    Settings settings;
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Expansions);
    auto* box = dialog.findChild<QGroupBox*>("gbDandanator");
    auto* file = dialog.findChild<QLabel*>("lDandanatorFile");
    auto* place = dialog.findChild<QComboBox*>("cbCard2");
    const bool found = box && file && place && dialog.findChild<QRadioButton*>("rbDandanatorSlot31")
                       && dialog.findChild<QPushButton*>("bDandanatorFile")
                       && dialog.findChild<QPushButton*>("bDandanatorSlots");
    CHECK(found);
    if (!found)
        return;
    CHECK(!box->isEnabled() && file->text() == "(no cartridge: the machine starts on its own ROMs)");
    const int item = place->findData(static_cast<int>(Card::Dandanator));
    CHECK(item > 0 && place->itemText(item).startsWith("Dandanator"));
    place->setCurrentIndex(item);
    emit place->activated(item);
    CHECK(dialog.card(1) == Card::Dandanator && box->isEnabled());
    // Its frame opens as it is put in, and folds and unfolds at its title.
    auto* fold = dialog.findChild<QToolButton*>("tbFoldDandanator");
    CHECK(fold && fold->arrowType() == Qt::DownArrow && !box->isHidden());
    if (fold) {
        fold->click();
        CHECK(fold->arrowType() == Qt::RightArrow && box->isHidden());
        fold->click();
        CHECK(fold->arrowType() == Qt::DownArrow && !box->isHidden());
    }
    auto* xmemFold = dialog.findChild<QToolButton*>("tbFoldXMEM");
    CHECK(xmemFold && xmemFold->arrowType() == Qt::RightArrow);

    // A cartridge of two slots: a program in slot 0, a ROM in slot 1.
    QByteArray image(2 * 16384, '\0');
    image[0] = char(0xF3);
    image.replace(16384, 6, QByteArray::fromHex("01010400" "06C0"));
    image.replace(16384 + 6, 4, QByteArray("TES") + '\xD4');
    const QString cartridge = folder + "/game.des";
    QFile out(cartridge);
    CHECK(out.open(QIODevice::WriteOnly) && out.write(image) == image.size());
    out.close();
    dialog.setDandanatorFile(cartridge);
    dialog.setDandanatorBoot(tuxape::Dandanator::Boot::Slot31);
    CHECK(file->text() == QDir::toNativeSeparators(cartridge));
    const QStringList cartSlots = dialog.dandanatorSlots();
    CHECK_EQ(cartSlots.size(), 32);
    CHECK(cartSlots.value(0) == "Slot  0: in use");
    CHECK(cartSlots.value(1) == "Slot  1: ROM TEST");
    CHECK(cartSlots.value(2) == "Slot  2: (empty)");

    Settings shown = dialog.settings();
    CHECK(shown.machine.hasCard(Card::Dandanator));
    CHECK(shown.machine.dandanatorFile == cartridge.toStdString());
    CHECK(shown.machine.dandanatorBoot == tuxape::Dandanator::Boot::Slot31);
    CHECK(shown.save());
    QFile ini(Settings::file());
    CHECK(ini.open(QIODevice::ReadOnly));
    const QByteArray text = ini.readAll();
    ini.close();
    CHECK(text.contains("\r\nCard2=Dandanator\r\n"));
    CHECK(text.contains(QByteArray("\r\nDandanator File=") + cartridge.toUtf8() + "\r\n"));
    CHECK(text.contains("\r\nDandanator Boot=Slot 31\r\n"));
    Settings loaded;
    loaded.load();
    CHECK(loaded.machine == shown.machine);
    SetupDialog again(loaded);
    CHECK(again.card(1) == Card::Dandanator && again.dandanatorFile() == cartridge);
    CHECK(again.dandanatorBoot() == tuxape::Dandanator::Boot::Slot31);
    QFile::remove(Settings::file());

    // In the machine, started on slot 0.
    Emulator emulator;
    tuxape::MachineConfig machine = shown.machine;
    machine.dandanatorBoot = tuxape::Dandanator::Boot::Cartridge;
    emulator.setupMachine(machine, true);
    emulator.withMachine([&](tuxape::Cpc& cpc) {
        CHECK(cpc.dandanator() != nullptr);
        if (cpc.dandanator()) {
            CHECK_EQ(cpc.dandanator()->flash()[16384 + 6], 'T');
            CHECK_EQ(cpc.memory().read(0x0000), 0xF3);
        }
    });
    // With no cartridge chosen, on the machine's own firmware (LD BC,&7F89),
    // not on a blank flash.
    machine.dandanatorFile.clear();
    const bool firmware = emulator.setupMachine(machine, true).isEmpty();
    emulator.withMachine([&](tuxape::Cpc& cpc) {
        CHECK(cpc.dandanator() != nullptr);
        // (Without the ROM images, nothing to start on.)
        if (firmware)
            CHECK_EQ(cpc.memory().read(0x0000), 0x01);
    });
}

// The Expansions page, TuxAPE's own: the four places of a MotherX4 board,
// the X-MEM and its switches; what of it is kept in the settings file, and
// what reaches the machine.
void testExpansionsPage(const QString& folder, const QString& picture)
{
    using tuxape::Card;
    Settings settings;
    CHECK(!settings.machine.hasCard(Card::Xmem));
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Expansions);
    dialog.show();
    auto* tabs = dialog.findChild<QTabWidget*>("PageControl");
    CHECK(tabs && tabs->tabText(SetupDialog::Expansions) == "Expansions");
    CHECK(tabs && tabs->currentIndex() == SetupDialog::Expansions);
    QComboBox* places[4] = {};
    for (int place = 0; place < 4; ++place)
        places[place] = dialog.findChild<QComboBox*>(QString("cbCard%1").arg(place + 1));
    auto* box = dialog.findChild<QGroupBox*>("gbXMEM");
    auto* file = dialog.findChild<QLabel*>("lXmemFlash");
    auto* total = dialog.findChild<QLabel*>("lTotalRAM");
    auto* ram64 = dialog.findChild<QRadioButton*>("rb64K");
    const auto button = [&](const char* name) { return dialog.findChild<QRadioButton*>(name); };
    const bool found = places[0] && places[1] && places[2] && places[3] && box && file && total && ram64
                       && button("rbXmemCpcOff") && button("rbXmemCpcOn") && button("rbXmemBootOn")
                       && button("rbXmemRomOn") && button("rbXmemReadOff");
    CHECK(found);
    if (!found)
        return;

    // Nothing on the port to begin with, and nothing of the card to set.
    for (QComboBox* place : places)
        CHECK(place->count() >= 2 && place->currentIndex() == 0 && place->itemText(0) == "(Empty)");
    CHECK(places[0]->itemText(1).startsWith("X-MEM") && places[0]->itemText(2).startsWith("X-MASS"));
    auto* discBox = dialog.findChild<QGroupBox*>("gbXMASS");
    auto* discFile = dialog.findChild<QLabel*>("lXmassDisc");
    CHECK(discBox && discFile && !discBox->isEnabled() && dialog.xmassDisc().isEmpty());
    CHECK(!box->isEnabled());
    CHECK(total->text() == "128K");
    CHECK(dialog.xmemFlash().isEmpty());

    // The card in a place: its switches as the board has them when new, a
    // file for its flash memory beside the settings, and its RAM counted.
    places[1]->setCurrentIndex(1);
    emit places[1]->activated(1);
    CHECK(dialog.card(1) == Card::Xmem && box->isEnabled());
    CHECK(button("rbXmemCpcOn")->isChecked() && button("rbXmemCpcOn")->text() == "6128");
    CHECK(!button("rbXmemBootOn")->isChecked() && button("rbXmemBootOn")->text() == "ROM");
    CHECK(!button("rbXmemRomOn")->isChecked() && button("rbXmemRomOn")->text() == "FREE");
    CHECK(!button("rbXmemReadOff")->isChecked() && button("rbXmemReadOff")->text() == "NO");
    CHECK(dialog.xmemFlash() == Settings::xmemFlashFile());
    CHECK(Settings::xmemFlashFile() == folder + "/sub/xmem.flash");
    // In a folder made by tools/make-dist.sh, what the cards keep goes
    // into "img" beside the program, and the user's profiles into its
    // "profile", with TuxAPE's.
    {
        const QDir beside(QCoreApplication::applicationDirPath());
        const bool hadImg = beside.exists("img"), hadProfile = beside.exists("profile");
        CHECK(beside.mkpath("img") && beside.mkpath("profile"));
        CHECK(Settings::xmemFlashFile() == beside.filePath("img/xmem.flash"));
        CHECK(Settings::xmassDiscFile() == beside.filePath("img/xmass.img"));
        CHECK(Settings::userProfileFolder() == beside.filePath("profile"));
        if (!hadImg)
            beside.rmdir("img");
        if (!hadProfile)
            beside.rmdir("profile");
        CHECK(Settings::xmemFlashFile() == folder + "/sub/xmem.flash");
    }
    CHECK(file->text() == QDir::toNativeSeparators(dialog.xmemFlash()));
    CHECK(total->text() == "576K");
    // On 464 in a 6128 it is the same; on 6128 in a machine of 64K the
    // first bank is nobody's.
    button("rbXmemCpcOff")->click();
    CHECK(total->text() == "576K");
    ram64->click();
    CHECK(total->text() == "576K");
    button("rbXmemCpcOn")->click();
    CHECK(total->text() == "512K");
    // There is one such card: put in another place, it leaves the first.
    places[3]->setCurrentIndex(1);
    emit places[3]->activated(1);
    CHECK(dialog.card(3) == Card::Xmem && dialog.card(1) == Card::None && box->isEnabled());
    dialog.setCard(0, Card::Xmem);
    CHECK(dialog.card(0) == Card::Xmem && dialog.card(3) == Card::None);
    // An X-MASS beside it: its disc is a file beside the settings too.
    places[2]->setCurrentIndex(2);
    emit places[2]->activated(2);
    CHECK(dialog.card(2) == Card::Xmass && dialog.card(0) == Card::Xmem);
    CHECK(discBox && discBox->isEnabled() && box->isEnabled());
    CHECK(dialog.xmassDisc() == Settings::xmassDiscFile() && Settings::xmassDiscFile() == folder + "/sub/xmass.img");
    CHECK(discFile && discFile->text() == QDir::toNativeSeparators(dialog.xmassDisc()));
    CHECK(total->text() == "512K");  // it brings no RAM
    if (!picture.isEmpty())
        dialog.grab().save(picture);

    button("rbXmemBootOn")->click();
    button("rbXmemRomOn")->click();
    dialog.setXmemFlash(folder + "/mine.flash");
    Settings shown = dialog.settings();
    CHECK(shown.machine.cards[0] == Card::Xmem && shown.machine.hasCard(Card::Xmem));
    CHECK(shown.machine.xmem == (tuxape::Xmem::Switches{true, true, true, true}));
    CHECK(shown.machine.xmemFlash == (folder + "/mine.flash").toStdString());

    // In the file, under the names the board has for them.
    CHECK(shown.save());
    QFile ini(Settings::file());
    CHECK(ini.open(QIODevice::ReadOnly));
    const QByteArray text = ini.readAll();
    ini.close();
    CHECK(text.contains("\r\n[Expansions]\r\n"));
    CHECK(text.contains("\r\nCard1=X-MEM\r\n") && text.contains("\r\nCard2=\r\n"));
    CHECK(text.contains("\r\nCard3=X-MASS\r\n"));
    CHECK(text.contains(QByteArray("\r\nX-MASS Disc=") + Settings::xmassDiscFile().toUtf8() + "\r\n"));
    CHECK(text.contains("\r\nX-MEM CPC=6128\r\n") && text.contains("\r\nX-MEM BOOT=ROM\r\n"));
    CHECK(text.contains("\r\nX-MEM ROM=FREE\r\n") && text.contains("\r\nX-MEM READ ROM=YES\r\n"));
    Settings loaded;
    loaded.load();
    CHECK(loaded.machine == shown.machine);
    // And back in the window. The card taken out, its settings stay for
    // when it comes back.
    SetupDialog again(loaded);
    CHECK(again.card(0) == Card::Xmem && again.xmemSwitches() == shown.machine.xmem);
    CHECK(again.card(2) == Card::Xmass && again.xmassDisc() == Settings::xmassDiscFile());
    CHECK(again.xmemFlash() == folder + "/mine.flash");
    again.setCard(0, Card::None);
    CHECK(!again.settings().machine.hasCard(Card::Xmem));
    CHECK(again.settings().machine.xmem.bootRom && again.xmemFlash() == folder + "/mine.flash");
    QFile::remove(Settings::file());

    // In the machine: the card's RAM and ROMs, without a reset; and what
    // is written in its flash memory is in its file when TuxAPE ends.
    {
        Emulator emulator;
        tuxape::MachineConfig machine = shown.machine;
        machine.xmem.bootRom = false;
        emulator.setupMachine(machine, false);
        CHECK(emulator.machine().hasCard(Card::Xmem));
        const std::vector<uint8_t> rom(tuxape::Xmem::kRomSize, 0x5A);
        emulator.withMachine([&](tuxape::Cpc& cpc) {
            CHECK(cpc.ide() != nullptr && cpc.in(0xFD0F) == 0x50);
            CHECK(cpc.xmem() != nullptr);
            CHECK_EQ(cpc.memory().ramSizeKb(), 512);
            if (cpc.xmem())
                cpc.xmem()->setRom(12, rom);
        });
        CHECK(!QFile::exists(folder + "/mine.flash"));
    }
    QFile flash(folder + "/mine.flash");
    CHECK(flash.open(QIODevice::ReadOnly));
    QByteArray kept = flash.readAll();
    flash.close();
    CHECK(kept.size() == 512 * 1024 && kept[12 * 16384] == 0x5A && kept[11 * 16384] == char(0xFF));

    // "ROMs...": what the flash memory holds, as its file has it. A ROM
    // tells its kind, its version and its name; a firmware is known by how
    // it starts.
    const QByteArray unidos = QByteArray::fromHex("01010400" "10C0") + QByteArray(10, '\0') + "UNIDO" + '\xD3';
    kept.replace(5 * 16384, unidos.size(), unidos);
    kept.replace(7 * 16384, 3, QByteArray::fromHex("01897F"));
    kept.replace(0 * 16384, 6, QByteArray::fromHex("80010200" "06C0"));
    kept.replace(0 * 16384 + 6, 5, QByteArray("BASI") + '\xC3');
    CHECK(flash.open(QIODevice::WriteOnly));
    flash.write(kept);
    flash.close();
    SetupDialog card(shown);
    const QStringList roms = card.xmemRoms();
    CHECK_EQ(roms.size(), 32);  // the lower ROM, and ROMs 0 to 31 but 7
    CHECK(roms.value(0) == "Lower: a firmware");
    CHECK(roms.value(1) == "0: BASIC  1.20 (BASIC)");
    CHECK(roms.value(2) == "1: (empty)");
    CHECK(roms.value(6) == "5: UNIDOS  1.40 (background)");
    CHECK(roms.value(7) == "6: (empty)" && roms.value(8) == "8: (empty)" && roms.value(31) == "31: (empty)");
    CHECK(roms.value(12) == "12: (empty)");  // &5A all through is no ROM
    auto* showRoms = card.findChild<QPushButton*>("bXmemRoms");
    CHECK(showRoms != nullptr);
    if (showRoms) {
        int listed = -1;
        QTimer::singleShot(100, [&] {
            QWidget* modal = QApplication::activeModalWidget();
            if (modal && modal->objectName() == "XmemRoms") {
                if (auto* list = modal->findChild<QListWidget*>("lbXmemRoms"))
                    listed = list->count();
                modal->close();
            }
        });
        showRoms->click();
        CHECK_EQ(listed, 32);
    }

    // The Memory page's list says which of its ROMs the card has taken:
    // greyed, with what the card holds there, and not to be changed. With
    // BOOT on ROM that is every row but ROM 7's.
    card.showPage(SetupDialog::Memory);
    card.show();
    auto* list = card.findChild<QTableWidget*>("ogROMs");
    auto* note = card.findChild<QLabel*>("lXmemTakes");
    const auto cardButton = [&](const char* name) { return card.findChild<QRadioButton*>(name); };
    CHECK(list && note && cardButton("rbXmemBootOff") && cardButton("rbXmemReadOff") && cardButton("rbXmemReadOn"));
    if (list && note && cardButton("rbXmemBootOff") && cardButton("rbXmemReadOff") && cardButton("rbXmemReadOn")) {
        CHECK(card.xmemSwitches().bootRom && card.xmemSwitches().readRom);
        CHECK(note->isVisible());
        for (int row = 0; row <= 16; ++row)
            CHECK(card.xmemTakesRow(row) == (row != 8));
        CHECK(card.xmemRowText(0) == "X-MEM: a firmware");
        CHECK(card.xmemRowText(1) == "X-MEM: BASIC  1.20");
        CHECK(card.xmemRowText(2) == "X-MEM: (empty)");
        CHECK(card.xmemRowText(6) == "X-MEM: UNIDOS  1.40");
        // What the row is drawn with: that text, greyed.
        QStyleOptionViewItem option;
        option.initFrom(list);
        option.state |= QStyle::State_Enabled;
        struct Shown : QStyledItemDelegate {
            using QStyledItemDelegate::initStyleOption;
        };
        const auto drawn = [&](int row) {
            QStyleOptionViewItem copy = option;
            (static_cast<Shown*>(static_cast<QStyledItemDelegate*>(list->itemDelegateForColumn(1)))->*(&Shown::initStyleOption))(
                &copy, list->model()->index(row, 1));
            return copy;
        };
        // In italics, and in a grey that still reads on the list's ground.
        const QColor ground = option.palette.color(QPalette::Base);
        CHECK(drawn(6).text == "X-MEM: UNIDOS  1.40" && drawn(6).font.italic());
        CHECK(drawn(6).palette.color(QPalette::Text) != drawn(8).palette.color(QPalette::Text));
        CHECK(contrastRatio(drawn(6).palette.color(QPalette::Text), ground) >= kTextContrast);
        CHECK(drawn(8).text == "AMSDOS" && !drawn(8).font.italic());  // ROM 7: the machine's own
        // No list opens on such a row; one does on ROM 7's.
        list->setCurrentCell(6, 1);
        CHECK(list->findChild<QComboBox*>() == nullptr);
        list->setCurrentCell(8, 1);
        CHECK(list->findChild<QComboBox*>() != nullptr);
        list->setCurrentCell(8, 0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        // The name the row had is kept under the card's.
        card.setRom(6, "PARADOS");
        CHECK(card.xmemRowText(6) == "X-MEM: UNIDOS  1.40" && card.rom(6) == "PARADOS");
        CHECK(card.settings().machine.upperRoms[5] == "PARADOS");
        if (!picture.isEmpty())
            card.grab().save(QString(picture).replace("expansions", "memory_xmem"));

        // BOOT on CPC: the firmware and ROM 0 are the machine's again.
        cardButton("rbXmemBootOff")->click();
        CHECK(!card.xmemTakesRow(0) && !card.xmemTakesRow(1) && card.xmemTakesRow(2) && !card.xmemTakesRow(8));
        CHECK(card.xmemTakesRow(9) && card.xmemTakesRow(32) && !card.xmemTakesRow(33));
        CHECK(drawn(1).text == "BASIC1-1" && note->isVisible());
        // READ ROM on NO, or the card out: all of them are, and the page
        // shows its own names.
        cardButton("rbXmemReadOff")->click();
        CHECK(!card.xmemTakesRow(2) && !card.xmemTakesRow(6) && !note->isVisible());
        CHECK(drawn(6).text == "PARADOS" && !drawn(6).font.italic());
        cardButton("rbXmemReadOn")->click();
        CHECK(card.xmemTakesRow(6) && note->isVisible());
        card.setCard(0, Card::None);
        CHECK(!card.xmemTakesRow(6) && !note->isVisible());
        card.setCard(1, Card::Xmem);
        CHECK(card.xmemTakesRow(6) && note->isVisible());
    }

    // A ROM put in a place from the window, as a programmer would: it shows
    // at once, here and on the Memory page; the card's file has it once the
    // window is accepted, which is the main window's doing.
    const QString romFile = folder + "/catrun.rom";
    QByteArray catrun = QByteArray::fromHex("01010100" "06C0") + "CATRU" + '\xCE';
    catrun.resize(16384, '\0');
    {
        QFile out(romFile);
        CHECK(out.open(QIODevice::WriteOnly));
        out.write(catrun);
    }
    CHECK(card.xmemEdits().empty());
    CHECK(card.loadXmemRom(5, romFile));
    CHECK(card.xmemRoms().value(6) == "5: CATRUN  1.10 (background)");
    CHECK(card.xmemRowText(6) == "X-MEM: CATRUN  1.10");
    CHECK(!card.loadXmemRom(6, folder + "/no such.rom") && !card.loadXmemRom(32, romFile));
    card.eraseXmemRom(0);
    CHECK(card.xmemRoms().value(1) == "0: (empty)");
    CHECK(card.xmemEdits().size() == 2 && card.xmemEdits()[5] == catrun && card.xmemEdits()[0].isEmpty());
    {
        QFile now(folder + "/mine.flash");
        CHECK(now.open(QIODevice::ReadOnly));
        CHECK(now.readAll().mid(5 * 16384 + 16, 6) == QByteArray("UNIDO") + '\xD3');  // not in the file yet
    }
    // The window's buttons work on the row chosen.
    if (showRoms) {
        QTimer::singleShot(100, [&] {
            QWidget* modal = QApplication::activeModalWidget();
            auto* list = modal ? modal->findChild<QListWidget*>("lbXmemRoms") : nullptr;
            auto* load = modal ? modal->findChild<QPushButton*>("bXmemLoadRom") : nullptr;
            auto* erase = modal ? modal->findChild<QPushButton*>("bXmemEraseRom") : nullptr;
            if (list && load && erase) {
                list->setCurrentRow(13);  // ROM 13: the row is the ROM's number from 8 on
                if (erase->isEnabled() && load->isEnabled())
                    erase->click();
                list->setCurrentRow(0);  // the lower ROM is the flash's place 7
                erase->click();
            }
            if (modal)
                modal->close();
        });
        showRoms->click();
        CHECK(card.xmemEdits().count(13) == 1 && card.xmemEdits().count(7) == 1 && card.xmemEdits().count(0) == 1);
        CHECK(card.xmemRoms().value(0) == "Lower: (empty)");
    }
    // In the machine: the card has them, and its file; without the card,
    // the file all the same.
    {
        Emulator emulator;
        tuxape::MachineConfig machine = shown.machine;
        emulator.setupMachine(machine, false);
        CHECK(emulator.writeXmemRoms(card.xmemEdits(), folder + "/mine.flash"));
        emulator.withMachine([&](tuxape::Cpc& cpc) {
            CHECK(cpc.xmem() && cpc.xmem()->romInfo(5).name == "CATRUN" && !cpc.xmem()->romInfo(0).present);
            CHECK(cpc.xmem() && !cpc.xmem()->romInfo(7).present && !cpc.xmem()->changed());
        });
        QFile now(folder + "/mine.flash");
        CHECK(now.open(QIODevice::ReadOnly));
        CHECK(now.readAll().mid(5 * 16384 + 6, 6) == QByteArray("CATRU") + '\xCE');
        now.close();
        machine.cards = {};
        emulator.setupMachine(machine, false);
        CHECK(emulator.writeXmemRoms({{9, catrun}}, folder + "/mine.flash"));
        CHECK(now.open(QIODevice::ReadOnly));
        const QByteArray all = now.readAll();
        CHECK(all.size() == 512 * 1024 && all.mid(9 * 16384 + 6, 5) == "CATRU" && all.mid(5 * 16384 + 6, 5) == "CATRU");
        CHECK(emulator.writeXmemRoms({}, QString()));
    }

    // No file yet: an erased card. What was put in the other file from
    // here stays with it.
    card.setXmemFlash(folder + "/none.flash");
    CHECK(card.xmemRoms().value(0) == "Lower: (empty)" && card.xmemRoms().size() == 32);
    CHECK(card.xmemRowText(6) == "X-MEM: (empty)" && card.xmemEdits().empty());
}

// Profiles and the cards: the Expansions page is saved with the ROMs and
// read with them.
void testCardProfiles(const QString& folder)
{
    using tuxape::Card;
    Settings fitted;
    fitted.machine.cards = {Card::Xmass, Card::None, Card::Xmem, Card::None};
    fitted.machine.xmem = {false, true, true, false};
    fitted.machine.xmemFlash = (folder + "/profile.flash").toStdString();
    fitted.machine.xmassDisc = (folder + "/profile.img").toStdString();
    fitted.machine.upperRoms[5] = "PARADOS";

    // A machine's profile (the CRTC, the RAM, the ROMs: what is ticked to
    // begin with) holds the cards, their settings and their files.
    const QString machineProfile = folder + "/with cards.tpf";
    CHECK(fitted.saveProfile(machineProfile, ProfilePartsDialog().parts()));
    QFile file(machineProfile);
    CHECK(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    file.close();
    CHECK(text.contains("\r\n[Expansions]\r\n"));
    CHECK(text.contains("\r\nCard1=X-MASS\r\n") && text.contains("\r\nCard3=X-MEM\r\n"));
    CHECK(text.contains("\r\nX-MEM CPC=464\r\n") && text.contains("\r\nX-MEM BOOT=ROM\r\n"));
    CHECK(text.contains("\r\nX-MEM READ ROM=NO\r\n"));
    Settings plain;
    CHECK(plain.loadProfile(machineProfile));
    CHECK(plain.machine == fitted.machine);

    // One that holds other settings only says nothing of them: no word of
    // the cards in the file, and the cards are left as they are.
    const QString speedProfile = folder + "/speed only.tpf";
    CHECK(fitted.saveProfile(speedProfile, Settings::SpeedPart | Settings::SoundPart));
    QFile other(speedProfile);
    CHECK(other.open(QIODevice::ReadOnly));
    CHECK(!other.readAll().contains("Expansions"));
    other.close();
    Settings kept = fitted;
    CHECK(kept.loadProfile(speedProfile));
    CHECK(kept.machine == fitted.machine);

    // One of WinAPE's own names the ROMs and knows of no card: the machine
    // it describes has none. What the cards were set to is not forgotten.
    Settings stock = fitted;
    CHECK(stock.loadProfile(Settings::profileFolder() + "/CPC6128.tpf"));
    CHECK(!stock.machine.hasCard(Card::Xmem) && !stock.machine.hasCard(Card::Xmass));
    CHECK(stock.machine.upperRoms[5].empty() && stock.machine.upperRoms[7] == "AMSDOS");
    CHECK(stock.machine.xmem == fitted.machine.xmem && stock.machine.xmemFlash == fitted.machine.xmemFlash);

    // In the window: the profile chosen shows on the Expansions page, and
    // what the page shows is what the Save button's profile holds.
    SetupDialog dialog{Settings()};
    CHECK(dialog.card(2) == Card::None);
    CHECK(dialog.loadProfile(machineProfile));
    CHECK(dialog.card(0) == Card::Xmass && dialog.card(2) == Card::Xmem);
    CHECK(dialog.xmemSwitches() == fitted.machine.xmem);
    CHECK(dialog.xmemFlash() == folder + "/profile.flash" && dialog.xmassDisc() == folder + "/profile.img");
    auto* xmemBox = dialog.findChild<QGroupBox*>("gbXMEM");
    CHECK(xmemBox && xmemBox->isEnabled());
    dialog.setCard(1, Card::Xmem);  // moved to the second place
    const QString saved = folder + "/from the window.tpf";
    CHECK(dialog.saveProfile(saved, ProfilePartsDialog().parts()));
    Settings back;
    CHECK(back.loadProfile(saved));
    CHECK(back.machine.cards == (std::array<Card, 4>{Card::Xmass, Card::Xmem, Card::None, Card::None}));
    CHECK(back.machine.xmem == fitted.machine.xmem);
    CHECK(dialog.loadProfile(Settings::profileFolder() + "/CPC6128.tpf"));
    CHECK(dialog.card(0) == Card::None && dialog.card(1) == Card::None && xmemBox && !xmemBox->isEnabled());

    // The window that asks what a profile is to hold says the cards are
    // with the ROMs.
    ProfilePartsDialog parts;
    auto* tree = parts.findChild<QTreeWidget*>("tvSettings");
    CHECK(tree && tree->topLevelItemCount() == 5);
    if (tree && tree->topLevelItemCount() == 5) {
        QTreeWidgetItem* memory = tree->topLevelItem(3);
        CHECK(memory->childCount() == 2 && memory->child(1)->text(0) == "ROMs and Expansion Cards");
        CHECK(memory->child(1)->checkState(0) == Qt::Checked);
    }
}

// The Input page: the CPC's keyboard to click on, the PC keys of the key
// clicked, the joystick, and layouts in WinAPE's .kbd files.
void testInputPage(const QString& folder, const QString& picture)
{
    using tuxape::CpcKey;
    using tuxape::KeyMap;

    // Every key of the standard layout has a name to show, and no two keys
    // share one.
    const KeyMap standard;
    for (int state = 0; state < 2; ++state)
        for (int key = 0; key < tuxape::kCpcKeyCount; ++key)
            for (int alternative = 0; alternative < KeyMap::kAlternatives; ++alternative) {
                const uint8_t pcKey = standard.pcKey(state != 0, static_cast<CpcKey>(key), alternative);
                CHECK(pcKey == 0 || tuxape::pcKeyName(pcKey) != nullptr);
            }
    QStringList names;
    for (const uint8_t pcKey : tuxape::namedPcKeys())
        names << QString::fromLatin1(tuxape::pcKeyName(pcKey));
    CHECK(names.size() > 80);
    CHECK_EQ(names.removeDuplicates(), 0);
    CHECK(tuxape::pcKeyName(0) == nullptr);
    CHECK(QString::fromLatin1(tuxape::pcKeyName(tuxape::PcNum4)) == "Num 4");

    Settings settings;
    CHECK(settings.joystick);  // as in WinAPE
    SetupDialog dialog(settings);
    dialog.showPage(SetupDialog::Input);
    dialog.show();
    auto* tabs = dialog.findChild<QTabWidget*>("PageControl");
    auto* load = dialog.findChild<QPushButton*>("bLoadKeys");
    auto* save = dialog.findChild<QPushButton*>("bSaveKeys");
    auto* joystick = dialog.findChild<QCheckBox*>("ckJoystick");
    auto* mouse = dialog.findChild<QCheckBox*>("ckAMXMouse");
    QComboBox* off[3] = {dialog.findChild<QComboBox*>("cbKey1"), dialog.findChild<QComboBox*>("cbKey2"),
                         dialog.findChild<QComboBox*>("cbKey3")};
    QComboBox* on[3] = {dialog.findChild<QComboBox*>("cbKeyNL1"), dialog.findChild<QComboBox*>("cbKeyNL2"),
                        dialog.findChild<QComboBox*>("cbKeyNL3")};
    auto* escape = dialog.findChild<QAbstractButton*>("k66");
    auto* shift = dialog.findChild<QAbstractButton*>("k21");
    auto* shift2 = dialog.findChild<QAbstractButton*>("j21");
    auto* letterA = dialog.findChild<QAbstractButton*>("k69");
    auto* joyUp = dialog.findChild<QAbstractButton*>("k72");
    const bool found = tabs && load && save && joystick && mouse && off[0] && off[1] && off[2] && on[0] && on[1]
                       && on[2] && escape && shift && shift2 && letterA && joyUp;
    CHECK(found);
    if (!found)
        return;
    CHECK_EQ(tabs->currentIndex(), SetupDialog::Input);
    CHECK(joystick->isChecked());
    // The AMX mouse is there to tick, and kept with the settings.
    CHECK(mouse->isEnabled() && !mouse->isChecked());
    mouse->setChecked(true);
    CHECK(dialog.settings().amxMouse);
    mouse->setChecked(false);
    CHECK(!dialog.settings().amxMouse);
    // Load and Save belong to this page.
    CHECK(load->isVisible() && save->isVisible());
    dialog.showPage(SetupDialog::General);
    CHECK(!load->isVisible() && !save->isVisible());
    dialog.showPage(SetupDialog::Input);
    // The whole keyboard is there: 73 keys, the second SHIFT, and the
    // joystick's four directions and three buttons.
    CHECK_EQ(dialog.findChild<QWidget*>("pKeyboard")->findChildren<QAbstractButton*>().size(), 81);

    // Nothing clicked: nothing to change.
    CHECK_EQ(dialog.selectedCpcKey(), -1);
    CHECK(!off[0]->isEnabled() && !on[0]->isEnabled());
    CHECK(dialog.keyMap() == standard);

    // A key clicked shows the PC keys that press it.
    letterA->click();
    CHECK_EQ(dialog.selectedCpcKey(), static_cast<int>(CpcKey::A));
    CHECK(letterA->isChecked() && !escape->isChecked());
    CHECK(off[0]->isEnabled() && on[2]->isEnabled());
    CHECK(off[0]->currentText() == "A" && on[0]->currentText() == "A");
    CHECK(off[1]->currentText().isEmpty() && on[1]->currentText().isEmpty());
    // The two SHIFT keys are one.
    shift2->click();
    CHECK(shift->isChecked() && shift2->isChecked() && !letterA->isChecked());
    CHECK(off[0]->currentText() == "Left Shift" && off[1]->currentText() == "Right Shift");
    // The joystick is on the numeric keypad when Num Lock is off.
    joyUp->click();
    CHECK(off[0]->currentText() == "Num 8" && off[1]->currentText() == "Num 7" && off[2]->currentText() == "Num 9");
    CHECK(on[0]->currentText().isEmpty());

    // Choosing a PC key changes the layout, for that Num Lock state only.
    const int home = on[0]->findText("Home");
    CHECK(home > 0);
    on[0]->setCurrentIndex(home);
    emit on[0]->activated(home);
    CHECK_EQ(dialog.keyMap().pcKey(true, CpcKey::JoyUp, 0), tuxape::PcHome);
    CHECK_EQ(dialog.keyMap().pcKey(false, CpcKey::JoyUp, 0), tuxape::PcNum8);
    CHECK(!(dialog.keyMap() == standard));
    escape->click();
    joyUp->click();
    CHECK(on[0]->currentText() == "Home");
    // ...and choosing the empty line takes it away.
    on[0]->setCurrentIndex(0);
    emit on[0]->activated(0);
    CHECK(dialog.keyMap() == standard);

    // WinAPE's own layout file is the standard layout, but for COPY, which
    // it has on Alt; a layout saved is read back the same.
    off[2]->setCurrentIndex(off[2]->findText("Page Up"));
    emit off[2]->activated(off[2]->currentIndex());
    const KeyMap changed = dialog.keyMap();
    const QString path = folder + "/mine.kbd";
    CHECK(dialog.saveKeyboard(path));
    CHECK(dialog.settings().keyboardFile == path);
    if (haveWinApe()) {
        CHECK(dialog.loadKeyboard(QStringLiteral(TUXAPE_WINAPE_DIR "/default.kbd")));
        KeyMap winape = standard;
        for (const bool numLock : {false, true})
            winape.setPcKey(numLock, CpcKey::Copy, 0, tuxape::PcLeftAlt);
        CHECK(dialog.keyMap() == winape);
        CHECK(off[2]->currentText() == "Num 9");  // the lists follow
    }
    CHECK(dialog.loadKeyboard(path));
    CHECK(dialog.keyMap() == changed);
    CHECK(!dialog.loadKeyboard(folder + "/missing.kbd"));
    CHECK(!dialog.loadKeyboard(QStringLiteral(TUXAPE_WINAPE_DIR "/WinAPE.ini")));  // not a layout
    CHECK(dialog.keyMap() == changed);

    // The settings side: the joystick switch and the name of the layout,
    // and the layout in use kept beside the settings file.
    joystick->setChecked(false);
    Settings result = dialog.settings();
    CHECK(!result.joystick);
    CHECK(result.save());
    tuxape::IniFile ini;
    CHECK(ini.load(Settings::file().toStdString()));
    CHECK(ini.get("Configuration", "Joystick Enabled") == "false");
    CHECK(QString::fromStdString(ini.get("Configuration", "Keyboard File")) == path);
    Settings again;
    again.load();
    CHECK(again == result);
    KeyMap kept;
    CHECK(!Settings::loadKeyMap(kept));  // nothing saved yet
    CHECK(kept == standard);
    CHECK(Settings::saveKeyMap(changed));
    CHECK(Settings::loadKeyMap(kept));
    CHECK(kept == changed);
    QFile::remove(Settings::keyMapFile());
    QFile::remove(Settings::file());

    if (!picture.isEmpty()) {
        SetupDialog fresh((Settings()));
        fresh.showPage(SetupDialog::Input);
        fresh.show();
        fresh.selectCpcKey(static_cast<int>(CpcKey::JoyFire2));
        QApplication::processEvents();
        CHECK(fresh.grab().save(picture));
    }
}

void testDialog(const QString& picture)
{
    Settings settings;
    settings.crtcType = 2;
    settings.fastDisc = true;
    settings.speedPercent = 300;
    SetupDialog dialog(settings);
    dialog.show();

    auto* crtc = dialog.findChild<QComboBox*>("cbCRTCType");
    auto* fastDisc = dialog.findChild<QCheckBox*>("ckFastDisc");
    auto* speed = dialog.findChild<QSlider*>("slSpeed");
    auto* speedLabel = dialog.findChild<QLabel*>("lbSpeed");
    auto* every = dialog.findChild<QCheckBox*>("ckUseRate");
    auto* frames = dialog.findChild<QSpinBox*>("edRate");
    auto* tabs = dialog.findChild<QTabWidget*>("PageControl");
    CHECK(crtc && fastDisc && speed && speedLabel && every && frames && tabs);
    if (!(crtc && fastDisc && speed && speedLabel && every && frames && tabs))
        return;

    // It shows what it was given, under WinAPE's names.
    CHECK_EQ(crtc->count(), 5);
    CHECK(crtc->itemText(0) == "0 - HD6845S/UM6845");
    CHECK(crtc->itemText(3) == "3 - CPC+ ASIC");
    CHECK_EQ(crtc->currentIndex(), 2);
    CHECK(fastDisc->isChecked());
    CHECK_EQ(speed->value(), 300);
    CHECK_EQ(speed->minimum(), 5);
    CHECK_EQ(speed->maximum(), 1000);
    CHECK(speedLabel->text() == "300%");
    CHECK(!every->isChecked());
    CHECK_EQ(frames->value(), 50);
    CHECK(dialog.settings() == settings);

    // Dragged near 100 the slider settles there: the pointer could not
    // stop on it otherwise. The arrow keys still go by one, and the wheel
    // leaves the speed alone.
    speed->setSliderPosition(104);  // what a drag does
    CHECK_EQ(speed->value(), 100);
    CHECK(speedLabel->text() == "100%");
    speed->setSliderPosition(92);
    CHECK_EQ(speed->value(), 100);
    speed->setSliderPosition(120);
    CHECK_EQ(speed->value(), 120);
    speed->setValue(100);
    speed->triggerAction(QAbstractSlider::SliderSingleStepAdd);
    CHECK_EQ(speed->value(), 101);
    {
        QWheelEvent wheel(QPointF(5, 5), speed->mapToGlobal(QPointF(5, 5)), QPoint(), QPoint(0, 120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(speed, &wheel);
        CHECK_EQ(speed->value(), 101);
    }
    speed->setValue(300);

    // Six pages as in WinAPE; only the first is there yet. And a seventh,
    // TuxAPE's own, for its plugins (see gui_plugins).
    CHECK_EQ(tabs->count(), 8);
    CHECK(tabs->tabText(0) == "General");
    CHECK(tabs->tabText(3) == "Memory");
    CHECK(tabs->tabText(6) == "Plugins");
    CHECK(tabs->tabText(7) == "Expansions");
    CHECK(tabs->isTabEnabled(0));
    CHECK(tabs->isTabEnabled(1));
    CHECK(tabs->isTabEnabled(2));
    CHECK(tabs->isTabEnabled(3));
    CHECK(tabs->isTabEnabled(4));
    CHECK(tabs->isTabEnabled(5) && tabs->tabText(5) == "Other");
    dialog.showPage(SetupDialog::Other);
    CHECK_EQ(tabs->currentIndex(), 5);
    dialog.showPage(SetupDialog::General);
    CHECK_EQ(tabs->currentIndex(), 0);

    // The Other page: what is on the printer's port. A file's name is
    // only asked for when printing goes to one; the DMP2000 is there to
    // choose, the Symbiface still to come.
    {
        auto* disabled = dialog.findChild<QRadioButton*>("rbPrnDisabled");
        auto* digiblaster = dialog.findChild<QRadioButton*>("rbPrnDigiblaster");
        auto* hostPrinter = dialog.findChild<QRadioButton*>("rbPrnPrinter");
        auto* toFile = dialog.findChild<QRadioButton*>("rbPrnFile");
        auto* toAssembler = dialog.findChild<QRadioButton*>("rbPrnAssembler");
        auto* file = dialog.findChild<QLineEdit*>("edPrinterFile");
        auto* amDrum = dialog.findChild<QCheckBox*>("ckAmDrum");
        const bool there = disabled && digiblaster && hostPrinter && toFile && toAssembler && file && amDrum;
        CHECK(there);
        if (there) {
            CHECK(disabled->isChecked() && hostPrinter->isEnabled() && !file->isEnabled());
            CHECK(hostPrinter->text() == "DMP2000");
            CHECK(amDrum->isEnabled() && amDrum->isChecked());
            CHECK_EQ(dialog.settings().printerMode, Settings::PrinterDisabled);
            digiblaster->setChecked(true);
            CHECK_EQ(dialog.settings().printerMode, Settings::PrinterDigiblaster);
            toAssembler->setChecked(true);
            CHECK_EQ(dialog.settings().printerMode, Settings::PrinterAssembler);
            // The DMP2000's own window: there to open when it is chosen.
            auto* dmp2000 = dialog.findChild<QPushButton*>("bDmp2000");
            CHECK(dmp2000 && !dmp2000->isEnabled());
            hostPrinter->setChecked(true);
            CHECK(dialog.settings().printerMode == Settings::PrinterHost && !file->isEnabled());
            CHECK(dmp2000 && dmp2000->isEnabled());
            toFile->setChecked(true);
            CHECK(file->isEnabled());
            file->setText("/tmp/printed.txt");
            amDrum->setChecked(true);
            Settings chosen = dialog.settings();
            CHECK(chosen.printerMode == Settings::PrinterFile && chosen.printerFile == "/tmp/printed.txt" && chosen.amDrum);
            // Kept with the settings, and shown again.
            CHECK(chosen.save());
            Settings loaded;
            loaded.load();
            CHECK(loaded.printerMode == Settings::PrinterFile && loaded.printerFile == "/tmp/printed.txt" && loaded.amDrum);
            SetupDialog again(loaded);
            CHECK(again.findChild<QRadioButton*>("rbPrnFile")->isChecked());
            CHECK(again.findChild<QLineEdit*>("edPrinterFile")->text() == "/tmp/printed.txt");
            CHECK(again.findChild<QCheckBox*>("ckAmDrum")->isChecked());
            QFile::remove(Settings::file());
            disabled->setChecked(true);
            amDrum->setChecked(false);
            file->clear();
        }
        // The DMP2000's settings: as it leaves the factory, then as set,
        // kept with the others, and shown again.
        {
            Settings factory;
            Dmp2000Dialog window(factory);
            auto* paper = window.findChild<QComboBox*>("cbDmpPaper");
            auto* lever = window.findChild<QSpinBox*>("sbDmpLever");
            auto* country = window.findChild<QComboBox*>("cbDmpCountry");
            auto* beeper = window.findChild<QCheckBox*>("ckDs2_6");
            auto* crLf = window.findChild<QCheckBox*>("ckDs1_4");
            const bool all = paper && lever && country && beeper && crLf;
            // The sounds are not there: on the Sound page.
            CHECK(!window.findChild<QCheckBox*>("ckDmpSounds"));
            CHECK(all);
            if (all && !picture.isEmpty()) {
                window.show();
                QApplication::processEvents();
                CHECK(window.grab().save(QString(picture).replace("general.png", "dmp2000.png")));
            }
            if (all) {
                CHECK(paper->currentIndex() == 0 && lever->value() == 1);
                CHECK(country->currentIndex() == 0 && beeper->isChecked() && !crLf->isChecked());
                paper->setCurrentIndex(Settings::Dmp2000FanFold12);
                lever->setValue(3);
                country->setCurrentIndex(1);
                beeper->setChecked(false);
                crLf->setChecked(true);
                Settings set = factory;
                set.dmp2000Ds2 |= 1 << 2;  // DS2-3, not shown: kept as it was
                Dmp2000Dialog again(set);
                again.findChild<QComboBox*>("cbDmpCountry")->setCurrentIndex(1);
                again.store(set);
                CHECK(set.dmp2000Ds2 & 1 << 2);
                window.store(set);
                CHECK(set.dmp2000Paper == Settings::Dmp2000FanFold12 && set.dmp2000Lever == 3);
                CHECK(set.dmp2000Ds1 == (1 | 1 << 3) && set.dmp2000Ds2 == 0);
                const tuxape::Dmp2000::Switches switches = set.dmp2000Switches();
                CHECK(switches.country == 1 && switches.crLf && !switches.beeper);
                CHECK(set.dmp2000PaperSize() == tuxape::Dmp2000::fanFold(true));
                CHECK(std::fabs(set.dmp2000Impression() - 0.6) < 1e-9);
                CHECK(set.save());
                Settings loaded;
                loaded.load();
                CHECK(loaded.dmp2000Ds1 == set.dmp2000Ds1 && loaded.dmp2000Ds2 == set.dmp2000Ds2);
                CHECK(loaded.dmp2000Paper == set.dmp2000Paper && loaded.dmp2000Lever == 3);
                QFile::remove(Settings::file());
                // The Settings window gives back what its DMP2000 window
                // was given.
                SetupDialog shown(loaded);
                const Settings back = shown.settings();
                CHECK(back.dmp2000Ds1 == set.dmp2000Ds1 && back.dmp2000Paper == set.dmp2000Paper && back.dmp2000Lever == 3);
            }
        }
        for (const char* name : {"ckIDE", "ckRTC", "ckPS2Mouse", "ckAdjustMouse", "cbSmartWatch"}) {
            const QWidget* widget = dialog.findChild<QWidget*>(name);
            CHECK(widget && !widget->isEnabled());
        }
    }

    // What TuxAPE cannot do yet is greyed out.
    for (const char* name : {"ckDisableUpdate", "bUpdate"}) {
        const QWidget* widget = dialog.findChild<QWidget*>(name);
        CHECK(widget && !widget->isEnabled());
    }
    CHECK(dialog.findChild<QWidget*>("ckFlyback") && dialog.findChild<QWidget*>("ckFlyback")->isEnabled());
    // Turbo and the Plus's PPI are there to tick.
    for (const char* name : {"ckPlusPPI", "ckTurbo", "ckFourDrives"}) {
        const auto* box = dialog.findChild<QCheckBox*>(name);
        CHECK(box && box->isEnabled() && !box->isChecked());
    }

    // Either the speed or the number of frames is in charge.
    CHECK(speed->isEnabled());
    CHECK(!frames->isEnabled());
    every->setChecked(true);
    CHECK(!speed->isEnabled());
    CHECK(frames->isEnabled());
    frames->setValue(12);
    every->setChecked(false);
    CHECK(speed->isEnabled());

    crtc->setCurrentIndex(1);
    fastDisc->setChecked(false);
    speed->setValue(55);
    CHECK(speedLabel->text() == "55%");
    every->setChecked(true);
    const Settings changed = dialog.settings();
    CHECK_EQ(changed.crtcType, 1);
    CHECK(!changed.fastDisc);
    CHECK_EQ(changed.speedPercent, 55);
    CHECK(changed.displayEvery);
    CHECK_EQ(changed.displayEveryFrames, 12);

    if (!picture.isEmpty()) {
        every->setChecked(false);
        speed->setValue(100);
        crtc->setCurrentIndex(0);
        QApplication::processEvents();
        CHECK(dialog.grab().save(picture));
    }
}

}  // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    if (!haveWinApe())
        std::printf("WinAPE's files not found in %s: what reads them is left out\n", TUXAPE_WINAPE_DIR);

    // Never the user's own settings.
    QTemporaryDir folder;
    const QString path = folder.filePath("sub/TuxAPE.ini");
    Settings::setFile(path);
    CHECK(Settings::file() == path);
    useTestProfiles(folder.path());

    const QString prefix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    testSettingsFile(path);
    testMachineInSettingsFile(path);
    testThroughX11();
    testDialog(prefix.isEmpty() ? QString() : prefix + "general.png");
    testSoundPage(prefix.isEmpty() ? QString() : prefix + "sound.png");
    testMemoryPage(prefix.isEmpty() ? QString() : prefix + "memory.png");
    testRomFile(folder.path());
    testExpansionsPage(folder.path(), prefix.isEmpty() ? QString() : prefix + "expansions.png");
    testDandanatorFrame(folder.path());
    testCardProfiles(folder.path());
    testInputPage(folder.path(), prefix.isEmpty() ? QString() : prefix + "input.png");
    testKeyboards(prefix);
    testProfiles(folder.path(), prefix.isEmpty() ? QString() : prefix + "profile.png");

    Emulator emulator;
    if (!emulator.setupMachine(tuxape::CpcModel::Cpc6128).isEmpty()) {
        std::printf("ROM images not found; the rest is skipped\n");
        return checkSummary("gui_setup");
    }
    MainWindow window(&emulator);
    window.show();

    // The window starts with the defaults and reads no file by itself.
    CHECK(window.settings() == Settings());
    CHECK(emulator.crtcType() == tuxape::CrtcType::HD6845S);
    CHECK(!emulator.fastDisc());
    CHECK_EQ(emulator.speedPercent(), 100);
    CHECK_EQ(emulator.displayEvery(), 0);

    QAction* general = actionNamed(window, "General");
    QAction* display = actionNamed(window, "Display");
    QAction* sound = actionNamed(window, "Sound");
    QAction* memory = actionNamed(window, "Memory");
    CHECK(general && general->isEnabled());
    CHECK(display && display->isEnabled());
    CHECK(sound && sound->isEnabled());
    CHECK(memory && memory->isEnabled());
    QAction* input = actionNamed(window, "Input");
    QAction* other = actionNamed(window, "Other");
    CHECK(input && input->isEnabled());
    CHECK(other && other->isEnabled());
    if (!prefix.isEmpty()) {
        SetupDialog picture((Settings()));
        picture.showPage(SetupDialog::Other);
        picture.show();
        QTest::qWait(50);
        picture.grab().save(prefix + "other.png");
    }
    CHECK(emulator.machine() == tuxape::stockMachine(tuxape::CpcModel::Cpc6128));

    Settings settings;
    settings.crtcType = 1;
    settings.fastDisc = true;
    settings.speedPercent = 400;
    window.applySettings(settings);
    CHECK(window.settings() == settings);
    CHECK(emulator.crtcType() == tuxape::CrtcType::UM6845R);
    CHECK(emulator.fastDisc());
    CHECK_EQ(emulator.speedPercent(), 400);
    CHECK_EQ(emulator.displayEvery(), 0);

    // "Display Every": the machine runs flat out and still gets to its
    // prompt, on the chosen CRTC.
    settings.displayEvery = true;
    settings.displayEveryFrames = 10;
    window.applySettings(settings);
    CHECK_EQ(emulator.displayEvery(), 10);
    emulator.start();
    CHECK(QTest::qWaitFor(
        [&] {
            return emulator.withMachine([](tuxape::Cpc& cpc) { return tuxape::readScreenText(cpc); }).find("Ready")
                   != std::string::npos;
        },
        15000));
    CHECK(emulator.crtcType() == tuxape::CrtcType::UM6845R);

    // The two speeds of the Settings menu leave that mode, and are kept.
    QAction* normal = actionNamed(window, "Normal Speed (100%)");
    CHECK(normal && normal->isEnabled());
    if (normal)
        normal->trigger();
    CHECK_EQ(emulator.displayEvery(), 0);
    CHECK_EQ(emulator.speedPercent(), 100);
    Settings saved;
    saved.load();
    CHECK_EQ(saved.speedPercent, 100);
    CHECK(!saved.displayEvery);
    CHECK_EQ(saved.crtcType, 1);
    CHECK(saved.fastDisc);

    // Another machine is fitted without a reset, as in WinAPE: the CPC6128
    // goes on running, and the CPC464 shows at the next reset.
    auto screen = [&] {
        return emulator.withMachine([](tuxape::Cpc& cpc) { return tuxape::readScreenText(cpc); });
    };
    emulator.setSpeedPercent(1000);
    settings = window.settings();
    settings.machine = tuxape::stockMachine(tuxape::CpcModel::Cpc464);
    window.applySettings(settings);
    CHECK(emulator.machine() == settings.machine);
    CHECK(emulator.model() == tuxape::CpcModel::Cpc464);
    CHECK_EQ(emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.memory().ramSizeKb(); }), 64);
    CHECK(screen().find("BASIC 1.1") != std::string::npos);
    emulator.reset(true);
    CHECK(QTest::qWaitFor([&] { return screen().find("BASIC 1.0") != std::string::npos; }, 15000));
    CHECK(QTest::qWaitFor([&] { return screen().find("Ready") != std::string::npos; }, 15000));

    // The Display settings reach the picture and the window.
    testDisplayPage(emulator.frame(), prefix.isEmpty() ? QString() : prefix + "display.png");
    settings = window.settings();
    CHECK(window.menuBar()->isVisibleTo(&window));
    CHECK(window.screen()->sizeHint() == QSize(768, 540));
    CHECK(window.screen()->renderBothLines());
    CHECK(window.screen()->cursor().shape() == Qt::ArrowCursor);  // the pointer stays over the picture
    settings.monitorType = 1;
    settings.windowed.halfSize = true;
    settings.windowed.renderBothLines = false;
    settings.windowed.hideMenus = true;
    settings.windowed.hideMouse = true;
    settings.windowed.noRightClick = true;
    window.applySettings(settings);
    CHECK(!window.menuBar()->isVisibleTo(&window));
    CHECK(window.screen()->sizeHint() == QSize(384, 270));
    CHECK(!window.screen()->renderBothLines());
    CHECK(window.screen()->cursor().shape() == Qt::BlankCursor);
    CHECK(window.screen()->contextMenuPolicy() == Qt::NoContextMenu);
    // A green monitor: the pictures that follow have no red and no blue.
    emulator.autoType(QStringLiteral("PRINT 1\n"));
    CHECK(QTest::qWaitFor(
        [&] {
            const QImage image = emulator.frame();
            for (int y = 60; y < 200; y += 7)
                for (int x = 100; x < 600; x += 7)
                    if (qRed(image.pixel(x, y)) != 0 || qBlue(image.pixel(x, y)) != 0)
                        return false;
            return true;
        },
        15000));
    settings.windowed = Settings::WindowOptions();
    settings.monitorType = 0;
    window.applySettings(settings);
    CHECK(window.menuBar()->isVisibleTo(&window));
    CHECK(window.screen()->sizeHint() == QSize(768, 540));

    // Without the shader, the whole raster the tube draws, what the case
    // hides too: 1024 x 312, the part WinAPE shows in its middle (8
    // microseconds on either side, 21 lines above and under). Not with the
    // shader, nor when it is not wanted.
    {
        const QImage part = emulator.frame();
        settings.crtShader = false;
        settings.wholeRaster = true;
        window.applySettings(settings);
        CHECK(QTest::qWaitFor([&] { return window.screen()->sizeHint() == QSize(1024, 624); }, 2000));
        const QImage whole = emulator.frame();
        CHECK(whole.size() == QSize(1024, 312));
        CHECK(whole.copy(8 * 16, 21, 768, 270) == part.convertToFormat(whole.format()));
        // The machine running, the case's part is drawn: the border's
        // colour above the picture (the lines after the vertical sync's
        // black) and to its right (until the next line's sync).
        CHECK(QTest::qWaitFor(
            [&] {
                const QImage now = emulator.frame();
                const QRgb border = now.pixel(8 * 16 + 2, 21 + 2);
                return qBlue(border) > 0x40 && now.pixel(300, 16) == border && now.pixel(910, 86) == border
                       && now.pixel(300, 286) == border;
            },
            2000));
        // However large the window, the picture is 1, 1.5, 2... times its
        // size: every line of the CPC as many rows of the screen as the
        // others. At 1.535 times (a maximized window on a 1920 x 1080
        // screen) some took four rows, the others three.
        {
            ScreenWidget* screen = window.screen();
            const QSize before = screen->size();
            screen->resize(1853, 958);
            CHECK(screen->pictureRect() == QRect(158, 11, 1536, 936));
            screen->resize(1920, 1080);
            CHECK(screen->pictureRect() == QRect(192, 72, 1536, 936));
            screen->resize(2100, 1290);
            CHECK(screen->pictureRect() == QRect(26, 21, 2048, 1248));
            // Smaller than half: whatever fits.
            screen->resize(400, 300);
            CHECK(screen->pictureRect().width() == 400 && std::abs(screen->pictureRect().height() - 244) <= 1);
            screen->resize(before);
        }
        settings.wholeRaster = false;
        window.applySettings(settings);
        CHECK(QTest::qWaitFor([&] { return window.screen()->sizeHint() == QSize(768, 540); }, 2000));
        CHECK(emulator.frame().size() == QSize(768, 270));
        settings.wholeRaster = true;
        settings.crtShader = true;
        window.applySettings(settings);
        QTest::qWait(50);
        CHECK(emulator.frame().size() == QSize(768, 270));
    }

    // The Sound settings reach the machine: no sound made when none is
    // wanted, mono and the volume when it is.
    CHECK(emulator.soundOn());
    settings = window.settings();
    settings.soundOn = false;
    window.applySettings(settings);
    CHECK(!emulator.soundOn());
    CHECK(!emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.audio().enabled(); }));

    // The joystick: the host's stick and buttons hold the CPC's joystick
    // lines, together with whatever the keyboard holds.
    using tuxape::CpcKey;
    auto pressed = [&](CpcKey key) {
        return emulator.withMachine([key](tuxape::Cpc& cpc) { return cpc.keyboard().pressed(key); });
    };
    auto stick = [&](unsigned bits) { emulator.withMachine([&](tuxape::Cpc&) { emulator.applyJoystick(bits); }); };
    CHECK(emulator.joystickEnabled());
    emulator.releaseAllKeys();
    stick(HostJoystick::Up | HostJoystick::Fire1);
    CHECK(pressed(CpcKey::JoyUp) && pressed(CpcKey::JoyFire2));  // the main button is the firmware's "fire 2"
    CHECK(!pressed(CpcKey::JoyDown) && !pressed(CpcKey::JoyFire1));
    emulator.pcKeyEvent(tuxape::PcNum8, false, true);  // the keypad's "up" as well
    stick(HostJoystick::Right);
    CHECK(pressed(CpcKey::JoyUp) && pressed(CpcKey::JoyRight) && !pressed(CpcKey::JoyFire2));
    emulator.pcKeyEvent(tuxape::PcNum8, false, false);
    CHECK(!pressed(CpcKey::JoyUp));
    settings = window.settings();
    settings.joystick = false;
    window.applySettings(settings);
    CHECK(!emulator.joystickEnabled());
    CHECK(!pressed(CpcKey::JoyRight));  // let go with the switch
    CHECK_EQ(HostJoystick::directions(0, 0), 0u);
    CHECK_EQ(HostJoystick::directions(-32768, 4000), static_cast<unsigned>(HostJoystick::Left));
    CHECK_EQ(HostJoystick::directions(20000, -20000), static_cast<unsigned>(HostJoystick::Right | HostJoystick::Up));
    CHECK_EQ(HostJoystick::directions(0, 32767), static_cast<unsigned>(HostJoystick::Down));

    // Another keyboard layout takes effect at once.
    tuxape::KeyMap swapped;
    swapped.setPcKey(false, CpcKey::A, 0, tuxape::PcQ);
    swapped.setPcKey(false, CpcKey::Q, 0, tuxape::PcA);
    emulator.setKeyMap(swapped);
    CHECK(emulator.keyMap() == swapped);
    emulator.pcKeyEvent(tuxape::PcQ, false, true);
    CHECK(pressed(CpcKey::A) && !pressed(CpcKey::Q));
    emulator.pcKeyEvent(tuxape::PcQ, false, false);
    emulator.setKeyMap(tuxape::KeyMap());

    // A ROM image that cannot be read is named, and its place left empty.
    tuxape::MachineConfig broken = settings.machine;
    broken.upperRoms[4] = "NOPE";
    const QString error = emulator.setupMachine(broken, false);
    CHECK(error.contains("NOPE"));
    CHECK(emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.memory().hasUpperRom(0); }));
    CHECK(!emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.memory().hasUpperRom(4); }));

    emulator.stop();
    return checkSummary("gui_setup");
}

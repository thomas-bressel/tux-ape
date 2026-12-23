// The Disc Controller window (Debug menu): the controller of a 6128 driven
// through its ports as a disc routine drives it, and what the window says
// of it at each step: the main status register bit by bit, the command and
// its result named and decoded, SPECIFY as AMSDOS gives it, the seeks and
// their interrupts, a read started while a seek is not yet sensed ("sick
// mode"), the byte left waiting until it is lost, and the log of commands.
// Then a 6128 Plus, and a 464 Plus, which has none. Runs without a display
// (QT_QPA_PLATFORM=offscreen).
//
//   gui_fdc [prefix]   also saves the window, a read under way, as <prefix>fdc.png

#include <QApplication>
#include <QTableWidget>
#include <QTemporaryDir>

#include "check.h"
#include "core/cpc.h"
#include "core/disc.h"
#include "core/setup.h"
#include "emulator.h"
#include "fdcdialog.h"
#include "settings.h"

namespace {

// A routine's way: wait for RQM, then give a byte.
void give(tuxape::Cpc& cpc, std::initializer_list<uint8_t> values)
{
    for (const uint8_t value : values) {
        for (int i = 0; i < 1000 && !(cpc.in(0xFB7E) & 0x80); ++i)
            cpc.run(4);
        cpc.out(0xFB7F, value);
    }
}

// The result's bytes, as long as DIO says there are some.
std::vector<uint8_t> take(tuxape::Cpc& cpc)
{
    std::vector<uint8_t> out;
    for (int i = 0; i < 100000; ++i) {
        const uint8_t status = cpc.in(0xFB7E);
        if ((status & 0xD0) == 0xD0)
            out.push_back(cpc.in(0xFB7F));
        else if ((status & 0xF0) == 0x80 && !out.empty())
            break;
        else
            cpc.run(16);
    }
    return out;
}

bool contains(const QString& text, const char* what)
{
    const bool found = text.contains(QString::fromUtf8(what));
    if (!found)
        std::printf("  \"%s\" not in \"%s\"\n", what, qPrintable(text));
    return found;
}

}  // namespace

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    QTemporaryDir folder;
    Settings::setFile(folder.filePath("TuxAPE.ini"));

    Emulator emulator;
    if (!emulator.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Cpc6128), true).isEmpty()) {
        std::printf("ROM images not found; skipping\n");
        return 77;
    }
    // AMSDOS starts, and gives its SPECIFY; a blank disc in drive A.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        for (int f = 0; f < 150; ++f)
            cpc.runFrame();
        auto disc = std::make_unique<tuxape::Disc>();
        disc->format(tuxape::defaultDiscFormat());
        cpc.fdc().drive(0).disc = std::move(disc);
    });
    FdcDialog window(&emulator);
    window.show();
    window.refresh();
    CHECK(contains(window.text("Controller"), "NEC uPD765AC"));
    CHECK(contains(window.text("Specify"), "A1 03: steps every 12 ms"));
    CHECK(contains(window.text("Specify"), "(AMSDOS on a CPC)"));
    CHECK(window.text("Motor") == "off");
    CHECK(window.text("Status") == "80");
    CHECK(window.text("Phase") == "Waiting for a command.");

    // The motor, then a recalibrate: drive 0 busy seeking, its interrupt
    // to be sensed.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        cpc.out(0xFA7E, 1);
        cpc.run(600000);  // the disc up to speed
        give(cpc, {0x07, 0x00});
    });
    window.refresh();
    CHECK(contains(window.text("Motor"), "on for"));
    CHECK(contains(window.text("Head"), "of 6250, the index hole in"));
    CHECK(window.text("Status") == "81");
    auto* drives = window.findChild<QTableWidget*>("twDrives");
    CHECK(drives && drives->rowCount() == 2);
    emulator.withMachine([](tuxape::Cpc& cpc) { cpc.run(300000); });
    window.refresh();
    if (drives) {
        CHECK(contains(drives->item(0, 4)->text(), "pending (ST0 20)"));
        CHECK(drives->item(0, 0)->text() == "in");
        CHECK(drives->item(0, 6)->text() == "40 tracks, 1 side(s)");
    }
    // Sensed: its result decoded, drive 0 no longer busy.
    const auto sensed = emulator.withMachine([](tuxape::Cpc& cpc) {
        give(cpc, {0x08});
        return take(cpc);
    });
    CHECK(sensed == (std::vector<uint8_t>{0x20, 0x00}));
    window.refresh();
    CHECK(window.text("Status") == "80");
    CHECK(window.text("Command") == "Sense Interrupt (the last)\nCMD=08");
    CHECK(contains(window.text("ST0"), "20  NT SE  (drive 0, head 0)"));

    // Read ID and Sense Drive.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        give(cpc, {0x4A, 0x00});
        take(cpc);
        give(cpc, {0x04, 0x00});
        take(cpc);
    });
    window.refresh();
    CHECK(contains(window.text("ST3"), "RDY T0"));

    // A read given while a seek is not sensed: the window warns of it. The
    // byte that comes is then left waiting, until it is lost.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        give(cpc, {0x0F, 0x00, 0x00});  // seek drive 0 to the track it is on: done, not sensed
        cpc.run(100);
        give(cpc, {0x46, 0x00, 0x00, 0x00, 0xC1, 0x02, 0xC1, 0x2A, 0xFF});
        // Until the first byte waits.
        for (int i = 0; i < 100000 && (cpc.in(0xFB7E) & 0xE0) != 0xE0; ++i)
            cpc.run(8);
        cpc.run(10);
    });
    window.refresh();
    CHECK(contains(window.text("Warning"), "Sick mode"));
    CHECK(contains(window.text("Phase"), "the CPU reads the data (0 of 512 bytes)"));
    CHECK(contains(window.text("Byte"), "lost in"));
    if (argc > 1) {
        QApplication::processEvents();
        window.grab().save(QString::fromLocal8Bit(argv[1]) + "fdc.png");
    }
    CHECK(window.text("Command") == "Read Data\nCMD=46  HD/US=00  C=00  H=00  R=C1\nN=02  EOT=C1  GPL=2A  DTL=FF");
    const auto overrun = emulator.withMachine([](tuxape::Cpc& cpc) {
        cpc.run(100);
        return take(cpc);
    });
    CHECK(overrun.size() == 7 && overrun.size() >= 2 && (overrun[1] & 0x10));
    window.refresh();
    CHECK(contains(window.text("ST1"), "OR"));

    // The log: newest first, with what each took and moved.
    auto* log = window.findChild<QTableWidget*>("twLog");
    CHECK(log && log->rowCount() >= 6);
    if (log && log->rowCount() >= 6) {
        CHECK(log->item(0, 2)->text() == "Read Data");
        CHECK(log->item(1, 2)->text() == "Seek");
        CHECK(log->item(2, 2)->text() == "Sense Drive");
        CHECK(log->item(3, 2)->text() == "Read ID");
        CHECK(contains(log->item(3, 4)->text(), "00 00 00 00 00 C"));
        CHECK(log->item(3, 1)->text().endsWith(" µs"));
    }
    const QString copied = window.logText();
    CHECK(contains(copied, "Read ID\t4A 00\t00 00 00 00 00 C"));
    CHECK(contains(copied, "Specify\t03 A1 03"));

    // A 6128 Plus: its chips, and its AMSDOS's SPECIFY.
    emulator.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Plus6128), true);
    emulator.withMachine([](tuxape::Cpc& cpc) {
        for (int f = 0; f < 50 * 6; ++f)
            cpc.runFrame();
    });
    window.refresh();
    CHECK(contains(window.text("Controller"), "Zilog Z0765A"));
    // A 464 Plus, which has no disc controller: nothing its programs see.
    emulator.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Plus464), true);
    window.refresh();
    CHECK(contains(window.text("Controller"), "no disc controller"));
    return checkSummary("gui_fdc");
}

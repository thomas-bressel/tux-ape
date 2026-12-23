// The debugger: the window that comes up when the machine is paused, single
// steps, steps over calls, breakpoints, a run to a chosen line, registers
// and memory changed by hand. Runs without a display
// (QT_QPA_PLATFORM=offscreen), on a program of its own: no ROM is needed.
//
//   gui_debugger [prefix]   also saves pictures of the window as
//                           <prefix>debugger.png, and with a program's
//                           symbols as <prefix>debugger_symbols.png

#include <QAction>
#include <QApplication>
#include <QLabel>
#include <QGroupBox>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QInputDialog>
#include <QKeyEvent>
#include <QRadioButton>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include "check.h"
#include "core/cpc.h"
#include "core/setup.h"
#include "debuggerdialog.h"
#include "emulator.h"
#include "mainwindow.h"
#include "settings.h"

namespace {

QAction* actionNamed(MainWindow& window, const char* text)
{
    for (QAction* action : window.findChildren<QAction*>())
        if (action->text().remove(QLatin1Char('&')) == QLatin1String(text))
            return action;
    return nullptr;
}

QToolButton* toolButton(MainWindow& window, const char* tip)
{
    for (QToolButton* candidate : window.findChildren<QToolButton*>())
        if (candidate->toolTip() == tip)
            return candidate;
    return nullptr;
}

// 8000 LD A,3 / 8002 CALL 8010 / 8005 DEC A / 8006 JR NZ,8002 /
// 8008 LD BC,3 / 800B LDIR / 800D JR 800D / 8010 INC B / 8011 RET
const uint8_t kProgram[] = {0x3E, 0x03, 0xCD, 0x10, 0x80, 0x3D, 0x20, 0xFA, 0x01, 0x03,
                            0x00, 0xED, 0xB0, 0x18, 0xFE, 0x00, 0x04, 0xC9};

}  // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QTemporaryDir folder;
    Settings::setFile(folder.filePath("TuxAPE.ini"));
    const QString prefix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();

    Emulator emulator;
    const bool roms = emulator.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Cpc6128), true).isEmpty();
    MainWindow window(&emulator);
    window.show();
    emulator.setSpeedPercent(1000);
    emulator.start();

    QAction* run = actionNamed(window, "Run");
    QAction* pause = actionNamed(window, "Pause");
    QToolButton* stepButton = toolButton(window, "Single Step (F7)");
    QToolButton* overButton = toolButton(window, "Step Over (F8)");
    CHECK(run && pause && stepButton && overButton);
    if (!(run && pause && stepButton && overButton))
        return checkSummary("gui_debugger");
    CHECK(pause->isEnabled() && !run->isEnabled());
    CHECK(!stepButton->isEnabled() && !overButton->isEnabled());
    CHECK(window.debugger() == nullptr);

    // Paused, the machine waits; the debugger comes up with its own entry.
    pause->trigger();
    CHECK(emulator.isPaused());
    CHECK(window.debugger() == nullptr);
    QAction* show = actionNamed(window, "Show Debugger");
    CHECK(show != nullptr);
    if (show)
        show->trigger();
    DebuggerDialog* debugger = window.debugger();
    CHECK(debugger && debugger->isVisible());
    // It stays up while the machine runs, at first, and follows it only if
    // asked to. What follows has it go away while the machine runs.
    CHECK(debugger && !debugger->hideOnRun() && !debugger->realTime());
    CHECK(debugger && !debugger->findChild<QCheckBox*>("ckRealTime")->isChecked());
    if (debugger)
        debugger->setHideOnRun(true);
    if (!debugger)
        return checkSummary("gui_debugger");
    CHECK(run->isEnabled() && !pause->isEnabled());
    CHECK(stepButton->isEnabled() && overButton->isEnabled());

    // The program, in RAM with the ROMs out of the way and no interrupts.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        cpc.out(0x7F00, 0x8C);
        for (size_t i = 0; i < sizeof kProgram; ++i)
            cpc.memory().write(static_cast<uint16_t>(0x8000 + i), kProgram[i]);
        auto& cpu = cpc.cpu();
        cpu.pc = 0x8000;
        cpu.sp = 0xBFF0;
        cpu.iff1 = cpu.iff2 = false;
        cpu.halted = false;
        cpu.reg[cpu.B] = 0x10;
        cpu.reg[cpu.H] = 0x90;
        cpu.reg[cpu.L] = 0x00;
        cpu.reg[cpu.D] = 0x91;
        cpu.reg[cpu.E] = 0x00;
        cpu.reg[cpu.F] = 0x41;  // Z and C
        cpc.memory().write(0x9000, 0x11);
        cpc.memory().write(0x9001, 0x22);
        cpc.memory().write(0x9002, 0x33);
        cpc.memory().write(0xBFF0, 0xCD);
        cpc.memory().write(0xBFF1, 0xAB);
    });
    debugger->refresh();
    auto pc = [&] { return emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.cpu().pc; }); };
    auto stopsAt = [&](uint16_t address) {
        const bool stopped = QTest::qWaitFor([&] { return emulator.isPaused(); }, 5000);
        QApplication::processEvents();  // the window hears of it
        return stopped && pc() == address;
    };

    // What the window shows of it.
    DisassemblyView* code = debugger->disassembly();
    // The program counter's line is in view, a little below the top.
    bool inView = false;
    for (const DisassemblyView::Line& line : code->lines(code->visibleLines()))
        inView = inView || line.address == 0x8000;
    CHECK(inView);
    CHECK(code->top() < 0x8000 && code->top() >= 0x7FF8);
    code->setTop(0x8000);
    const auto lines = code->lines(9);
    CHECK_EQ(lines.size(), 9);
    if (lines.size() == 9) {
        CHECK(lines[0].instruction == "LD A,#03" && lines[0].bytes == "3E 03");
        CHECK(lines[1].instruction == "CALL #8010" && lines[1].address == 0x8002 && lines[1].length == 3);
        CHECK(lines[2].instruction == "DEC A");
        CHECK(lines[3].instruction == "JR NZ,#8002");
        CHECK(lines[4].instruction == "LD BC,#0003");
        CHECK(lines[5].instruction == "LDIR");
        CHECK(lines[6].instruction == "JR #800D");
        CHECK(lines[8].instruction == "INC B" && lines[8].address == 0x8010);
    }

    // A breakpoint set by a click in the margin, the view away from the
    // program counter and Follow PC on: the view stays where it is, the
    // selection too.
    {
        auto* follow = debugger->findChild<QCheckBox*>("ckFollowPC");
        CHECK(follow != nullptr);
        if (follow)
            follow->setChecked(true);
        code->setTop(0x8008);
        code->select(0x8008);
        const auto shown = code->lines(2);
        QTest::mouseClick(code->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(4, code->fontMetrics().height() / 2 + 1));
        QApplication::processEvents();
        CHECK(emulator.breakpoints() == std::set<uint16_t>{0x8008});
        CHECK_EQ(code->top(), 0x8008);
        CHECK_EQ(code->selected(), 0x8008);
        QTest::mouseClick(code->viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(4, code->fontMetrics().height() / 2 + 1));
        CHECK(emulator.breakpoints().empty());
        CHECK_EQ(code->top(), 0x8008);
    }

    // ---- The program's symbols, loaded from a file ----
    {
        QFile file(folder.filePath("prog.sym"));
        CHECK(file.open(QIODevice::WriteOnly));
        file.write("; as assemblers write them\nstart equ #8000\nloop #8002\nDEF counter 8010\n"
                   "table: EQU 0x9000\npointer = #2211\n");
        file.close();
        CHECK(debugger->loadSymbols(folder.filePath("prog.sym")));
        CHECK(emulator.hasLoadedSymbols() && emulator.symbolLoaded("LOOP"));
        // The addresses of instructions are their names, and each line says
        // the names of its own.
        code->setTop(0x8000);
        const auto named = code->lines(4);
        CHECK_EQ(named.size(), 4);
        if (named.size() == 4) {
            CHECK(named[0].instruction == "LD A,#03" && named[0].names == "start");
            CHECK(named[1].instruction == "CALL counter" && named[1].names == "loop");
            CHECK(named[2].names.isEmpty());
            CHECK(named[3].instruction == "JR NZ,loop");
        }
        if (!prefix.isEmpty()) {
            QTest::qWait(50);
            debugger->grab().save(prefix + "debugger_symbols.png");
        }
        // Goto takes a name as well as an address.
        CHECK(debugger->addressOf("counter") == 0x8010 && debugger->addressOf(" #8000 ") == 0x8000);
        CHECK(debugger->addressOf("TABLE") == 0x9000 && !debugger->addressOf("nowhere"));
        // The mouse on a byte of the memory names it.
        MemoryDumpView* memory = debugger->memoryDump();
        debugger->goToMemory(0x9000);
        int row = -1;
        for (int at = 0; at < memory->visibleLines() && row < 0; ++at)
            if (memory->lineText(at).startsWith("9000"))
                row = at;
        CHECK(row >= 0);
        const qreal across = QFontMetricsF(memory->font()).horizontalAdvance('0');
        const int high = QFontMetrics(memory->font()).height();  // as the dump's lines are
        CHECK(memory->toolTipAt(QPointF(4 + across * 5.5, row * high + 2)) == "#9000: table");
        CHECK(memory->toolTipAt(QPointF(4 + across * 8.5, row * high + 2)).isEmpty());
        // A data area of words, its values as names.
        debugger->setDataAreas({{0x9000, 2, true, true}});
        code->setTop(0x9000);
        CHECK(code->lines(1).front().instruction == "DW pointer");
        debugger->setDataAreas({{0x9000, 2, true, false}});
        CHECK(code->lines(1).front().instruction == "DW #2211");
        debugger->setDataAreas({});
        // Shown or not.
        code->setTop(0x8000);
        code->setShowSymbols(false);
        CHECK(code->lines(2).back().instruction == "CALL #8010" && code->lines(1).front().names.isEmpty());
        code->setShowSymbols(true);
        // The assembly's symbol of a name goes over the file's; cleared, the
        // file's go.
        emulator.setAssembledSymbols({tuxape::AsmSymbol{"start", 0x8005, true, "prog.asm", 1}});
        CHECK(code->lines(1).front().names.isEmpty() && code->lines(3).back().names == "start");
        CHECK(!emulator.symbolLoaded("start"));
        emulator.clearLoadedSymbols();
        CHECK(code->lines(2).back().instruction == "CALL #8010");
        CHECK(emulator.symbols().size() == 1);
        emulator.setAssembledSymbols({});
        // A file of no symbols is none.
        QFile none(folder.filePath("none.sym"));
        CHECK(none.open(QIODevice::WriteOnly));
        none.write("hello\n");
        none.close();
        CHECK(!emulator.loadSymbolFile(folder.filePath("none.sym")) && !emulator.hasLoadedSymbols());
        code->setTop(0x8000);
    }
    CHECK(debugger->registerText("PC") == "8000");
    CHECK(debugger->registerText("SP") == "BFF0");
    CHECK(debugger->registerText("HL") == "9000");
    CHECK(debugger->registerText("BC").startsWith("10"));
    // The flags a bit each, under "SZ-H-VNC": Z and C here. They can be
    // typed, and AF follows.
    CHECK(debugger->flagsText() == "01000001");
    CHECK(debugger->setRegister("Flags", "10000001"));
    CHECK(debugger->flagsText() == "10000001" && debugger->registerText("AF").endsWith("81"));
    CHECK(!debugger->setRegister("Flags", "2"));
    CHECK(debugger->setRegister("Flags", "01000001"));
    CHECK(debugger->flagsText() == "01000001" && debugger->registerText("AF").endsWith("41"));
    CHECK(debugger->stackLines().value(0) == "BFF0: ABCD");
    CHECK_EQ(code->selected(), 0x8000);
    if (!prefix.isEmpty()) {
        QTest::qWait(50);
        debugger->grab().save(prefix + "debugger.png");
    }

    // A single step, from the debugger and from the main window's button.
    debugger->stepInto();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x8002);
    CHECK(debugger->registerText("AF").startsWith("03"));
    CHECK(debugger->registerText("PC") == "8002");
    CHECK_EQ(code->selected(), 0x8002);
    // Into the call...
    stepButton->click();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x8010);
    CHECK(debugger->stackLines().value(0) == "BFEE: 8005");
    debugger->stepInto();
    debugger->stepInto();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x8005);
    CHECK(debugger->registerText("BC").startsWith("11"));
    debugger->stepInto();
    debugger->stepInto();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x8002);
    // ... and over it: the machine runs to the instruction after.
    overButton->click();
    CHECK(stopsAt(0x8005));
    // The window hears of the pause by a queued signal: on a busy machine,
    // a moment later.
    CHECK(QTest::qWaitFor([&] { return debugger->registerText("BC").startsWith("12"); }, 5000));
    CHECK(debugger->isVisible());
    // An instruction that is not a call is stepped over as it is stepped.
    debugger->stepOver();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x8006);

    // A breakpoint, set by a click in the margin's place: the machine set
    // running stops there, and the window, which hides while it runs,
    // comes back.
    debugger->toggleBreakpoint(0x8008);
    CHECK(emulator.breakpoints() == std::set<uint16_t>{0x8008});
    run->trigger();
    CHECK(stopsAt(0x8008));
    // The window hears of the stop from the machine's thread, a moment later.
    CHECK(QTest::qWaitFor([&] { return debugger->isVisible() && run->isEnabled(); }, 2000));
    CHECK(debugger->registerText("AF").startsWith("00"));
    CHECK(debugger->registerText("BC").startsWith("13"));
    CHECK(run->isEnabled() && !pause->isEnabled());
    // Leaving a breakpoint does not stop on it again.
    debugger->stepInto();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x800B);
    // A step is one turn of an instruction that repeats; a step over, all
    // of them.
    debugger->stepInto();
    QApplication::processEvents();
    CHECK_EQ(pc(), 0x800B);
    CHECK(debugger->registerText("BC") == "0002");
    debugger->stepOver();
    CHECK(stopsAt(0x800D));
    CHECK(debugger->registerText("BC") == "0000");
    CHECK_EQ(emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.memory().read(0x9102); }), 0x33);

    // Run to the line chosen: here back at the top, from a program counter
    // put there by hand.
    CHECK(debugger->setRegister("PC", "8000"));
    CHECK_EQ(pc(), 0x8000);
    code->select(0x8006);
    debugger->runToSelection();
    CHECK(stopsAt(0x8006));
    CHECK(debugger->registerText("AF").startsWith("02"));

    // Registers changed by hand; what is not a number changes nothing.
    CHECK(debugger->setRegister("HL", "1234"));
    CHECK(debugger->setRegister("AF'", "beef"));
    CHECK(debugger->setRegister("I", "7f"));
    CHECK(!debugger->setRegister("DE", "xyz"));
    CHECK(!debugger->setRegister("IM", "3"));
    CHECK(debugger->setRegister("IM", "2"));
    const bool taken = emulator.withMachine([](tuxape::Cpc& cpc) {
        const auto& cpu = cpc.cpu();
        return cpu.reg[cpu.H] == 0x12 && cpu.reg[cpu.L] == 0x34 && cpu.af2 == 0xBEEF && cpu.i == 0x7F && cpu.im == 2
               && cpu.reg[cpu.D] == 0x91;
    });
    CHECK(taken);
    CHECK(debugger->registerText("HL") == "1234");
    CHECK(debugger->registerText("AF'") == "BEEF");
    CHECK(debugger->registerText("IM") == "2");

    // Memory changed by hand, a digit at a time.
    MemoryDumpView* dump = debugger->memoryDump();
    dump->setCursor(0x9001);
    CHECK(dump->lineText(0x9000 / 16 - dump->verticalScrollBar()->value()).startsWith("9000 11 22 33"));
    dump->typeDigit(0xA);
    dump->typeDigit(0x5);
    CHECK_EQ(dump->cursor(), 0x9002);
    CHECK_EQ(emulator.withMachine([](tuxape::Cpc& cpc) { return cpc.memory().read(0x9001); }), 0xA5);
    CHECK(dump->lineText(0x9000 / 16 - dump->verticalScrollBar()->value()).startsWith("9000 11 A5 33"));

    // The same as the user does it: a click on a byte, and the digits
    // typed at the window, which gives them to the pane that has the keys.
    {
        debugger->activateWindow();
        CHECK(QTest::qWaitForWindowActive(debugger));
        const auto peek = [&](unsigned address) {
            return emulator.withMachine([&](tuxape::Cpc& cpc) { return cpc.memory().read(static_cast<uint16_t>(address)); });
        };
        // Where a byte of the line of &9000 is: among the digits, or among
        // the characters after them.
        const qreal character = QFontMetricsF(dump->font()).horizontalAdvance('0');
        const auto place = [&](int index, bool characters) {
            const int row = 0x9000 / 16 - dump->verticalScrollBar()->value();
            const int column = characters ? 53 + index : 5 + index * 3;
            return QPointF(4 + character * (column + 0.5), row * dump->fontMetrics().height() + 3).toPoint();
        };
        QTest::mouseClick(dump->viewport(), Qt::LeftButton, {}, place(3, false));
        CHECK(dump->hasFocus());
        CHECK_EQ(dump->cursor(), 0x9003);
        CHECK(!dump->editsCharacters());
        QTest::keyClick(debugger->windowHandle(), Qt::Key_7);
        // The line under the digit the next key changes.
        if (!prefix.isEmpty())
            dump->grab().save(prefix + "debugger_dump.png");
        QTest::keyClick(debugger->windowHandle(), Qt::Key_E);
        CHECK_EQ(peek(0x9003), 0x7E);
        CHECK_EQ(dump->cursor(), 0x9004);
#ifdef Q_OS_LINUX
        // The row of digits without Shift, on a keyboard that has other
        // signs there: the second key of the row is still a 1.
        {
            QKeyEvent press(QEvent::KeyPress, Qt::Key_Ampersand, Qt::NoModifier, 2 + 8, 0, 0, "&");
            QApplication::sendEvent(dump, &press);
            QKeyEvent again(QEvent::KeyPress, Qt::Key_Eacute, Qt::NoModifier, 3 + 8, 0, 0, QString(QChar(0xE9)));
            QApplication::sendEvent(dump, &again);
            CHECK_EQ(peek(0x9004), 0x12);
            CHECK_EQ(dump->cursor(), 0x9005);
        }
#endif
        // A click among the characters: what is typed is put there as it
        // is, letters that are no digits and digits too.
        QTest::mouseClick(dump->viewport(), Qt::LeftButton, {}, place(6, true));
        CHECK_EQ(dump->cursor(), 0x9006);
        CHECK(dump->editsCharacters());
        QTest::keyClicks(dump, "Hi 4");
        CHECK(peek(0x9006) == 'H' && peek(0x9007) == 'i' && peek(0x9008) == ' ' && peek(0x9009) == '4');
        CHECK_EQ(dump->cursor(), 0x900A);
        CHECK(dump->lineText(0x9000 / 16 - dump->verticalScrollBar()->value()).endsWith("Hi 4......"));
        // Ctrl+Tab goes from one column to the other.
        QTest::keyClick(dump, Qt::Key_Tab, Qt::ControlModifier);
        CHECK(!dump->editsCharacters() && dump->hasFocus());
        QTest::keyClicks(dump, "c9");
        CHECK_EQ(peek(0x900A), 0xC9);
        QTest::keyClick(dump, Qt::Key_Tab, Qt::ControlModifier);
        CHECK(dump->editsCharacters());
        dump->setEditsCharacters(false);

        // Going to an address. Ctrl+G is for the pane that has the keys,
        // Ctrl+Shift+G for the lower one wherever they are. The box that
        // asks says which.
        QString asked;
        const auto goTo = [&](Qt::KeyboardModifiers keys, const QString& address) {
            asked.clear();
            QTimer::singleShot(100, [&] {
                if (auto* box = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
                    asked = box->labelText();
                    box->setTextValue(address);
                    box->accept();
                }
            });
            QTest::keyClick(debugger->windowHandle(), Qt::Key_G, keys);
        };
        const uint16_t line = code->selected();
        dump->setFocus();
        goTo(Qt::ControlModifier, "4321");
        CHECK(asked == "Memory address:");
        CHECK_EQ(dump->cursor(), 0x4321);
        CHECK_EQ(code->selected(), line);
        debugger->activateWindow();
        CHECK(QTest::qWaitForWindowActive(debugger));
        code->setFocus();
        goTo(Qt::ControlModifier, "#8003");
        CHECK(asked == "Address:");
        CHECK_EQ(code->selected(), 0x8003);
        CHECK_EQ(dump->cursor(), 0x4321);
        debugger->activateWindow();
        CHECK(QTest::qWaitForWindowActive(debugger));
        code->setFocus();
        goTo(Qt::ControlModifier | Qt::ShiftModifier, "&9002");
        CHECK(asked == "Memory address:");
        CHECK_EQ(dump->cursor(), 0x9002);
        CHECK_EQ(code->selected(), 0x8003);
        // The keys are in the lower pane now, to type there.
        debugger->activateWindow();
        CHECK(QTest::qWaitForWindowActive(debugger));
        CHECK(dump->hasFocus());
        // No address given: nothing moves.
        goTo(Qt::ControlModifier | Qt::ShiftModifier, "nowhere");
        CHECK_EQ(dump->cursor(), 0x9002);
        code->select(line);
        debugger->goToMemory(0x9001);
        CHECK_EQ(dump->cursor(), 0x9001);
    }

    // Breakpoints switched off all together are run through.
    debugger->toggleBreakpoint(0x8008);
    debugger->toggleBreakpoint(0x8005);
    auto* breakpointsOn = debugger->findChild<QCheckBox*>("ckBreakpoints");
    CHECK(breakpointsOn && breakpointsOn->isChecked());
    breakpointsOn->setChecked(false);
    CHECK(debugger->setRegister("PC", "8000"));
    code->select(0x8008);
    debugger->runToSelection();
    CHECK(stopsAt(0x8008));
    breakpointsOn->setChecked(true);
    CHECK(debugger->setRegister("PC", "8000"));
    run->trigger();
    CHECK(stopsAt(0x8005));

    // The break instruction, ED FF: the machine stops after it, when the
    // box is ticked.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        cpc.memory().write(0x8020, 0xED);
        cpc.memory().write(0x8021, 0xFF);
        cpc.memory().write(0x8022, 0x18);
        cpc.memory().write(0x8023, 0xFE);
    });
    debugger->toggleBreakpoint(0x8005);
    auto* breakInstructions = debugger->findChild<QCheckBox*>("ckBreakInstr");
    CHECK(breakInstructions && !breakInstructions->isChecked());
    breakInstructions->setChecked(true);
    CHECK(debugger->setRegister("PC", "8020"));
    code->setTop(0x8020);
    CHECK(code->lines(1).front().instruction == "BRK");
    run->trigger();
    CHECK(stopsAt(0x8022));

    // The view of memory as it is written to: the RAM under a ROM.
    emulator.withMachine([](tuxape::Cpc& cpc) {
        cpc.memory().setLowerRom(std::vector<uint8_t>(0x4000, 0xC9));
        cpc.out(0x7F00, 0x88);  // the lower ROM back in
        cpc.memory().write(0x0100, 0x3C);
    });
    debugger->refresh();
    code->setTop(0x0100);
    CHECK(code->lines(1).front().instruction == "RET");
    debugger->findChild<QRadioButton*>("rbWrite")->setChecked(true);
    code->setTop(0x0100);
    CHECK(code->lines(1).front().instruction == "INC A");

    // A Dandanator: its box, there only with one, says where its zones are
    // and what its CPLD holds.
    {
        auto* box = debugger->findChild<QGroupBox*>("grpDandanator");
        auto* zones = debugger->findChild<QLabel*>("lDandanatorZones");
        auto* registers = debugger->findChild<QLabel*>("lDandanatorRegisters");
        CHECK(box && zones && registers);
        if (box && zones && registers) {
            CHECK(box->isHidden());
            emulator.withMachine([](tuxape::Cpc& cpc) {
                cpc.fitDandanator(true);
                cpc.dandanator()->reset();
                for (uint8_t opcode : {0xFD, 0xFD, 0xFD, 0x71})
                    cpc.dandanator()->fetched(opcode);
                cpc.dandanator()->written(0x8000, 0x07);
            });
            debugger->refresh();
            CHECK(!box->isHidden());
            CHECK(zones->text().contains("Zone 0: slot 0 at &0000"));
            CHECK(zones->text().contains("Zone 1: slot 7 at &4000"));
            CHECK(registers->text().contains("Commands: enabled") && registers->text().contains("Waiting for RET: no"));
            // With Any, any slot of its flash looked at where one likes, and
            // changed there: the flash is, not the RAM beneath.
            auto* look = debugger->findChild<QComboBox*>("cbDandanatorView");
            auto* at = debugger->findChild<QComboBox*>("cbDandanatorAt");
            CHECK(look && at);
            if (look && at) {
                emulator.withMachine([](tuxape::Cpc& cpc) {
                    std::vector<uint8_t> flash(6 * 16384, 0xFF);
                    flash[5 * 16384] = 0x3E;  // LD A,#42
                    flash[5 * 16384 + 1] = 0x42;
                    cpc.dandanator()->setFlash(flash);
                    cpc.memory().write(0x4000, 0x00);
                });
                CHECK(!look->isEnabled());
                debugger->setAnyView(true, false, 0, 0xC0);
                CHECK(look->isEnabled() && !at->isEnabled());
                look->setCurrentIndex(2 + 5);
                emit look->activated(2 + 5);
                at->setCurrentIndex(1);
                emit at->activated(1);
                CHECK(at->isEnabled());
                code->setTop(0x4000);
                CHECK(code->lines(1).front().instruction == "LD A,#42");
                debugger->selectBlock(0x4000, 0x4000);
                debugger->fillSelection(QByteArray(1, '\x3C'));
                emulator.withMachine([](tuxape::Cpc& cpc) {
                    CHECK_EQ(cpc.dandanator()->flash()[5 * 16384], 0x3C);
                    CHECK(cpc.dandanator()->changed());
                    CHECK_EQ(cpc.memory().readRam(0x4000), 0x00);
                    // The machine's own view is left as it was: zone 1 shows
                    // slot 7 there, erased.
                    CHECK_EQ(cpc.memory().read(0x4000), 0xFF);
                });
                code->setTop(0x4000);
                CHECK(code->lines(1).front().instruction == "INC A");
                look->setCurrentIndex(0);
                emit look->activated(0);
                debugger->findChild<QRadioButton*>("rbWrite")->setChecked(true);
            }
            emulator.withMachine([](tuxape::Cpc& cpc) { cpc.fitDandanator(false); });
            debugger->refresh();
            CHECK(box->isHidden());
        }
    }

    // Run from the debugger's own key hides it, if it is set to; pausing
    // leaves it hidden, and F7's entry brings it back.
    QTest::keyClick(debugger, Qt::Key_F9);
    CHECK(!emulator.isPaused());
    CHECK(!debugger->isVisible());
    CHECK(pause->isEnabled() && !stepButton->isEnabled());
    pause->trigger();
    CHECK(emulator.isPaused() && !debugger->isVisible());
    if (show)
        show->trigger();
    CHECK(debugger->isVisible());
    debugger->findChild<QCheckBox*>("ckHideOnRun")->setChecked(false);
    run->trigger();
    CHECK(debugger->isVisible());

    // What a plugin asks for (PluginHost::insertDandanator): a cartridge
    // put in from its file, in a free place, and the machine started on it.
    {
        const QString path = folder.filePath("menu.des");
        QFile cart(path);
        QByteArray image(16384, '\0');
        image[0] = char(0xF3);
        image[1] = char(0x18);  // JR $
        image[2] = char(0xFE);
        CHECK(cart.open(QIODevice::WriteOnly) && cart.write(image) == image.size());
        cart.close();
        CHECK(!window.insertDandanatorFile(folder.filePath("none.des")).isEmpty());
        // Put in, it says what is missing: without the ROM images, they.
        const QString inserted = window.insertDandanatorFile(path);
        CHECK(inserted.isEmpty() || !roms);
        CHECK(emulator.machine().hasCard(tuxape::Card::Dandanator));
        CHECK(emulator.machine().dandanatorFile == QDir::toNativeSeparators(path).toStdString());
        emulator.withMachine([](tuxape::Cpc& cpc) {
            CHECK(cpc.dandanator() != nullptr);
            CHECK_EQ(cpc.memory().read(0x0000), 0xF3);
        });
    }

    emulator.stop();
    return checkSummary("gui_debugger");
}

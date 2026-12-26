// The CTM644 shader: what the graphics card makes of a picture. It needs a
// graphics card to run at all: without one (a build machine, most often)
// the test is skipped. QT_QPA_PLATFORM=offscreen draws without a window
// where the display's server lets it.
//
//   gui_crt [prefix [frame.png [width]]]   also saves the picture drawn, of
//                                          the test's own card or of the
//                                          frame given, as <prefix>crt.png
//   gui_crt --time                         says how long the graphics card
//                                          takes to draw a picture

#include <cmath>

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QSlider>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>
#include <QWindow>

#include "check.h"
#include "core/setup.h"
#include "crtview.h"
#include "gt65view.h"
#include "emulator.h"
#include "mainwindow.h"
#include "screenwidget.h"
#include "settings.h"
#include "setupdialog.h"

namespace {

double light(QRgb pixel)
{
    const auto lin = [](int c) { return std::pow(c / 255.0, 2.2); };
    return 0.2126 * lin(qRed(pixel)) + 0.7152 * lin(qGreen(pixel)) + 0.0722 * lin(qBlue(pixel));
}

// The mean light of a patch.
double meanLight(const QImage& image, const QRect& patch)
{
    double sum = 0;
    for (int y = patch.top(); y <= patch.bottom(); ++y)
        for (int x = patch.left(); x <= patch.right(); ++x)
            sum += light(image.pixel(x, y));
    return sum / (patch.width() * patch.height());
}

// A frame of the CPC's: 768 texels by 270 lines, black, with a white
// square in its middle, a grey band above and thin lines beside.
QImage card()
{
    QImage frame(768, 270, QImage::Format_RGB32);
    frame.fill(Qt::black);
    QPainter painter(&frame);
    painter.fillRect(288, 87, 192, 96, Qt::white);
    painter.fillRect(96, 20, 576, 30, QColor(128, 128, 128));
    for (int x = 520; x < 640; x += 16)
        painter.fillRect(x, 87, 2, 96, Qt::white);
    return frame;
}

}  // namespace

int main(int argc, char* argv[])
{
    QApplication app(argc, argv);
    QTemporaryDir folder;
    Settings::setFile(folder.filePath("TuxAPE.ini"));
    const QString prefix = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString();
    if (prefix == "--time") {
        for (const QSize size : {QSize(1433, 1008), QSize(2880, 2160)}) {
            for (const auto quality : {CrtLook::Quality::High, CrtLook::Quality::Light}) {
                QString card;
                CrtLook look;
                look.quality = quality;
                const double each = CrtRenderer::measure(size, &card, look, 100);
                if (each < 0)
                    return std::printf("no graphics card to draw with\n"), 77;
                std::printf("%d x %d, %s: %.2f ms a picture, %.1f %% of the 20 ms a CPC frame lasts (%s)\n", size.width(),
                            size.height(), quality == CrtLook::Quality::High ? "high" : "light", each, each * 5.0,
                            qPrintable(card));
                const double green = Gt65Renderer::measure(size, look, 100);
                std::printf("%d x %d, %s, GT65: %.2f ms a picture, %.1f %%\n", size.width(), size.height(),
                            quality == CrtLook::Quality::High ? "high" : "light", green, green * 5.0);
            }
        }
        return 0;
    }

    // The mask's pitch follows the size of the picture: none when it is
    // too small, three pixels at least, 0.85 of a mode 1 pixel beyond.
    CHECK_EQ(CrtRenderer::triadPixels(384), 0);
    CHECK_EQ(CrtRenderer::triadPixels(768), 3);
    CHECK_EQ(CrtRenderer::triadPixels(1440), 3);
    CHECK_EQ(CrtRenderer::triadPixels(2880), 6);


    QImage frame = card();
    if (argc > 2) {
        // A picture of the emulator's: its lines may be doubled.
        QImage given(QString::fromLocal8Bit(argv[2]));
        if (!given.isNull())
            frame = given.scaled(768, 270, Qt::IgnoreAspectRatio, Qt::FastTransformation).convertToFormat(QImage::Format_RGB32);
    }
    // Drawn without a window. Where that cannot be done there is nothing
    // to test.
    // The frame given may be drawn at another width than the test's.
    const int wide = argc > 3 ? std::max(384, QString::fromLocal8Bit(argv[3]).toInt()) : 1440;
    const QImage drawn = CrtRenderer::available() ? CrtRenderer::render(frame, QSize(wide, wide * 3 / 4)) : QImage();
    if (drawn.isNull()) {
        std::printf("no graphics card to draw with: the shader was not tested\n");
        const int result = checkSummary("gui_crt");
        return result != 0 ? result : 77;
    }
    CHECK(drawn.size() == QSize(wide, wide * 3 / 4));
    if (!prefix.isEmpty())
        drawn.save(prefix + "crt.png");
    if (argc > 2) {
        // The same picture on the GT65, as the green monitor gives it: its
        // light in the green.
        QImage mono = frame.convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < mono.height(); ++y)
            for (int x = 0; x < mono.width(); ++x) {
                const QRgb c = mono.pixel(x, y);
                const int level = (qGreen(c) * 9 + qRed(c) * 3 + qBlue(c)) / 13;
                mono.setPixel(x, y, qRgb(0, level, 0));
            }
        const QImage green = Gt65Renderer::render({mono, mono}, QSize(wide, wide * 3 / 4));
        if (!prefix.isEmpty() && !green.isNull())
            green.save(prefix + "gt65.png");
        return checkSummary("gui_crt");
    }

    // A frame's texel is 1.875 pixels wide here, a line 4 pixels high.
    const auto at = [](int texel, int line, int wide, int high) {
        return QRect(static_cast<int>(texel * 1.875), line * 4, static_cast<int>(wide * 1.875), high * 4);
    };
    const double white = meanLight(drawn, at(340, 110, 80, 50));
    const double besideSquare = meanLight(drawn, at(488, 110, 6, 50));  // just right of the square
    const double farAway = meanLight(drawn, at(100, 215, 60, 25));      // down in a corner of the black
    const double corner = meanLight(drawn, QRect(0, 0, 12, 12));
    // The square is bright, its surroundings are lit by it, and less and
    // less so further away; the far black is not far from black.
    CHECK(white > 0.35);
    CHECK(besideSquare > 0.02 * white && besideSquare < 0.25 * white);
    CHECK(farAway < besideSquare * 0.5 && farAway < 0.02 * white);
    // Outside the rounded corners of the glass: nothing.
    CHECK(corner < 0.001);
    // Scan lines: down a column of the grey band, light and dark follow one
    // another every four pixels.
    {
        double peak = 0, trough = 1;
        for (int y = 30 * 4; y < 30 * 4 + 16; ++y) {
            const double row = meanLight(drawn, QRect(600, y, 90, 1));
            peak = std::max(peak, row);
            trough = std::min(trough, row);
        }
        CHECK(trough < peak * 0.75);
        CHECK(trough > peak * 0.05);
    }
    // The mask: across the white square, one pixel in three is reddish, the
    // next greenish, the next bluish.
    {
        int red = 0, green = 0, blue = 0;
        const int y = 135 * 4 + 2;
        for (int x = 660; x < 660 + 90; ++x) {
            const QRgb pixel = drawn.pixel(x, y);
            red += qRed(pixel) > qGreen(pixel) && qRed(pixel) > qBlue(pixel);
            green += qGreen(pixel) > qRed(pixel) && qGreen(pixel) > qBlue(pixel);
            blue += qBlue(pixel) > qRed(pixel) && qBlue(pixel) > qGreen(pixel);
        }
        CHECK(red >= 20 && green >= 20 && blue >= 20);
    }
    // A green or a grey tube has no mask: the white square is white.
    {
        const QImage plain = CrtRenderer::render(frame, QSize(1440, 1080), false);
        int tinted = 0;
        const int y = 135 * 4 + 2;
        for (int x = 660; x < 660 + 90; ++x) {
            const QRgb pixel = plain.pixel(x, y);
            tinted += std::abs(qRed(pixel) - qGreen(pixel)) > 12;
        }
        CHECK_EQ(tinted, 0);
    }

    // The GT65, a shader of its own. The green monitor's frame, whose green
    // is the light, comes out in its phosphor's green; a twentieth of what
    // it showed a picture before is still there; its glass has round
    // corners.
    {
        QImage square(768, 270, QImage::Format_RGB32);
        square.fill(Qt::black);
        QPainter(&square).fillRect(288, 87, 192, 96, QColor(0, 255, 0));
        QImage black(768, 270, QImage::Format_RGB32);
        black.fill(Qt::black);
        QImage full(768, 270, QImage::Format_RGB32);
        full.fill(QColor(0, 255, 0));
        const QSize size(1440, 1080);
        const QRect middle(660, 500, 120, 80);
        const QImage lit = Gt65Renderer::render({square}, size);
        CHECK(lit.size() == size);
        double red = 0, green = 0, blue = 0;
        for (int y = middle.top(); y <= middle.bottom(); ++y)
            for (int x = middle.left(); x <= middle.right(); ++x) {
                red += qRed(lit.pixel(x, y));
                green += qGreen(lit.pixel(x, y));
                blue += qBlue(lit.pixel(x, y));
            }
        CHECK(green > blue && blue > red && red < green * 0.3);
        const double on = meanLight(lit, middle);
        const double after = meanLight(Gt65Renderer::render({square, black}, size), middle);
        const double never = meanLight(Gt65Renderer::render({black, black}, size), middle);
        CHECK(after > never && after > on * 0.02 && after < on * 0.12);
        // Two pictures later, a twentieth of a twentieth.
        CHECK(meanLight(Gt65Renderer::render({square, black, black}, size), middle) < after * 0.3);
        const QImage whole = Gt65Renderer::render({full}, size);
        CHECK(light(whole.pixel(60, 45)) < 0.01 && light(whole.pixel(720, 540)) > 0.2);
        if (!prefix.isEmpty())
            whole.save(prefix + "gt65.png");
    }

    // The settings by hand, each a percentage of TuxAPE's own.
    {
        const QSize size(1440, 1080);
        CrtLook look;
        // No glow: the black beside the square is black.
        look.glow = 0;
        const QImage dark = CrtRenderer::render(frame, size, true, look);
        CHECK(meanLight(dark, at(488, 110, 6, 50)) < besideSquare * 0.3);
        look = CrtLook();
        look.glow = 200;
        CHECK(meanLight(CrtRenderer::render(frame, size, true, look), at(488, 110, 6, 50)) > besideSquare * 1.5);
        // No scan lines: the grey band is even from top to bottom.
        look = CrtLook();
        look.scanLines = 0;
        look.mask = 0;
        const QImage even = CrtRenderer::render(frame, size, true, look);
        double peak = 0, trough = 1;
        for (int y = 30 * 4; y < 30 * 4 + 16; ++y) {
            const double row = meanLight(even, QRect(600, y, 90, 1));
            peak = std::max(peak, row);
            trough = std::min(trough, row);
        }
        CHECK(trough > peak * 0.93);
        // No mask: white is white.
        int tinted = 0;
        for (int x = 660; x < 660 + 90; ++x) {
            const QRgb pixel = even.pixel(x, 135 * 4 + 2);
            tinted += std::abs(qRed(pixel) - qBlue(pixel)) > 30;
        }
        CHECK_EQ(tinted, 0);
        // The curve of the glass draws the picture in towards its corners:
        // flat, the grey band's left end is where the frame has it, at
        // pixel 180; curved, some ten pixels further in.
        look = CrtLook();
        look.curvature = 0;
        const QImage flat = CrtRenderer::render(frame, size, true, look);
        const QRect end(181, 26 * 4, 6, 60);
        CHECK(meanLight(flat, end) > 4 * meanLight(drawn, end));
        // Blur: at none a thin line is thinner, and brighter in its middle.
        look = CrtLook();
        look.blur = 0;
        look.fringe = 0;
        const QImage crisp = CrtRenderer::render(frame, size, true, look);
        const QRect beside(static_cast<int>(521 * 1.875) + 4, 120 * 4, 2, 80);  // a pixel and a half off a line's middle
        CHECK(meanLight(crisp, beside) < meanLight(drawn, beside));
    }

    // Light: the same picture, a little less sharp. As bright, as dark away
    // from the light, with its mask, and black outside the glass.
    {
        CrtLook look;
        look.quality = CrtLook::Quality::Light;
        const QImage light = CrtRenderer::render(frame, QSize(1440, 1080), true, look);
        if (!prefix.isEmpty())
            light.save(prefix + "crt-light.png");
        CHECK(light.size() == QSize(1440, 1080));
        const double lightWhite = meanLight(light, at(340, 110, 80, 50));
        CHECK(lightWhite > white * 0.8 && lightWhite < white * 1.2);
        const double lightBeside = meanLight(light, at(488, 110, 6, 50));
        CHECK(lightBeside > besideSquare * 0.6 && lightBeside < besideSquare * 1.4);
        CHECK(meanLight(light, QRect(0, 0, 12, 12)) < 0.001);
        int red = 0, green = 0, blue = 0;
        for (int x = 660; x < 660 + 90; ++x) {
            const QRgb pixel = light.pixel(x, 135 * 4 + 2);
            red += qRed(pixel) > qGreen(pixel) && qRed(pixel) > qBlue(pixel);
            green += qGreen(pixel) > qRed(pixel) && qGreen(pixel) > qBlue(pixel);
            blue += qBlue(pixel) > qRed(pixel) && qBlue(pixel) > qGreen(pixel);
        }
        CHECK(red >= 20 && green >= 20 && blue >= 20);
        // The right way up: the grey band is at the top.
        CHECK(meanLight(light, at(300, 25, 100, 20)) > 10 * meanLight(light, at(300, 225, 100, 20)));
    }

    // In the application the shader is on unless turned off, and set as
    // TuxAPE has it. A display that cannot draw widgets with the graphics
    // card, such as the one tests run on, keeps the plain picture.
    Emulator emulator;
    emulator.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Cpc6128), true);
    MainWindow window(&emulator);
    window.show();
    window.applySettings(window.settings());  // as main() does
    // The window is of the kind the shader needs before it is turned on:
    // not made again then, with the Settings window above it.
    if (CrtView::supported())
        CHECK(window.screen()->findChild<QOpenGLWidget*>() && window.windowHandle()->surfaceType() == QSurface::OpenGLSurface);
    Settings settings = window.settings();
    CHECK(settings.crtShader && settings.crtLook == CrtLook());
    CHECK(window.screen()->crtShader() == CrtView::supported());
    if (CrtView* crt = window.screen()->crtView()) {
        CHECK(crt->mask() && crt->look() == CrtLook());
        CHECK(crt->geometry().width() * 540 == crt->geometry().height() * 768);
        // The keyboard and the mouse are still the screen's.
        CHECK(crt->testAttribute(Qt::WA_TransparentForMouseEvents) && crt->focusPolicy() == Qt::NoFocus);
        settings.monitorType = 2;  // grey: the CTM644 without its mask
        settings.crtLook.glow = 150;
        window.applySettings(settings);
        CHECK(window.screen()->crtView() == crt && !crt->mask() && crt->look().glow == 150);
        // Green is the GT65's own shader, in the CTM644's place.
        settings.monitorType = 1;
        window.applySettings(settings);
        Gt65View* gt65 = window.screen()->gt65View();
        CHECK(!window.screen()->crtView() && gt65 && window.screen()->crtShader());
        CHECK(gt65 && gt65->look().glow == 150 && gt65->quality() != CrtLook::Quality::Automatic);
        CHECK(gt65 && gt65->testAttribute(Qt::WA_TransparentForMouseEvents) && gt65->focusPolicy() == Qt::NoFocus);
        settings.monitorType = 2;
        window.applySettings(settings);
        crt = window.screen()->crtView();
        CHECK(crt && !window.screen()->gt65View() && !crt->mask());
        if (!crt)
            return checkSummary("gui_crt");
        // Automatic is settled, and what is asked for is what is drawn.
        CHECK(crt->quality() != CrtLook::Quality::Automatic);
        settings.crtLook.quality = CrtLook::Quality::Light;
        window.applySettings(settings);
        CHECK(crt->quality() == CrtLook::Quality::Light);
        // Turned off and on again, the window stays the one it was.
        const QWindow* before = window.windowHandle();
        const WId id = window.winId();
        settings.crtShader = false;
        window.applySettings(settings);
        settings.crtShader = true;
        window.applySettings(settings);
        CHECK(window.windowHandle() == before && window.winId() == id);
        settings.monitorType = 0;
    }
    settings.crtShader = false;
    window.applySettings(settings);
    CHECK(!window.screen()->crtShader());

    // The Display page: a box, six sliders and a button that puts them back.
    settings.crtShader = true;
    settings.crtLook = CrtLook();
    settings.crtLook.mask = 40;
    settings.crtLook.fringe = 180;
    {
        SetupDialog dialog(settings);
        auto* box = dialog.findChild<QCheckBox*>("ckCrtShader");
        auto* defaults = dialog.findChild<QPushButton*>("bCrtDefaults");
        const char* const names[6] = {"slCrtCurvature", "slCrtScanLines", "slCrtMask", "slCrtGlow", "slCrtBlur", "slCrtFringe"};
        QSlider* sliders[6];
        bool all = box && defaults;
        for (int i = 0; i < 6; ++i) {
            sliders[i] = dialog.findChild<QSlider*>(names[i]);
            all = all && sliders[i];
        }
        CHECK(all);
        if (all) {
            CHECK(box->isChecked());
            CHECK(sliders[0]->value() == 100 && sliders[2]->value() == 40 && sliders[5]->value() == 180);
            CHECK(sliders[0]->minimum() == 0 && sliders[0]->maximum() == 200);
            CHECK(dialog.findChild<QLabel*>("lCrtMask")->text() == "40 %");
            // Each move is told at once, for the picture to follow.
            int told = 0;
            bool lastOn = false;
            CrtLook lastLook;
            QObject::connect(&dialog, &SetupDialog::shaderChanged, [&](bool on, const CrtLook& look) {
                ++told;
                lastOn = on;
                lastLook = look;
            });
            sliders[3]->setValue(65);
            CHECK(told == 1 && lastOn && lastLook.glow == 65 && lastLook.mask == 40);
            CHECK(dialog.settings().crtLook.glow == 65);
            box->setChecked(false);
            CHECK(told == 2 && !lastOn);
            CHECK(!dialog.settings().crtShader);
            defaults->click();
            CHECK(lastLook == CrtLook() && dialog.settings().crtLook == CrtLook());
            auto* quality = dialog.findChild<QComboBox*>("cbCrtQuality");
            CHECK(quality && quality->count() == 3 && quality->currentIndex() == 0);
            if (quality) {
                quality->setCurrentIndex(2);
                CHECK(lastLook.quality == CrtLook::Quality::Light);
                defaults->click();  // the sliders' button, not the quality's
                CHECK(dialog.settings().crtLook.quality == CrtLook::Quality::Light);
            }
            for (QSlider* slider : sliders)
                CHECK_EQ(slider->value(), 100);
            CHECK(!dialog.settings().crtShader);  // the box is not the button's
        }
    }
    // Kept in the settings file.
    {
        Settings kept;
        kept.crtShader = false;
        kept.crtLook.curvature = 20;
        kept.crtLook.blur = 170;
        kept.crtLook.quality = CrtLook::Quality::Light;
        CHECK(kept.save());
        Settings read;
        read.load();
        CHECK(!read.crtShader && read.crtLook.curvature == 20 && read.crtLook.blur == 170 && read.crtLook.mask == 100
              && read.crtLook.quality == CrtLook::Quality::Light);
    }

    // The machine stands still while the Settings window is open, and goes
    // on when it closes; one that was paused stays paused.
    for (const bool pausedBefore : {false, true}) {
        emulator.setPaused(pausedBefore);
        bool seen = false, pausedMeanwhile = false;
        QTimer watch;
        QObject::connect(&watch, &QTimer::timeout, [&] {
            if (auto* dialog = qobject_cast<SetupDialog*>(QApplication::activeModalWidget())) {
                seen = true;
                pausedMeanwhile = emulator.isPaused();
                dialog->reject();
            }
        });
        watch.start(10);
        // Settings > Display.
        for (QAction* action : window.findChildren<QAction*>())
            if (action->text() == "&Display")
                action->trigger();
        watch.stop();
        CHECK(seen && pausedMeanwhile);
        CHECK(emulator.isPaused() == pausedBefore);
    }
    emulator.setPaused(false);

    // In step with the screen: on one that shows fifty pictures a second,
    // or a whole number of times that, a frame to that many pictures; on
    // any other, nothing.
    CHECK_EQ(ScreenWidget::syncEveryFor(50.0), 1);
    CHECK_EQ(ScreenWidget::syncEveryFor(49.97), 1);
    CHECK_EQ(ScreenWidget::syncEveryFor(100.0), 2);
    CHECK_EQ(ScreenWidget::syncEveryFor(150.0), 3);
    CHECK_EQ(ScreenWidget::syncEveryFor(60.0), 0);
    CHECK_EQ(ScreenWidget::syncEveryFor(59.94), 0);
    CHECK_EQ(ScreenWidget::syncEveryFor(120.0), 0);
    CHECK_EQ(ScreenWidget::syncEveryFor(75.0), 0);
    CHECK_EQ(ScreenWidget::syncEveryFor(144.0), 0);
    CHECK_EQ(ScreenWidget::syncEveryFor(25.0), 0);
    // A setting, on unless turned off; without the graphics card's view
    // there is no keeping step.
    CHECK(window.settings().displaySync && window.screen()->displaySync());
    if (!window.screen()->crtShader())
        CHECK(window.screen()->displaySyncEvery() == 0 && !emulator.displayClock());
    {
        Settings off = window.settings();
        off.displaySync = false;
        SetupDialog dialog(off);
        auto* box = dialog.findChild<QCheckBox*>("ckDisplaySync");
        CHECK(box && !box->isChecked());
        if (box)
            box->setChecked(true);
        CHECK(dialog.settings().displaySync);
        window.applySettings(off);
        CHECK(!window.screen()->displaySync());
        CHECK(off.save());
        Settings read;
        read.load();
        CHECK(!read.displaySync);
    }

    // The machine itself: told by the screen, it runs a frame to each
    // telling; not told, it keeps its own time of fifty frames a second.
    // (Without the ROM images the CRTC is never set up: no frames to count.)
    if (Emulator probe; !probe.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Cpc6128), true).isEmpty()) {
        std::printf("ROM images not found: the machine's pace is not measured\n");
    } else {
        Emulator machine;
        machine.setupMachine(tuxape::stockMachine(tuxape::CpcModel::Cpc6128), true);
        machine.start();
        const auto frames = [&] {
            return machine.withMachine([](tuxape::Cpc& cpc) { return cpc.monitor().frameNumber(); });
        };
        // The frames run in a second, the screen telling every so many
        // milliseconds, or not at all.
        const auto count = [&](int tellEvery) {
            QElapsedTimer clock;
            clock.start();
            const uint64_t before = frames();
            double next = 0;
            while (clock.elapsed() < 1000) {
                if (tellEvery > 0 && static_cast<double>(clock.nsecsElapsed()) / 1e6 >= next) {
                    machine.displayTick();
                    next += tellEvery;
                }
                QThread::usleep(200);
            }
            return static_cast<int>(frames() - before);
        };
        const int own = count(0);
        CHECK(own >= 47 && own <= 53);
        machine.setDisplayClock(true);
        CHECK(machine.displayClock());
        const int untold = count(0);
        CHECK(untold >= 47 && untold <= 53);
        // A screen a little slow, 45 pictures a second: the machine is in
        // step with it, not with its own clock.
        const int slow = count(22);
        CHECK(slow >= 43 && slow <= 47);
        const int fifty = count(20);
        CHECK(fifty >= 48 && fifty <= 52);
        // The screen stops telling: the machine goes on by itself.
        const int after = count(0);
        CHECK(after >= 46 && after <= 53);
        machine.setDisplayClock(false);
        const int back = count(22);  // told, but no longer listening
        CHECK(back >= 47 && back <= 53);
        if (own < 47 || slow > 47 || fifty < 48)
            std::printf("frames a second: own %d, untold %d, slow %d, fifty %d, after %d, back %d\n", own, untold, slow,
                        fifty, after, back);
        // Flat out, the windows still get their turn at the machine: each
        // call waits for a frame or so, not for many.
        machine.setDisplayEvery(1);
        QElapsedTimer turns;
        turns.start();
        for (int n = 0; n < 50; ++n) {
            frames();
            QThread::usleep(500);
        }
        const auto taken = turns.elapsed();
        CHECK(taken < 50 * 40);
        if (taken >= 50 * 40)
            std::printf("50 calls to the machine flat out: %lld ms\n", static_cast<long long>(taken));
        machine.stop();
    }
    return checkSummary("gui_crt");
}

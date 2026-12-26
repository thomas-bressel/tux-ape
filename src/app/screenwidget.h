#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QList>
#include <QStringList>
#include <QPoint>
#include <QWidget>

#include "core/cpc.h"
#include "core/keytables.h"
#include "core/monitor.h"
#include "crtlook.h"

class Gt65View;
class QOpenGLWidget;

class QPainter;
class QTimer;

class CrtView;
class Emulator;

// The emulated monitor. Shows the pictures the emulator produces and feeds
// it the keys pressed while it has the focus.
class ScreenWidget : public QWidget {
    Q_OBJECT

public:
    explicit ScreenWidget(Emulator* emulator, QWidget* parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

    // The picture currently on screen, at the size WinAPE saves it (768x540).
    QImage screenshot() const;
    // The picture as the user sees it: through the shader when that is
    // on, no wider than asked.
    QImage shownPicture(int widest = 960) const;

    // WinAPE's "Half Size Display": the picture asks for 384 x 270.
    void setHalfSize(bool half);
    bool halfSize() const { return halfSize_; }
    // WinAPE's "Render both lines". Without it, of the two screen lines a
    // CPC line takes, the second is left black.
    void setRenderBothLines(bool both);
    bool renderBothLines() const { return renderBoth_; }
    // WinAPE's "PAL Emulation": each pixel runs a little into its
    // neighbours along the line, and of the two screen lines a CPC line
    // takes, the second is at half brightness.
    void setPalEmulation(bool pal);
    bool palEmulation() const { return pal_; }
    // TuxAPE's own: the picture as a CTM644 monitor shows it (see CrtView),
    // or for the green monitor as a GT65 shows it (see Gt65View), drawn by
    // the graphics card. Where there is none to do it the picture stays as
    // it was. The monitor as Settings has it: 0 colour (the CTM644, with
    // its mask), 1 green (the GT65), 2 grey (the CTM644 without its mask).
    void setCrtShader(bool on, int monitorType = 0, const CrtLook& look = {});
    bool crtShader() const { return crt_ != nullptr || gt65_ != nullptr; }
    CrtView* crtView() const { return crt_; }
    Gt65View* gt65View() const { return gt65_; }
    // In step with a 50 Hz screen: where the screen the window is on shows
    // fifty pictures a second (or a hundred), and the graphics card draws
    // the picture, the machine runs one frame to each picture shown, and
    // what scrolls does so as smoothly as on a monitor. Any other screen
    // is left alone. How many of the screen's pictures go to a frame; 0
    // when not in step.
    void setDisplaySync(bool wanted);
    bool displaySync() const { return syncWanted_; }
    int displaySyncEvery() const { return swapsPerFrame_; }
    // What it would be on a screen of that refresh rate.
    static int syncEveryFor(double hertz);
    // WinAPE's "AMX Mouse": the pointer's moves over the picture, and the
    // buttons pressed there, are the CPC's mouse's.
    void setAmxMouse(bool on);
    // WinAPE's "On-Screen Drive LED" and "Show Drive Cylinders": a light
    // in the picture's top right corner while a drive is at work, with the
    // drive's letter and, if asked, the cylinder its head is on.
    void setDriveLight(bool shown, bool withCylinder);
    // What the light shows: as Emulator::driveLight() gives it.
    void showDriveLight(int light);
    // Where the light is drawn, in the widget; empty when it is off.
    QRect driveLightRect() const;
    // WinAPE's "Row Highlight": the line of the picture and the column in
    // it (0 to 767) the beam is at, shown as a line across and a line
    // down; -1 for none.
    void setBeamMarker(int line, int column);
    // The picture's size as shown, lines doubled: 768 x 540, or 1024 x 624
    // for the whole raster.
    int displayWidth() const { return image_.isNull() ? tuxape::Monitor::kWidth : image_.width(); }
    int displayHeight() const { return (image_.isNull() ? tuxape::Monitor::kHeight : image_.height()) * 2; }
    // Where on the widget the picture is drawn.
    QRect pictureRect() const;
    int beamMarkerLine() const { return beamLine_; }
    int beamMarkerColumn() const { return beamColumn_; }
    // "Row Highlight" too: where the Z80 took its interrupts in the
    // picture shown, as Emulator::interruptMarks() gives them, as dashed
    // lines across with a square where the beam was.
    void setInterruptMarksShown(bool on);
    // A few words over the picture for a moment, as a game shows them: what
    // a key the user pressed has done.
    void showNote(const QString& text);
    QString note() const { return note_; }
    // TuxAPE's own, for a stream or a video: the CPC keys being pressed,
    // shown in a corner of the picture (0 top left, 1 top right, 2 bottom
    // left, 3 bottom right), with what is printed on them on the machine's
    // own keyboard, eight at most in the order they went down. They go
    // 0.8 s after the last one held is let go. Large: half as big again.
    void setKeysShown(bool shown, int corner = 3, bool large = false);
    bool keysShown() const { return keysTimer_ != nullptr; }
    // The keys up, as what they have printed on them: a word, a letter, or
    // the character with SHIFT, a line break and the one without.
    QStringList keysOnScreen() const;
    // How long they stay after the last is let go.
    static constexpr int kKeysStay = 800;
    static constexpr int kMostKeys = 8;
    bool interruptMarksShown() const { return interruptsShown_; }
    QList<tuxape::Cpc::InterruptMark> interruptMarks() const { return interrupts_; }
    // With them, the interrupts asked for (dotted lines, whether the Z80
    // took them or not: the Plus's PRI and sound channels are the ASIC's).
    std::vector<tuxape::Cpc::RaisedMark> raisedMarks() const { return raised_; }
    // The numbers beside those lines, from the top of the picture down, an
    // arrow on one above or below what the picture shows.
    QStringList interruptTags() const;
    // The Registers window's "HBL / VBL": where the sync pulses of the
    // picture shown fell, as bands; a tick along the picture's edge where
    // they are out of its sight.
    void setSyncMarksShown(bool on);
    bool syncMarksShown() const { return syncsShown_; }
    tuxape::Cpc::SyncMarks syncMarks() const { return syncs_; }

signals:
    // The picture has another size: the whole raster, or the part WinAPE
    // shows.
    void pictureSizeChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void keyReleaseEvent(QKeyEvent* event) override;
    void focusOutEvent(QFocusEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    bool event(QEvent* event) override;

private:
    Emulator* emulator_;
    QImage image_;
    QImage striped_;  // image_ with black lines between its own, when asked for
    bool halfSize_ = false;
    bool renderBoth_ = true;
    bool pal_ = false;
    bool amxMouse_ = false;
    QPoint amxLast_;      // where the pointer was when last looked at
    bool amxSeen_ = false;
    void amxButtons(QMouseEvent* event);
    bool driveLightShown_ = false;
    bool driveCylinderShown_ = false;
    int driveLight_ = -1;
    void paintDriveLight(QPainter& painter, const QRect& light) const;
    void paintBeamMarker(QPainter& painter, const QRect& picture) const;
    void paintInterruptMarks(QPainter& painter, const QRect& picture) const;
    bool interruptsShown_ = false;
    QList<tuxape::Cpc::InterruptMark> interrupts_;
    std::vector<tuxape::Cpc::RaisedMark> raised_;
    struct InterruptTag {
        int line;
        QString text;
    };
    QList<InterruptTag> tagsOfInterrupts() const;
    void paintSyncMarks(QPainter& painter, const QRect& picture) const;
    bool syncsShown_ = false;
    tuxape::Cpc::SyncMarks syncs_;
    QString note_;
    int noteNumber_ = 0;  // which note is up, for the one gone to leave a later one alone
    void paintNote(QPainter& painter, const QRect& picture) const;
    QRect noteRect(const QRect& picture) const;
    struct ShownKey {
        int key;
        bool down;
        QString word, top, bottom;
    };
    QList<ShownKey> keys_;
    int keysCorner_ = 3;
    bool keysLarge_ = false;
    QTimer* keysTimer_ = nullptr;
    QElapsedTimer keysLetGo_;  // since no key has been held
    tuxape::KeyTables keyTables_;
    void watchKeys();
    void paintKeys(QPainter& painter, const QRect& picture) const;
    void repaintOverlay();
    int beamLine_ = -1;
    int beamColumn_ = -1;
    CrtView* crt_ = nullptr;
    Gt65View* gt65_ = nullptr;
    // The shader's widget that is there, the CTM644's or the GT65's.
    QOpenGLWidget* tubeView() const;
    bool tubeFailed() const;
    bool syncWanted_ = true;
    int swapsPerFrame_ = 0;
    int swaps_ = 0;
    void updateDisplayClock();
    bool numLock_ = true;

    void fetchFrame();
    void handleKey(QKeyEvent* event, bool pressed);
    bool isCpcKey(const QKeyEvent* event) const;
};

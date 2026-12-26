#pragma once

#include <functional>
#include <vector>

#include <QImage>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLWidget>

#include "crtlook.h"

class QOpenGLFramebufferObject;
class QPainter;

// The picture as an Amstrad GT65 green monitor shows it, drawn by the
// graphics card: the curve of its glass and its rounded corners, its fine
// scan lines that the brightest light fills in, the glow, its phosphor's
// green and the little of each picture it still holds at the next. A shader
// of its own, apart from the CTM644's (CrtView): calibrated on the user's
// photographs of their GT65 showing the cards of tools/gt65-test-cards.bas.
// The sliders are the CTM644's (CrtLook); the mask's and the fringe's do
// nothing here, a green tube having neither.
//
// Gt65Renderer does the drawing, in whatever OpenGL context is current;
// Gt65View is the widget that shows it.
class Gt65Renderer : protected QOpenGLFunctions {
public:
    // To be called with a context current; false if its graphics card
    // will not have the shaders. release() too needs the context.
    bool initialize();
    void release();
    // The picture to show: one row to a scan line of the CPC, in the green
    // monitor's colours (its green channel is the light).
    void setFrame(const QImage& frame);
    bool hasFrame() const { return !frame_.isNull(); }
    // Draws the picture over the whole of a framebuffer of that many
    // pixels.
    void draw(GLuint framebuffer, const QSize& pixels, const CrtLook& look = {});

    // A picture drawn without any window, for a screenshot or a test: the
    // last of the frames, drawn one after the other as the machine gives
    // them, so that the phosphor holds a little of those before it. Null if
    // it cannot be done here.
    static QImage render(const std::vector<QImage>& frames, const QSize& pixels, const CrtLook& look = {});
    // How long the graphics card takes to draw a picture of that size, in
    // milliseconds. Negative if it cannot be done.
    static double measure(const QSize& pixels, const CrtLook& look = {}, int times = 200);
    // Whether this graphics card needs Light to keep up with the machine.
    static bool slowCard();

private:
    void smooth(GLuint texture);
    bool prepare(bool light);
    bool fit(QOpenGLFramebufferObject*& buffer, const QSize& size);
    void clear(QOpenGLFramebufferObject* buffer);

    QImage frame_;
    bool dirty_ = false;
    bool fresh_ = false;  // a picture not yet drawn into the light
    GLuint frameTexture_ = 0;
    QSize textureSize_;
    QOpenGLShaderProgram blur_;
    QOpenGLShaderProgram beam_;
    QOpenGLShaderProgram glassMaker_;
    QOpenGLShaderProgram tube_;
    QOpenGLShaderProgram behind_;
    QOpenGLFramebufferObject* glow_[5] = {};
    bool light_ = false;  // what the programs were made for
    // The light along each scan line, two pictures of it in turn: the
    // latest, and the one before, which the phosphor still holds a little of.
    QOpenGLFramebufferObject* beams_[2] = {};
    int latest_ = 0;
    QOpenGLFramebufferObject* glass_ = nullptr;  // the tube's face
    QOpenGLFramebufferObject* small_ = nullptr;  // Light's tube
    CrtLook glassLook_;
    bool glassDrawn_ = false;
};

// The widget: a child of the screen widget, which keeps the keyboard and
// the mouse.
class Gt65View : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit Gt65View(QWidget* parent = nullptr);
    ~Gt65View() override;

    // Whether widgets can be drawn by the graphics card on this display.
    static bool supported();

    void setFrame(const QImage& frame);
    void setLook(const CrtLook& look);
    const CrtLook& look() const { return look_; }
    CrtLook::Quality quality() const { return drawn_.quality; }
    bool failed() const { return failed_; }

    // Drawn over the picture, in the view's own coordinates.
    std::function<void(QPainter&)> overlay;

signals:
    // No drawing with the graphics card here after all.
    void unusable();

protected:
    void initializeGL() override;
    void paintGL() override;
    void showEvent(QShowEvent* event) override;

private:
    Gt65Renderer renderer_;
    CrtLook look_;
    CrtLook drawn_;  // the same, Automatic settled
    bool failed_ = false;
};

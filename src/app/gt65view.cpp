#include "gt65view.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QPainter>
#include <QTimer>
#include <QVector2D>
#include <QVector3D>

namespace {

// What the user's photographs of their GT65 show (reference/gt65/, cards
// of tools/gt65-test-cards.bas):
//   - its green, from the main camera at a fixed exposure: red is 3 % of
//     the green and blue 42 % (the front camera saw 13 % and 23 %);
//   - the scan lines: in the middle tones the dark between two lines
//     falls to a fifth of the line's light, finer than on the CTM644;
//     in the brightest the beam widens and the lines close up (four
//     fifths);
//   - the phosphor is a fast one: between two passes of the beam it falls
//     to some 7 % of its light; a square put out is gone at the next
//     picture of the video but for a hundredth or two. A twentieth of each
//     picture is held at the next one;
//   - a one-pixel stroke of mode 2 is seen wider than on the CTM644: the
//     spot runs further into the pixels beside it;
//   - the tube is smaller than the CTM644's (a 310GNB31, 31 cm across
//     against the CTM644's 37, as Amstrad's service manual lists them):
//     the picture fills its face as on the CTM644, but its glass is more
//     curved for its size, the lines of the grid card bowing two fifths
//     more, and its face has much rounder corners.
const QVector3D kPhosphor(0.03f, 1.0f, 0.42f);
constexpr float kAfterglow = 0.05f;
// The most Light draws of the tube: as many pixels across as a frame has
// texels, and three rows to a scan line, which still show the lines.
constexpr QSize kLightSize(768, 810);
// High is for a card that draws a full screen of it within this many
// milliseconds: a CPC frame lasts 20, and the windows are to be drawn too.
constexpr double kHighAtMost = 8.0;

const char* const kHighHead = R"(
#ifdef GL_ES
precision highp float;
#endif
#define LIGHT_OF(c) pow(c, vec3(2.2))
)";
const char* const kLightHead = R"(
#ifdef GL_ES
precision highp float;
#endif
#define LIGHT
#define LIGHT_OF(c) ((c) * (c))
)";

const char* const kVertex = R"(
attribute vec2 position;
uniform float flip;
varying vec2 uv;
void main()
{
    uv = vec2(position.x, position.y * flip) * 0.5 + 0.5;
    gl_Position = vec4(position, 0.0, 1.0);
}
)";

// A blur along one direction, nine taps two strides wide; light kept as
// its square root between two passes.
const char* const kBlur = R"(
uniform sampler2D source;
uniform vec2 stride;
uniform float decode;
varying vec2 uv;
vec3 fetch(vec2 at)
{
    vec3 c = texture2D(source, at).rgb;
    return decode > 0.5 ? LIGHT_OF(c) : c * c;
}
void main()
{
    vec3 sum = fetch(uv) * 0.2042;
    sum += (fetch(uv + stride) + fetch(uv - stride)) * 0.1802;
    sum += (fetch(uv + 2.0 * stride) + fetch(uv - 2.0 * stride)) * 0.1238;
    sum += (fetch(uv + 3.0 * stride) + fetch(uv - 3.0 * stride)) * 0.0663;
    sum += (fetch(uv + 4.0 * stride) + fetch(uv - 4.0 * stride)) * 0.0276;
    gl_FragColor = vec4(sqrt(sum), 1.0);
}
)";

// The light along each scan line, one row to a line, in square roots: the
// spot runs a little into its neighbours, and what the phosphor still holds
// of the last picture is added. One gun, one colour: the light is the green.
const char* const kBeam = R"(
uniform sampler2D frame;
uniform sampler2D before;
uniform vec2 frameSize;
uniform float blur;
uniform float afterglow;
varying vec2 uv;
float lightAt(vec2 at)
{
    return LIGHT_OF(texture2D(frame, at).rgb).g;
}
void main()
{
    float v = (floor(uv.y * frameSize.y) + 0.5) / frameSize.y;
    float spot = 1.3 * blur / frameSize.x;
    float beam = lightAt(vec2(uv.x - spot, v)) * 0.23 + lightAt(vec2(uv.x, v)) * 0.54
               + lightAt(vec2(uv.x + spot, v)) * 0.23;
    float held = texture2D(before, uv).g;
    beam = mix(beam, held * held, afterglow);
    gl_FragColor = vec4(vec3(sqrt(beam)), 1.0);
}
)";

// The tube's face with its darker edges, in alpha; drawn again only when
// the picture's size or the curve change.
const char* const kGlass = R"(
uniform float curve;
varying vec2 uv;
void main()
{
    vec2 p = uv * 2.0 - 1.0;
    vec2 q = p * (1.0 + vec2(0.035, 0.047) * curve * p.yx * p.yx);
    float corner = 0.30;
    vec2 edge = abs(q) - vec2(1.0 - corner);
    float face = 1.0 - smoothstep(-0.006, 0.002, length(max(edge, 0.0)) - corner);
    face *= 1.0 - 0.10 * dot(p, p);
    vec4 glass = vec4(vec3(0.5), face);
#ifdef LIGHT
    glass = sqrt(glass);
#endif
    gl_FragColor = glass;
}
)";

// Light's last step: the tube, drawn smaller, behind the glass.
const char* const kBehind = R"(
uniform sampler2D tube;
uniform sampler2D glass;
uniform vec2 outSize;
varying vec2 uv;
void main()
{
    vec4 g = texture2D(glass, gl_FragCoord.xy / outSize);
    gl_FragColor = vec4(texture2D(tube, uv).rgb * g.rgb * (1.8257 * g.a), 1.0);
}
)";

const char* const kTube = R"(
uniform sampler2D beams;
uniform sampler2D glass;
uniform sampler2D tight;
uniform sampler2D wide;
uniform vec2 frameSize;
uniform vec2 outSize;
uniform float curve;
uniform float lines;
uniform float glow;
uniform vec3 phosphor;
varying vec2 uv;

float scanline(float row, float x)
{
    float c = texture2D(beams, vec2(x / frameSize.x, (row + 0.5) / frameSize.y)).g;
    return c * c;
}

void main()
{
    vec2 p = uv * 2.0 - 1.0;
    vec2 q = p * (1.0 + vec2(0.035, 0.047) * curve * p.yx * p.yx);
    vec2 s = q * 0.5 + 0.5;

    // The two scan lines this place lies between. The beam is fine in the
    // middle tones and widens in the brightest, as the photographs show.
    float x = s.x * frameSize.x;
    float y = s.y * frameSize.y - 0.5;
    float row = floor(y);
    float f = y - row;
    float c0 = scanline(row, x);
    float c1 = scanline(row + 1.0, x);
    float sharp = clamp((outSize.y / frameSize.y - 2.0) / 2.0, 0.0, 1.0) * min(lines, 1.0);
    float fine = 1.0 / (1.0 + 0.6 * max(lines - 1.0, 0.0));
    float w0 = (0.23 + 0.16 * c0 * c0) * fine;
    float w1 = (0.23 + 0.16 * c1 * c1) * fine;
    float beam = c0 * exp(-f * f / (2.0 * w0 * w0)) + c1 * exp(-(1.0 - f) * (1.0 - f) / (2.0 * w1 * w1));
    beam = mix(mix(c0, c1, f), beam / 0.80, sharp);

#ifndef LIGHT
    vec4 still = texture2D(glass, gl_FragCoord.xy / outSize);
    beam *= still.r * 2.0;
#endif

    float close = texture2D(tight, s).g;
    float distant = texture2D(wide, s).g;
    float shine = beam + (close * close * 0.12 + distant * distant * 0.085) * glow;
    vec3 colour = shine * phosphor;

#ifdef LIGHT
    gl_FragColor = vec4(sqrt(clamp(colour * 0.6, 0.0, 1.0)), 1.0);
#else
    gl_FragColor = vec4(pow(clamp(colour * still.a, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
#endif
}
)";

}  // namespace

// ---- the drawing ----------------------------------------------------------------

void Gt65Renderer::setFrame(const QImage& frame)
{
    frame_ = frame.convertToFormat(QImage::Format_RGBX8888);
    dirty_ = true;
    fresh_ = true;
}

bool Gt65Renderer::initialize()
{
    initializeOpenGLFunctions();
    for (QOpenGLFramebufferObject*& buffer : glow_)
        buffer = nullptr;
    beams_[0] = beams_[1] = glass_ = small_ = nullptr;
    glassDrawn_ = false;
    frameTexture_ = 0;
    textureSize_ = QSize();
    glGenTextures(1, &frameTexture_);
    smooth(frameTexture_);
    dirty_ = fresh_ = true;
    return prepare(false);
}

void Gt65Renderer::smooth(GLuint texture)
{
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

bool Gt65Renderer::prepare(bool light)
{
    light_ = light;
    const auto build = [light](QOpenGLShaderProgram& program, const char* fragment) {
        program.removeAllShaders();
        program.bindAttributeLocation("position", 0);
        return program.addShaderFromSourceCode(QOpenGLShader::Vertex, kVertex) &&
               program.addShaderFromSourceCode(QOpenGLShader::Fragment,
                                               QByteArray(light ? kLightHead : kHighHead) + fragment) &&
               program.link();
    };
    if (!build(blur_, kBlur) || !build(beam_, kBeam) || !build(glassMaker_, kGlass) || !build(tube_, kTube)
        || (light && !build(behind_, kBehind)))
        return false;
    static const QSize kHigh[5] = {{384, 270}, {384, 270}, {192, 135}, {96, 68}, {96, 68}};
    static const QSize kLight[5] = {{192, 135}, {192, 135}, {96, 68}, {96, 68}, {96, 68}};
    bool sound = true;
    for (int i = 0; i < 5; ++i) {
        delete glow_[i];
        glow_[i] = new QOpenGLFramebufferObject(light ? kLight[i] : kHigh[i]);
        smooth(glow_[i]->texture());
        sound = sound && glow_[i]->isValid();
    }
    return sound;
}

bool Gt65Renderer::fit(QOpenGLFramebufferObject*& buffer, const QSize& size)
{
    if (buffer && buffer->size() == size)
        return false;
    delete buffer;
    buffer = new QOpenGLFramebufferObject(size);
    smooth(buffer->texture());
    return true;
}

void Gt65Renderer::clear(QOpenGLFramebufferObject* buffer)
{
    buffer->bind();
    glViewport(0, 0, buffer->width(), buffer->height());
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
}

void Gt65Renderer::release()
{
    for (QOpenGLFramebufferObject*& buffer : glow_) {
        delete buffer;
        buffer = nullptr;
    }
    for (QOpenGLFramebufferObject** buffer : {&beams_[0], &beams_[1], &glass_, &small_}) {
        delete *buffer;
        *buffer = nullptr;
    }
    if (frameTexture_)
        glDeleteTextures(1, &frameTexture_);
    frameTexture_ = 0;
    textureSize_ = QSize();
    for (QOpenGLShaderProgram* program : {&blur_, &beam_, &glassMaker_, &tube_, &behind_})
        program->removeAllShaders();
}

void Gt65Renderer::draw(GLuint framebuffer, const QSize& pixels, const CrtLook& look)
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    if (frame_.isNull() || !frameTexture_ || !glow_[0]) {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glClear(GL_COLOR_BUFFER_BIT);
        return;
    }
    const bool light = look.quality == CrtLook::Quality::Light;
    if (light != light_)
        prepare(light);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, frameTexture_);
    if (dirty_) {
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        if (frame_.size() != textureSize_) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, frame_.width(), frame_.height(), 0, GL_RGBA, GL_UNSIGNED_BYTE,
                         frame_.constBits());
            textureSize_ = frame_.size();
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, frame_.width(), frame_.height(), GL_RGBA, GL_UNSIGNED_BYTE,
                            frame_.constBits());
        }
        dirty_ = false;
    }

    static const GLfloat kQuad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
    const float texels = static_cast<float>(frame_.width()), lines = static_cast<float>(frame_.height());

    // The glow: the picture blurred a little, then a great deal.
    blur_.bind();
    blur_.enableAttributeArray(0);
    blur_.setAttributeArray(0, GL_FLOAT, kQuad, 2);
    blur_.setUniformValue("source", 0);
    blur_.setUniformValue("flip", 1.0f);
    const auto pass = [&](int target, GLuint source, float dx, float dy, bool decode) {
        glow_[target]->bind();
        glViewport(0, 0, glow_[target]->width(), glow_[target]->height());
        glClear(GL_COLOR_BUFFER_BIT);
        glBindTexture(GL_TEXTURE_2D, source);
        blur_.setUniformValue("stride", QVector2D(dx, dy));
        blur_.setUniformValue("decode", decode ? 1.0f : 0.0f);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    };
    pass(0, frameTexture_, 1.2f / texels, 0.0f, true);
    pass(1, glow_[0]->texture(), 0.0f, 0.6f / lines, false);
    pass(2, glow_[1]->texture(), 2.0f / 384.0f, 0.0f, false);
    pass(3, glow_[2]->texture(), 0.0f, 2.0f / 135.0f, false);
    pass(4, glow_[3]->texture(), 2.6f / 96.0f, 0.0f, false);
    pass(3, glow_[4]->texture(), 0.0f, 2.6f / 68.0f, false);
    blur_.disableAttributeArray(0);
    blur_.release();

    const auto begin = [&](QOpenGLShaderProgram& program, float flip) {
        program.bind();
        program.enableAttributeArray(0);
        program.setAttributeArray(0, GL_FLOAT, kQuad, 2);
        program.setUniformValue("flip", flip);
    };
    const auto over = [&](QOpenGLShaderProgram& program, const QSize& size) {
        glViewport(0, 0, size.width(), size.height());
        // Cleared though all of it is drawn over: a graphics card that
        // works tile by tile would otherwise first read what was there.
        glClear(GL_COLOR_BUFFER_BIT);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        program.disableAttributeArray(0);
        program.release();
    };
    const auto put = [&](int unit, GLuint texture) {
        glActiveTexture(GL_TEXTURE0 + unit);
        glBindTexture(GL_TEXTURE_2D, texture);
    };

    // The light along the scan lines, once for each picture of the machine:
    // a screen showing a picture twice must not take the afterglow twice.
    const QSize beamSize(frame_.width() * (light ? 1 : 2), frame_.height());
    const bool made = fit(beams_[0], beamSize) | fit(beams_[1], beamSize);
    if (made) {
        clear(beams_[0]);
        clear(beams_[1]);
        fresh_ = true;
    }
    if (fresh_) {
        latest_ ^= 1;
        begin(beam_, 1.0f);
        beam_.setUniformValue("frame", 0);
        beam_.setUniformValue("before", 1);
        beam_.setUniformValue("frameSize", QVector2D(texels, lines));
        beam_.setUniformValue("blur", look.blur / 100.0f);
        beam_.setUniformValue("afterglow", kAfterglow);
        beams_[latest_]->bind();
        put(1, beams_[latest_ ^ 1]->texture());
        put(0, frameTexture_);
        over(beam_, beamSize);
        fresh_ = false;
    }

    // The glass, if it is not the last picture's.
    const int wide = pixels.width(), high = pixels.height();
    const bool resized = fit(glass_, pixels);
    if (resized || !glassDrawn_ || look.curvature != glassLook_.curvature || look.quality != glassLook_.quality) {
        begin(glassMaker_, -1.0f);
        glassMaker_.setUniformValue("curve", look.curvature / 100.0f);
        glass_->bind();
        over(glassMaker_, pixels);
        glassLook_ = look;
        glassDrawn_ = true;
    }

    // The tube: on the screen, or smaller for the glass to be put before.
    const QSize drawn = light ? pixels.boundedTo(kLightSize) : pixels;
    if (light) {
        fit(small_, drawn);
        small_->bind();
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    }
    begin(tube_, light ? 1.0f : -1.0f);
    tube_.setUniformValue("beams", 0);
    tube_.setUniformValue("tight", 1);
    tube_.setUniformValue("wide", 2);
    tube_.setUniformValue("glass", 3);
    tube_.setUniformValue("frameSize", QVector2D(texels, lines));
    tube_.setUniformValue("outSize", QVector2D(static_cast<float>(wide), static_cast<float>(high)));
    tube_.setUniformValue("curve", look.curvature / 100.0f);
    tube_.setUniformValue("lines", look.scanLines / 100.0f);
    tube_.setUniformValue("glow", look.glow / 100.0f * (light ? 1.5f : 1.0f));
    tube_.setUniformValue("phosphor", kPhosphor);
    put(3, glass_->texture());
    put(2, glow_[3]->texture());
    put(1, glow_[1]->texture());
    put(0, beams_[latest_]->texture());
    over(tube_, drawn);
    if (!light)
        return;
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    begin(behind_, -1.0f);
    behind_.setUniformValue("tube", 0);
    behind_.setUniformValue("glass", 1);
    behind_.setUniformValue("outSize", QVector2D(static_cast<float>(wide), static_cast<float>(high)));
    put(1, glass_->texture());
    put(0, small_->texture());
    over(behind_, pixels);
}

QImage Gt65Renderer::render(const std::vector<QImage>& frames, const QSize& pixels, const CrtLook& look)
{
    QOpenGLContext context;
    QOffscreenSurface surface;
    surface.create();
    if (frames.empty() || !context.create() || !surface.isValid() || !context.makeCurrent(&surface))
        return {};
    QImage picture;
    {
        Gt65Renderer renderer;
        if (renderer.initialize()) {
            QOpenGLFramebufferObject target(pixels);
            for (const QImage& frame : frames) {
                renderer.setFrame(frame);
                renderer.draw(target.handle(), pixels, look);
            }
            picture = target.toImage().convertToFormat(QImage::Format_RGB32);
        }
        renderer.release();
    }
    context.doneCurrent();
    return picture;
}

bool Gt65Renderer::slowCard()
{
    static const bool slow = [] {
        CrtLook high;
        high.quality = CrtLook::Quality::High;
        return measure(QSize(1440, 1080), high, 8) > kHighAtMost;
    }();
    return slow;
}

double Gt65Renderer::measure(const QSize& pixels, const CrtLook& look, int times)
{
    QOpenGLContext context;
    QOffscreenSurface surface;
    surface.create();
    if (!context.create() || !surface.isValid() || !context.makeCurrent(&surface))
        return -1.0;
    double each = -1.0;
    {
        Gt65Renderer renderer;
        if (renderer.initialize()) {
            QOpenGLFramebufferObject target(pixels);
            QImage frame(768, 270, QImage::Format_RGB32);
            QElapsedTimer timer;
            for (int n = -std::max(2, times / 10); n < times; ++n) {
                if (n == 0) {
                    renderer.glFinish();
                    timer.start();
                }
                frame.fill(QColor(0, (n * 7) & 255, 0));
                renderer.setFrame(frame);
                renderer.draw(target.handle(), pixels, look);
            }
            renderer.glFinish();
            each = static_cast<double>(timer.nsecsElapsed()) / 1e6 / times;
        }
        renderer.release();
    }
    context.doneCurrent();
    return each;
}

// ---- the widget -----------------------------------------------------------------

bool Gt65View::supported()
{
    static const QStringList kWithout = {"offscreen", "minimal", "linuxfb", "vnc"};
    return !kWithout.contains(QGuiApplication::platformName());
}

Gt65View::Gt65View(QWidget* parent)
    : QOpenGLWidget(parent)
{
}

Gt65View::~Gt65View()
{
    if (context()) {
        makeCurrent();
        renderer_.release();
        doneCurrent();
    }
}

void Gt65View::setFrame(const QImage& frame)
{
    renderer_.setFrame(frame);
    update();
}

void Gt65View::setLook(const CrtLook& look)
{
    look_ = drawn_ = look;
    if (look.quality == CrtLook::Quality::Automatic)
        drawn_.quality = Gt65Renderer::slowCard() ? CrtLook::Quality::Light : CrtLook::Quality::High;
    update();
}

void Gt65View::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    QTimer::singleShot(300, this, [this] {
        if (isVisible() && !isValid() && !failed_) {
            failed_ = true;
            emit unusable();
        }
    });
}

void Gt65View::initializeGL()
{
    connect(context(), &QOpenGLContext::aboutToBeDestroyed, this, [this] {
        makeCurrent();
        renderer_.release();
        doneCurrent();
    });
    if (!renderer_.initialize()) {
        failed_ = true;
        emit unusable();
    }
}

void Gt65View::paintGL()
{
    if (failed_)
        return;
    const qreal ratio = devicePixelRatioF();
    renderer_.draw(defaultFramebufferObject(),
                   QSize(static_cast<int>(std::lround(width() * ratio)), static_cast<int>(std::lround(height() * ratio))),
                   drawn_);
    if (overlay) {
        QPainter painter(this);
        overlay(painter);
    }
}

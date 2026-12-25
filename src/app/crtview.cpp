#include "crtview.h"

#include <algorithm>
#include <cmath>

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QPainter>
#include <QTimer>

namespace {

// What was measured on the photographs, in pixels of mode 1 (a 320th of
// the picture's width, borders left out) and in scan lines:
//   - the mask is a slot mask; a triad of it is 0.85 pixel wide, a slot
//     0.82 line high, alternate columns half a slot down;
//   - a line one pixel thick is seen 1.4 pixel thick: the beam's spot;
//   - scan lines show most in the middle tones: the beam is finer there;
//   - right beside a large bright area the dark is lit to a few hundredths
//     of it, and still to a hundredth a third of the screen away;
//   - blue lands a fifth of a pixel to the right of red and green, wider.
constexpr double kTriad = 0.85;
constexpr double kSlot = 0.82;
// The whole frame, borders included, is this many mode 1 pixels wide.
constexpr double kFrameWidth = 384.0;
// The most Light draws of the tube: as many pixels across as a frame has
// texels, and three rows to a scan line, which still show the lines.
constexpr QSize kLightSize(768, 810);
// High is for a card that draws a full screen of it within this many
// milliseconds: a CPC frame lasts 20, and the windows are to be drawn too.
constexpr double kHighAtMost = 8.0;

// What the fragment programs start with. A screen's light goes as the 2.2th
// power of what it is sent; Light takes the square for it both ways, which
// costs a graphics card far less.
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

// A blur along one direction, nine taps two strides wide. Light is kept
// as its square root between two passes: eight bits hold the dark well
// that way.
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

// The light along each scan line, worked out once for the whole picture
// and not at every pixel of the screen: a picture one row to a scan line,
// in square roots as the blur's.
const char* const kBeam = R"(
uniform sampler2D frame;
uniform vec2 frameSize;   // the frame: texels across, scan lines down
uniform float blur;
uniform float fringe;
varying vec2 uv;

// The light of one scan line at a place along it. The spot is not a
// point: each pixel runs into its neighbours. The blue gun lands a little
// to the right of the others, and its spot is wider.
vec3 scanline(float row, float x)
{
    float v = (row + 0.5) / frameSize.y;
    float du = 1.0 / frameSize.x;
    float u = x * du;
    float spot = 0.9 * blur * du;
    vec3 a = LIGHT_OF(texture2D(frame, vec2(u - spot, v)).rgb);
    vec3 b = LIGHT_OF(texture2D(frame, vec2(u, v)).rgb);
    vec3 c = LIGHT_OF(texture2D(frame, vec2(u + spot, v)).rgb);
    vec3 beam = a * 0.23 + b * 0.54 + c * 0.23;
    float ub = u - 0.40 * fringe * du;
    float wider = spot + 0.4 * fringe * du;
    vec3 blue = LIGHT_OF(vec3(texture2D(frame, vec2(ub - wider, v)).b, texture2D(frame, vec2(ub, v)).b,
                              texture2D(frame, vec2(ub + wider, v)).b));
    return vec3(beam.rg, dot(blue, vec3(0.27, 0.46, 0.27)));
}

void main()
{
    gl_FragColor = vec4(sqrt(scanline(floor(uv.y * frameSize.y), uv.x * frameSize.x)), 1.0);
}
)";

// What of the glass does not change from one picture to the next: the
// mask (halved: it goes above 1) and, in alpha, the tube's face with its
// darker edges. Drawn again only when the picture's size or the settings
// change. For Light, both as the screen takes them.
const char* const kGlass = R"(
uniform float triad;      // the mask's pitch in screen pixels; 0: no mask
uniform float depth;      // how dark the mask is, 0 to 1
uniform float slot;       // a slot's height in screen pixels; 0: stripes
uniform float curve;
varying vec2 uv;
void main()
{
    vec2 p = uv * 2.0 - 1.0;
    vec2 q = p * (1.0 + vec2(0.025, 0.034) * curve * p.yx * p.yx);
    vec2 edge = abs(q) - vec2(0.93);
    float face = 1.0 - smoothstep(-0.006, 0.002, length(max(edge, 0.0)) - 0.07);
    face *= 1.0 - 0.10 * dot(p, p);

    // The mask, as the photographs show it enlarged: stripes of red, green
    // and blue phosphor, three to a triad, cut into slots: bright beads
    // with rounded ends, a dark line between two triads and a dark gap
    // between two slots, those of one triad half a slot lower than its
    // neighbour's. A screen with few pixels shows the stripes alone.
    vec3 mask = vec3(1.0);
    if (triad > 0.0) {
        vec2 at = gl_FragCoord.xy;
        float across = at.x / triad;
        float third = fract(across) * 3.0;
        float stripe = floor(third);
        vec3 lit = vec3(stripe == 0.0, stripe == 1.0, stripe == 2.0);
        mask = mix(vec3(max(1.0 - 0.55 * depth, 0.0)), vec3(1.0 + 0.30 * min(depth, 1.5)), lit);
        if (slot > 0.0) {
            float bead = 1.0 - smoothstep(0.62, 1.0, abs(fract(across) - 0.5) * 2.0);
            float down = fract((at.y + mod(floor(across), 2.0) * slot * 0.5) / slot);
            bead *= smoothstep(0.0, 0.26, down) * smoothstep(0.0, 0.26, 1.0 - down);
            mask *= mix(max(1.0 - 0.8 * depth, 0.0), 1.0, bead) * 1.3;
        }
    }

    vec4 glass = vec4(mask * 0.5, face);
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
    // The tube was darkened to 0.6 and the mask halved: 1.8257 is the
    // square root of what that took.
    gl_FragColor = vec4(texture2D(tube, uv).rgb * g.rgb * (1.8257 * g.a), 1.0);
}
)";

const char* const kTube = R"(
uniform sampler2D beams;    // the light along each scan line (kBeam)
uniform sampler2D glass;    // the mask and the tube's face (kGlass)
uniform sampler2D tight;
uniform sampler2D wide;
uniform vec2 frameSize;   // the frame: texels across, scan lines down
uniform vec2 outSize;     // the picture on the screen, in its pixels
// The user's settings, 1 being TuxAPE's own: the curve of the glass, how
// much the scan lines show and the glow.
uniform float curve;
uniform float lines;
uniform float glow;
varying vec2 uv;

vec3 scanline(float row, float x)
{
    vec3 c = texture2D(beams, vec2(x / frameSize.x, (row + 0.5) / frameSize.y)).rgb;
    return c * c;
}

void main()
{
    // The glass is curved: the picture's corners draw in.
    vec2 p = uv * 2.0 - 1.0;
    vec2 q = p * (1.0 + vec2(0.025, 0.034) * curve * p.yx * p.yx);
    vec2 s = q * 0.5 + 0.5;

    // The two scan lines this place lies between. A brighter beam is a
    // wider one; where the screen has too few pixels to a line to show
    // them, the lines run together.
    float x = s.x * frameSize.x;
    float y = s.y * frameSize.y - 0.5;
    float row = floor(y);
    float f = y - row;
    vec3 c0 = scanline(row, x);
    vec3 c1 = scanline(row + 1.0, x);
    float sharp = clamp((outSize.y / frameSize.y - 2.0) / 2.0, 0.0, 1.0) * min(lines, 1.0);
    float fine = 1.0 / (1.0 + 0.6 * max(lines - 1.0, 0.0));
    vec3 w0 = mix(vec3(0.27), vec3(0.37), c0) * fine;
    vec3 w1 = mix(vec3(0.27), vec3(0.37), c1) * fine;
    vec3 beam = c0 * exp(-f * f / (2.0 * w0 * w0)) + c1 * exp(-(1.0 - f) * (1.0 - f) / (2.0 * w1 * w1));
    beam = mix(mix(c0, c1, f), beam / 0.87, sharp);

#ifndef LIGHT
    // In front of it, the mask; Light puts the glass there afterwards.
    vec4 still = texture2D(glass, gl_FragCoord.xy / outSize);
    beam *= still.rgb * 2.0;
#endif

    // The glow of what is bright on what is around it: close by, and
    // far across the glass.
    vec3 close = texture2D(tight, s).rgb;
    vec3 distant = texture2D(wide, s).rgb;
    vec3 colour = beam + (close * close * 0.12 + distant * distant * 0.085) * glow;
    // The tube's white is a cold one.
    colour *= vec3(0.95, 0.99, 1.05);

#ifdef LIGHT
    // The brightest is above white until the mask is in front of it: room
    // is left for it.
    gl_FragColor = vec4(sqrt(clamp(colour * 0.6, 0.0, 1.0)), 1.0);
#else
    gl_FragColor = vec4(pow(clamp(colour * still.a, 0.0, 1.0), vec3(1.0 / 2.2)), 1.0);
#endif
}
)";

}  // namespace

// ---- the drawing ----------------------------------------------------------------

bool CrtRenderer::available()
{
    static const bool can = [] {
        QOpenGLContext probe;
        return probe.create();
    }();
    return can;
}

int CrtRenderer::triadPixels(int pictureWidth)
{
    const double real = kTriad * pictureWidth / kFrameWidth;
    // Three pixels are the least a triad can be drawn with; under half of
    // that the mask would be nothing like the real one.
    return real < 1.6 ? 0 : std::max(3, static_cast<int>(std::lround(real)));
}

void CrtRenderer::setFrame(const QImage& frame)
{
    frame_ = frame.convertToFormat(QImage::Format_RGBX8888);
    dirty_ = true;
}

bool CrtRenderer::initialize()
{
    initializeOpenGLFunctions();
    // What an earlier context held is gone with it.
    for (QOpenGLFramebufferObject*& buffer : glow_)
        buffer = nullptr;
    beams_ = glass_ = small_ = nullptr;
    frameTexture_ = 0;
    textureSize_ = QSize();

    glGenTextures(1, &frameTexture_);
    smooth(frameTexture_);
    dirty_ = true;
    return prepare(false);
}

void CrtRenderer::smooth(GLuint texture)
{
    glBindTexture(GL_TEXTURE_2D, texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

// The programs and the glow's pictures, for High or for Light.
bool CrtRenderer::prepare(bool light)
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
    // The glow is worked out on smaller and smaller pictures.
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

// A picture to draw in, made again when another size is wanted. True if it
// was.
bool CrtRenderer::fit(QOpenGLFramebufferObject*& buffer, const QSize& size)
{
    if (buffer && buffer->size() == size)
        return false;
    delete buffer;
    buffer = new QOpenGLFramebufferObject(size);
    smooth(buffer->texture());
    return true;
}

void CrtRenderer::release()
{
    for (QOpenGLFramebufferObject*& buffer : glow_) {
        delete buffer;
        buffer = nullptr;
    }
    for (QOpenGLFramebufferObject** buffer : {&beams_, &glass_, &small_}) {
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

void CrtRenderer::draw(GLuint framebuffer, const QSize& pixels, bool mask, const CrtLook& look)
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

    // Every step below is a program drawn over the whole of a picture.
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

    // The light along the scan lines.
    fit(beams_, QSize(frame_.width() * (light ? 1 : 2), frame_.height()));
    begin(beam_, 1.0f);
    beam_.setUniformValue("frame", 0);
    beam_.setUniformValue("frameSize", QVector2D(texels, lines));
    beam_.setUniformValue("blur", look.blur / 100.0f);
    beam_.setUniformValue("fringe", look.fringe / 100.0f);
    beams_->bind();
    put(0, frameTexture_);
    over(beam_, beams_->size());

    // The glass, if it is not the last picture's.
    const int wide = pixels.width(), high = pixels.height();
    const bool resized = fit(glass_, pixels);
    if (resized || mask != glassMask_ || look != glassLook_ || frame_.height() != glassLines_) {
        const double realTriad = kTriad * wide / kFrameWidth;
        const double slot = kSlot * high / lines;
        begin(glassMaker_, -1.0f);
        glassMaker_.setUniformValue("triad", static_cast<float>(mask ? triadPixels(wide) : 0));
        // The mask comes in as the picture grows large enough for it.
        glassMaker_.setUniformValue("depth",
                                    static_cast<float>(std::clamp((realTriad - 1.6) / 1.2, 0.0, 1.0) * look.mask / 100.0));
        glassMaker_.setUniformValue("slot", slot >= 4.0 ? static_cast<float>(std::lround(slot)) : 0.0f);
        glassMaker_.setUniformValue("curve", look.curvature / 100.0f);
        glass_->bind();
        over(glassMaker_, pixels);
        glassMask_ = mask;
        glassLook_ = look;
        glassLines_ = frame_.height();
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
    // Light has its glow behind the mask too, which takes some of it.
    tube_.setUniformValue("glow", look.glow / 100.0f * (light ? 1.5f : 1.0f));
    put(3, glass_->texture());
    put(2, glow_[3]->texture());
    put(1, glow_[1]->texture());
    put(0, beams_->texture());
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

QImage CrtRenderer::render(const QImage& frame, const QSize& pixels, bool mask, const CrtLook& look)
{
    QOpenGLContext context;
    QOffscreenSurface surface;
    surface.create();
    if (!context.create() || !surface.isValid() || !context.makeCurrent(&surface))
        return {};
    QImage picture;
    {
        CrtRenderer renderer;
        if (renderer.initialize()) {
            QOpenGLFramebufferObject target(pixels);
            renderer.setFrame(frame);
            renderer.draw(target.handle(), pixels, mask, look);
            picture = target.toImage().convertToFormat(QImage::Format_RGB32);
        }
        renderer.release();
    }
    context.doneCurrent();
    return picture;
}

bool CrtRenderer::slowCard()
{
    static const bool slow = [] {
        CrtLook high;
        high.quality = CrtLook::Quality::High;
        return measure(QSize(1440, 1080), nullptr, high, 8) > kHighAtMost;
    }();
    return slow;
}

double CrtRenderer::measure(const QSize& pixels, QString* card, const CrtLook& look, int times)
{
    QOpenGLContext context;
    QOffscreenSurface surface;
    surface.create();
    if (!context.create() || !surface.isValid() || !context.makeCurrent(&surface))
        return -1.0;
    double each = -1.0;
    {
        CrtRenderer renderer;
        if (renderer.initialize()) {
            if (card)
                *card = QString::fromLatin1(reinterpret_cast<const char*>(renderer.glGetString(GL_RENDERER)));
            QOpenGLFramebufferObject target(pixels);
            QImage frame(768, 270, QImage::Format_RGB32);
            // A new picture each time, as the machine gives one: the
            // sending of it counts too.
            QElapsedTimer timer;
            for (int n = -std::max(2, times / 10); n < times; ++n) {
                if (n == 0) {
                    renderer.glFinish();
                    timer.start();
                }
                frame.fill(QColor::fromHsv((n * 7) & 255, 200, 255));
                renderer.setFrame(frame);
                renderer.draw(target.handle(), pixels, true, look);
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

bool CrtView::supported()
{
    static const QStringList kWithout = {"offscreen", "minimal", "linuxfb", "vnc"};
    return !kWithout.contains(QGuiApplication::platformName());
}

void CrtView::setLook(const CrtLook& look)
{
    look_ = drawn_ = look;
    if (look.quality == CrtLook::Quality::Automatic)
        drawn_.quality = CrtRenderer::slowCard() ? CrtLook::Quality::Light : CrtLook::Quality::High;
    update();
}

CrtView::CrtView(QWidget* parent)
    : QOpenGLWidget(parent)
{
}

CrtView::~CrtView()
{
    if (context()) {
        makeCurrent();
        renderer_.release();
        doneCurrent();
    }
}

void CrtView::setFrame(const QImage& frame)
{
    renderer_.setFrame(frame);
    update();
}

void CrtView::setMask(bool on)
{
    mask_ = on;
    update();
}

// Where widgets cannot be drawn by the graphics card (a display with no
// such thing) the view never comes to life: said once it has had the time.
void CrtView::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    QTimer::singleShot(300, this, [this] {
        if (isVisible() && !isValid() && !failed_) {
            failed_ = true;
            emit unusable();
        }
    });
}

void CrtView::initializeGL()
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

void CrtView::paintGL()
{
    if (failed_)
        return;
    const qreal ratio = devicePixelRatioF();
    renderer_.draw(defaultFramebufferObject(),
                   QSize(static_cast<int>(std::lround(width() * ratio)), static_cast<int>(std::lround(height() * ratio))), mask_,
                   drawn_);
    if (overlay) {
        QPainter painter(this);
        overlay(painter);
    }
}

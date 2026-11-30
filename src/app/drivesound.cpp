#include "drivesound.h"

#include <algorithm>
#include <array>
#include <cmath>

#include <QByteArray>
#include <QFile>

namespace {

// The recorded sounds, as tools/drive-samples.py cut them: by kind, each
// with its variants, 16-bit samples at 44.1 kHz.
enum Kind { kLoop, kStart, kStop, kStep, kSeekIn, kSeekOut, kKinds };
constexpr int kRecordedRate = 44100;
using Sound = std::vector<int16_t>;

const std::array<std::vector<Sound>, kKinds>& recorded()
{
    static const std::array<std::vector<Sound>, kKinds> sounds = [] {
        std::array<std::vector<Sound>, kKinds> read;
        QFile file(QStringLiteral(":/sounds/drive.raw"));
        if (!file.open(QIODevice::ReadOnly))
            return read;
        const QByteArray all = file.readAll();
        for (qsizetype at = 0; at + 8 <= all.size();) {
            const auto* head = reinterpret_cast<const uint8_t*>(all.constData() + at);
            const uint32_t count = head[4] | head[5] << 8 | head[6] << 16 | static_cast<uint32_t>(head[7]) << 24;
            at += 8;
            if (at + static_cast<qsizetype>(count) * 2 > all.size() || head[0] >= kKinds)
                break;
            Sound sound(count);
            for (uint32_t i = 0; i < count; ++i)
                sound[i] = static_cast<int16_t>(static_cast<uint8_t>(all[at + 2 * i])
                                                | static_cast<uint8_t>(all[at + 2 * i + 1]) << 8);
            at += static_cast<qsizetype>(count) * 2;
            read[head[0]].push_back(std::move(sound));
        }
        return read;
    }();
    return sounds;
}

const Sound* soundOf(int kind, int variant)
{
    const auto& all = recorded()[static_cast<size_t>(kind)];
    return all.empty() ? nullptr : &all[static_cast<size_t>(variant) % all.size()];
}

// A sample between two, the recording's rate not being the device's.
float sampleAt(const Sound& sound, double at)
{
    const size_t i = static_cast<size_t>(at);
    if (i + 1 >= sound.size())
        return i < sound.size() ? sound[i] : 0.0f;
    const float t = static_cast<float>(at - static_cast<double>(i));
    return sound[i] + (sound[i + 1] - sound[i]) * t;
}

}  // namespace

void DriveSound::reset()
{
    running_ = false;
    loopAt_ = 0.0;
    loopGain_ = 0.0f;
    loopWait_ = 0;
    voices_.clear();
    pendingIn_ = pendingOut_ = 0;
    untilStep_ = 0;
    seek_ = -1;
}

void DriveSound::mix(std::vector<int16_t>& stereo, int rate, bool motor, int stepsIn, int stepsOut, int stepMicroseconds)
{
    if (rate <= 0)
        return;
    // A head never has more than a disc's width to cross.
    pendingIn_ = std::min(pendingIn_ + std::max(stepsIn, 0), 80);
    pendingOut_ = std::min(pendingOut_ + std::max(stepsOut, 0), 80);
    if (!motor && !running_ && loopGain_ <= 0.0f && voices_.empty() && pendingIn_ + pendingOut_ == 0)
        return;
    const double step = static_cast<double>(kRecordedRate) / rate;  // the recording's samples a sample
    const int interval = std::max(rate * 3 / 1000, static_cast<int>(static_cast<int64_t>(stepMicroseconds) * rate / 1000000));
    const double recordedInterval = interval * step;
    const float loopFadeIn = 1.0f / (0.05f * static_cast<float>(rate));
    const float quickFade = 1.0f / (0.03f * static_cast<float>(rate));
    const Sound* loop = soundOf(kLoop, 0);
    const auto random = [this] {
        noise_ ^= noise_ << 13;
        noise_ ^= noise_ >> 17;
        noise_ ^= noise_ << 5;
        return noise_;
    };

    for (size_t i = 0; i + 1 < stereo.size(); i += 2) {
        // The motor: starting, the loop coming in at the start's end; stopping,
        // the loop going as the stop is heard.
        if (motor && !running_) {
            running_ = true;
            if (const Sound* start = soundOf(kStart, 0)) {
                voices_.push_back({kStart, 0});
                loopWait_ = std::max(0, static_cast<int>((static_cast<double>(start->size()) - 0.05 * kRecordedRate) / step));
            }
            loopAt_ = 0.0;
        } else if (!motor && running_) {
            running_ = false;
            loopWait_ = 0;
            for (Voice& voice : voices_)
                if (voice.kind == kStart)
                    voice.fade = -quickFade;
            if (loopGain_ > 0.0f)
                voices_.push_back({kStop, 0});
        }
        float sound = 0.0f;
        if (loop && !loop->empty()) {
            if (loopWait_ > 0)
                --loopWait_;
            else
                loopGain_ = std::clamp(loopGain_ + (running_ ? loopFadeIn : -quickFade), 0.0f, 1.0f);
            if (loopGain_ > 0.0f) {
                // At equal power with the start or the stop it meets.
                sound += sampleAt(*loop, loopAt_) * std::sin(loopGain_ * 1.5707963f);
                loopAt_ += step;
                if (loopAt_ >= static_cast<double>(loop->size()))
                    loopAt_ -= static_cast<double>(loop->size());
            }
        }

        // The head: one step a click; several, a seek, heard for as long as
        // its steps take.
        if (pendingIn_ + pendingOut_ > 0 && --untilStep_ <= 0) {
            const int direction = pendingOut_ > 0 ? -1 : 1;
            int& pending = direction < 0 ? pendingOut_ : pendingIn_;
            const bool seeking = seek_ >= 0 && seekDirection_ == direction && voices_[static_cast<size_t>(seek_)].fade == 0.0f;
            // A seek lasts for all the steps still to come, a little more
            // than their time, so that the next step finds it still on.
            const double lasting = (pending + 0.3) * recordedInterval;
            if (seeking) {
                Voice& seek = voices_[static_cast<size_t>(seek_)];
                seek.left = std::max(seek.left, lasting);
            } else if (pending == 1) {
                voices_.push_back({kStep, static_cast<int>(random() % 16)});
            } else {
                voices_.push_back({direction < 0 ? kSeekOut : kSeekIn, 0, 0.0, 1.0f, 0.0f, lasting});
                seek_ = static_cast<int>(voices_.size()) - 1;
                seekDirection_ = direction;
            }
            --pending;
            untilStep_ = interval;
        }
        for (size_t v = 0; v < voices_.size(); ++v) {
            Voice& voice = voices_[v];
            const Sound* recordedSound = soundOf(voice.kind, voice.variant);
            if (!recordedSound || voice.gain <= 0.0f)
                continue;
            sound += sampleAt(*recordedSound, voice.at) * voice.gain;
            voice.at += step;
            voice.gain += voice.fade;
            if (voice.left >= 0.0) {
                // A seek: on as long as steps come; its sound gone round
                // again from a quarter in, if they outlast it.
                voice.left -= step;
                if (voice.left <= 0.0 && voice.fade == 0.0f)
                    voice.fade = -1.0f / (0.012f * static_cast<float>(rate));
                if (voice.at >= static_cast<double>(recordedSound->size()) - 1.0)
                    voice.at = static_cast<double>(recordedSound->size()) / 4.0;
            } else if (voice.at >= static_cast<double>(recordedSound->size())) {
                voice.gain = 0.0f;
            }
        }
        // Those heard to their end go, and the seek's place with them.
        if (!voices_.empty() && (i & 63) == 0) {
            for (size_t v = voices_.size(); v-- > 0;) {
                if (voices_[v].gain > 0.0f)
                    continue;
                voices_.erase(voices_.begin() + static_cast<std::ptrdiff_t>(v));
                if (seek_ == static_cast<int>(v))
                    seek_ = -1;
                else if (seek_ > static_cast<int>(v))
                    --seek_;
            }
        }
        const int add = static_cast<int>(sound);
        stereo[i] = static_cast<int16_t>(std::clamp(stereo[i] + add, -32768, 32767));
        stereo[i + 1] = static_cast<int16_t>(std::clamp(stereo[i + 1] + add, -32768, 32767));
    }
}

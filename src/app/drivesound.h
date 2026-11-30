#pragma once

#include <cstdint>
#include <vector>

// WinAPE's "Disc Drive Sounds", from a recording of a real CPC 6128's 3"
// drive (tools/drive-samples.py cut it into resources/drive.raw):
// - the motor starting, a knock before its whirr; the whirr, looped, while
//   it runs; the motor stopping, the whirr dying away;
// - a step of the head, a cylinder: a click, one of several heard;
// - a seek of several cylinders: the steps one after the other, as the
//   drive makes them inwards (even) or outwards to track 0 (uneven), at
//   the controller's step rate.
class DriveSound {
public:
    // Adds the drive's sounds to a stretch of sound: stereo samples at so
    // many a second. `stepsIn` and `stepsOut` are the cylinders the heads
    // have moved since the last call, inwards and outwards; the steps are
    // heard `stepMicroseconds` apart, as the controller makes them.
    void mix(std::vector<int16_t>& stereo, int rate, bool motor, int stepsIn, int stepsOut = 0,
             int stepMicroseconds = 12000);
    // Silence at once: the machine was reset, or the sounds turned off.
    void reset();

private:
    // A recorded sound being played: where in it, how loud.
    struct Voice {
        int kind = 0, variant = 0;
        double at = 0.0;          // in the recording's samples
        float gain = 1.0f;
        float fade = 0.0f;        // added to gain each sample; it stops at 0
        double left = -1.0;       // a seek: recorded samples still to play; -1 for all
    };
    bool running_ = false;        // the motor as it is heard
    double loopAt_ = 0.0;
    float loopGain_ = 0.0f;
    int loopWait_ = 0;            // samples before the loop comes in, after a start
    std::vector<Voice> voices_;
    int pendingIn_ = 0, pendingOut_ = 0;  // steps still to be heard
    int untilStep_ = 0;           // samples to the next of them
    int seek_ = -1;               // the seek being heard, in voices_, or -1
    int seekDirection_ = 0;       // 1 inwards, -1 outwards
    uint32_t noise_ = 0x2545F491;
};

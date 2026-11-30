#!/usr/bin/env python3
"""Cuts the sounds of a CPC 6128's disc drive out of a recording, for
src/app/resources/drive.raw.

    drive-samples.py recording.wav drive.raw [listen.wav]

The recording is the user's own, of their CPC 6128's 3" drive (EME), 92
seconds, mono, 44.1 kHz: the motor started and stopped twice, catalogues
and files read, with the head's seeks and steps between. The times below
are seconds into it, found on its envelope and spectrogram:

- the motor running: an even whirr, its lines at 684, 1260, 1373, 1410,
  1486 Hz and up, turning five times a second; looped, its seam and its
  meetings with the start and the stop crossfaded at equal power, for a
  linear crossfade of two noises dips by 3 dB and is heard as a breath;
- the motor starting (8.645 s, again at 30.735 s): some 40 ms twice as
  loud as it runs, a knock, then the whirr at once;
- the motor stopping (7.65 s): no knock, the whirr dies away in 60-80 ms;
- one step, a cylinder (the files read track after track, a step every
  0.6 s): a sharp click, gone in 60 ms;
- a seek inwards, from the catalogue to a file: steps every 12 ms
  (AMSDOS's SPECIFY), even, 28 to 42 of them;
- a seek outwards, back to track 0: the same rate but uneven, beginning
  with a knock.

A hum of the room, under 400 Hz, is there all along, even with the motor
stopped: every sound is high-passed at 150 Hz.

drive.raw holds the sounds one after the other, little-endian: a byte for
the kind (0 the motor running, a loop; 1 starting; 2 stopping; 3 a step;
4 a seek inwards; 5 a seek outwards), a byte for the variant, two bytes 0,
four bytes for the number of samples, then the samples, 16 bits, mono,
44100 a second.
"""
import struct
import sys
import wave

import numpy as np

RATE = 44100
LOOP = (46.0, 48.0)          # ten turns of the disc, nothing else heard
LOOP_FADE = 0.08             # crossfaded over its end, at equal power
START_STEADY = (8.72, 9.30)  # the whirr after the start's knock: the loop is brought to its level
START = (8.625, 9.305)       # its last 50 ms fade, as the loop comes in
STOP = (7.45, 7.85)          # its first 30 ms fade in, as the loop goes
STEPS = [24.0485, 24.6412, 25.2382, 25.8340, 11.9700]  # each click's onset
STEP_LENGTH = 0.09
SEEK_IN = (14.435, 14.95)
SEEK_OUT = (13.25, 13.655)


def high_pass(x, fc=150.0):
    w0 = 2 * np.pi * fc / RATE
    alpha = np.sin(w0) / (2 * 0.7071)
    c = np.cos(w0)
    b0, b1, b2 = (1 + c) / 2, -(1 + c), (1 + c) / 2
    a0, a1, a2 = 1 + alpha, -2 * c, 1 - alpha
    y = np.zeros_like(x)
    x1 = x2 = y1 = y2 = 0.0
    for i, v in enumerate(x):
        out = (b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x2, x1, y2, y1 = x1, v, y1, out
        y[i] = out
    return y


def equal_power(n):
    """Rising and falling gains whose powers add up to one all along."""
    t = np.linspace(0.0, 1.0, n)
    return np.sin(t * np.pi / 2), np.cos(t * np.pi / 2)


def cut(x, a, b):
    return x[int(round(a * RATE)):int(round(b * RATE))].copy()


def fade(s, into=0.0, out=0.0, power=False):
    """Linear fades, or with `power` the halves of an equal-power crossfade
    whose other half the player makes (the loop going or coming)."""
    n_in, n_out = int(into * RATE), int(out * RATE)
    if n_in:
        s[:n_in] *= equal_power(n_in)[0] if power else np.linspace(0.0, 1.0, n_in)
    if n_out:
        s[-n_out:] *= equal_power(n_out)[1] if power else np.linspace(1.0, 0.0, n_out)
    return s


def rms(s):
    return float(np.sqrt(np.mean(s * s)))


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    w = wave.open(sys.argv[1])
    assert w.getframerate() == RATE and w.getsampwidth() == 2
    raw = np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16).astype(np.float64)
    if w.getnchannels() == 2:
        raw = raw.reshape(-1, 2).mean(axis=1)
    x = high_pass(raw)

    sounds = []
    # The loop: its end where it is most like its start (within 10 ms of
    # ten turns), crossfaded into it at equal power, and brought to the
    # level the whirr has after a start.
    n = int(LOOP_FADE * RATE)
    first = int(LOOP[0] * RATE)
    head = x[first:first + n]
    best, best_end = -2.0, int(LOOP[1] * RATE)
    for end in range(int((LOOP[1] - 0.01) * RATE), int((LOOP[1] + 0.01) * RATE)):
        tail = x[end:end + n]
        c = float(np.dot(head, tail) / (np.linalg.norm(head) * np.linalg.norm(tail) + 1e-9))
        if c > best:
            best, best_end = c, end
    loop = x[first:best_end].copy()
    rise, fall = equal_power(n)
    loop[:n] = loop[:n] * rise + x[best_end:best_end + n] * fall
    loop *= rms(cut(x, *START_STEADY)) / rms(loop)
    print(f'loop: {len(loop) / RATE:.4f} s, seam correlation {best:.2f}, rms {rms(loop):.0f}')
    sounds.append((0, 0, loop))
    sounds.append((1, 0, fade(cut(x, *START), into=0.002, out=0.05, power=True)))
    sounds.append((2, 0, fade(cut(x, *STOP), into=0.03, out=0.06, power=True)))
    for variant, onset in enumerate(STEPS):
        sounds.append((3, variant, fade(cut(x, onset - 0.003, onset + STEP_LENGTH), into=0.001, out=0.025)))
    sounds.append((4, 0, fade(cut(x, *SEEK_IN), into=0.002, out=0.02)))
    sounds.append((5, 0, fade(cut(x, *SEEK_OUT), into=0.002, out=0.02)))

    with open(sys.argv[2], 'wb') as out:
        for kind, variant, s in sounds:
            pcm = np.clip(np.round(s), -32768, 32767).astype('<i2')
            out.write(struct.pack('<BBHI', kind, variant, 0, len(pcm)))
            out.write(pcm.tobytes())
    for kind, variant, s in sounds:
        print(f'kind {kind} variant {variant}: {len(s) / RATE * 1000:6.1f} ms, peak {np.abs(s).max():6.0f}')

    if len(sys.argv) > 3:
        # To listen: each sound, a quarter of a second of silence between.
        gap = np.zeros(RATE // 4)
        parts = []
        for _, _, s in sounds:
            parts += [s, gap]
        parts += [np.tile(loop, 3), gap]
        pcm = np.clip(np.round(np.concatenate(parts)), -32768, 32767).astype('<i2')
        with wave.open(sys.argv[3], 'wb') as listen:
            listen.setnchannels(1)
            listen.setsampwidth(2)
            listen.setframerate(RATE)
            listen.writeframes(pcm.tobytes())


if __name__ == '__main__':
    main()

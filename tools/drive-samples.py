#!/usr/bin/env python3
"""Cuts the sounds of a CPC 6128's disc drive out of a recording, for
src/app/resources/drive.raw.

    drive-samples.py recording.wav drive.raw [listen.wav]

The recording is the user's own, of their CPC 6128's 3" drive (EME), 92
seconds, mono, 44.1 kHz: the motor started and stopped twice, catalogues
and files read, with the head's seeks and steps between. The times below
are seconds into it, found on its envelope and spectrogram:

- the motor running: an even whirr, its lines at 684, 1260, 1373, 1410,
  1486 Hz and up, turning five times a second;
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
LOOP = (4.45, 5.65)          # six turns of the disc, nothing else heard
LOOP_FADE = 0.05             # crossfaded over its end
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


def cut(x, a, b):
    return x[int(round(a * RATE)):int(round(b * RATE))].copy()


def fade(s, into=0.0, out=0.0):
    n_in, n_out = int(into * RATE), int(out * RATE)
    if n_in:
        s[:n_in] *= np.linspace(0.0, 1.0, n_in)
    if n_out:
        s[-n_out:] *= np.linspace(1.0, 0.0, n_out)
    return s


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
    # The loop: its end crossfaded into its start.
    body = cut(x, LOOP[0], LOOP[1] + LOOP_FADE)
    n = int(LOOP_FADE * RATE)
    loop = body[:-n].copy()
    ramp = np.linspace(0.0, 1.0, n)
    loop[:n] = loop[:n] * ramp + body[-n:] * (1 - ramp)
    sounds.append((0, 0, loop))
    sounds.append((1, 0, fade(cut(x, *START), into=0.002, out=0.05)))
    sounds.append((2, 0, fade(cut(x, *STOP), into=0.03, out=0.06)))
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

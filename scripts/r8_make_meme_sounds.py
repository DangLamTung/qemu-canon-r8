#!/usr/bin/env python3
"""Generate the ML/SOUNDS preset pack for the R8 audiose module.

Every clip is written as 24000 Hz, 1 channel, 16-bit PCM — the exact format the
Canon EOS R8 (1.5.0) AudioSE engine expects (see analysis/R8_AUDIO_SE_MAP.md).

Usage:
    python3 scripts/r8_make_meme_sounds.py [outdir]
"""

import math
import os
import sys
import wave

import numpy as np

RATE = 24000
DBFS = 10 ** (-1.0 / 20.0)          # -1 dBFS peak
FADE = 0.005                        # 5 ms anti-click fade


def envelope(n, attack=0.004, decay=None, shape=2.0):
    """Simple attack + exponential decay envelope, values in 0..1."""
    t = np.arange(n) / RATE
    a = min(int(attack * RATE) or 1, n)
    env = np.ones(n)
    env[:a] = np.linspace(0.0, 1.0, a)
    if decay:
        env *= np.exp(-t / decay)
    if shape != 1.0:
        env *= np.abs(np.sin(np.pi * np.clip(t / max(t[-1], 1e-6), 0, 1))) ** (shape - 1.0)
    return env


def sweep(f0, f1, n, curve=1.0):
    """Frequency sweep, integrated to keep the phase continuous."""
    t = np.linspace(0.0, 1.0, n)
    f = f0 + (f1 - f0) * (t ** curve)
    phase = 2 * np.pi * np.cumsum(f) / RATE
    return np.sin(phase)


def square(freq, n, duty=0.5):
    t = np.arange(n) / RATE
    return np.where((t * freq) % 1.0 < duty, 1.0, -1.0)


def saw(freq, n):
    t = np.arange(n) / RATE
    return 2.0 * ((t * freq) % 1.0) - 1.0


def bandpass(x, f0, q=6.0):
    """Cheap one-pole resonator pair (no scipy needed)."""
    w = 2 * math.pi * f0 / RATE
    r = 1.0 - w / (2 * q)
    a1 = 2 * r * math.cos(w)
    a2 = -r * r
    y = np.zeros_like(x)
    y1 = y2 = 0.0
    for i, v in enumerate(x):
        y0 = v + a1 * y1 + a2 * y2
        y[i] = y0
        y2, y1 = y1, y0
    return y


def pulse_click(n, freq=1600.0, decay=0.008):
    t = np.arange(n) / RATE
    return np.sin(2 * np.pi * freq * t) * np.exp(-t / decay)


def finish(x, ms=None):
    """Normalise, fade in/out and return float samples inside [-1, 1]."""
    x = np.asarray(x, dtype=np.float64)
    if ms is not None:
        want = int(ms * RATE / 1000)
        if len(x) < want:
            x = np.pad(x, (0, want - len(x)))
        x = x[:want]
    peak = np.max(np.abs(x)) or 1.0
    x = x / peak * DBFS
    f = min(int(FADE * RATE), len(x) // 2)
    if f > 0:
        x[:f] *= np.linspace(0.0, 1.0, f)
        x[-f:] *= np.linspace(1.0, 0.0, f)
    return x


# ---------------------------------------------------------------- sounds ---

def vine_boom():
    """Meme 'Vine boom': sub drop + harmonics so a tiny speaker still thumps."""
    n = int(0.70 * RATE)
    body = sweep(110, 45, n, curve=0.6) * envelope(n, 0.003, 0.30)
    harm = sweep(220, 90, n, curve=0.6) * envelope(n, 0.003, 0.18) * 0.35
    top = sweep(330, 135, n, curve=0.6) * envelope(n, 0.003, 0.12) * 0.18
    punch = pulse_click(n, 90, 0.05) * 0.8
    return finish(body + harm + top + punch, 700)


def coin():
    """8-bit arcade coin: B5 then E6."""
    a = int(0.085 * RATE)
    b = int(0.36 * RATE)
    x = np.concatenate([
        square(987.77, a) * envelope(a, 0.002, 0.20),
        square(1318.51, b) * envelope(b, 0.002, 0.14),
    ])
    return finish(x, 450)


def bonk():
    """Cartoon bonk: fast pitch bend with a woody resonance."""
    n = int(0.28 * RATE)
    t = np.arange(n) / n
    freq = np.interp(t, [0.0, 0.25, 0.55, 1.0], [280.0, 720.0, 260.0, 190.0])
    phase = 2 * np.pi * np.cumsum(freq) / RATE
    body = np.sin(phase) * envelope(n, 0.002, 0.09)
    wood = bandpass(body, 640.0, 9.0) * 0.6
    return finish(body + wood, 280)


def quack():
    """Rubber duck quack: saw through nasal formants."""
    n = int(0.32 * RATE)
    body = saw(260, n) * envelope(n, 0.004, 0.10)
    t = np.arange(n) / RATE
    body *= np.where(t < 0.18, 1.0, np.linspace(1.0, 0.55, n))
    f1 = bandpass(body, 900.0, 8.0)
    f2 = bandpass(body, 2100.0, 10.0)
    return finish(f1 * 1.0 + f2 * 0.5 + body * 0.25, 320)


def windows_chime():
    """Retro PC ding: warm triad with bell decay."""
    n = int(0.55 * RATE)
    out = np.zeros(n)
    for f, g, d in ((329.63, 1.0, 0.20), (493.88, 0.8, 0.17), (659.25, 0.6, 0.14)):
        out += np.sin(2 * np.pi * f * np.arange(n) / RATE) * g * np.exp(
            -np.arange(n) / RATE / d)
    out += bandpass(out, 1800.0, 12.0) * 0.25
    return finish(out, 550)


def leica_shutter():
    """Crisp mechanical film shutter: two metallic clicks + cloth latch."""
    n = int(0.14 * RATE)
    out = np.zeros(n)
    c1 = int(0.012 * RATE)
    gap = int(0.035 * RATE)
    c2 = int(0.010 * RATE)
    out[:c1] += pulse_click(c1, 2600, 0.004) * 1.0
    out[gap:gap + c2] += pulse_click(c2, 1900, 0.003) * 0.7
    tail = n - gap - c2
    if tail > 0:
        out[gap + c2:] += bandpass(
            np.random.default_rng(7).normal(0, 1, tail), 900.0, 4.0) * 0.10 * np.exp(
            -np.arange(tail) / RATE / 0.02)
    return finish(out, 140)


def meow():
    """Cute cat 'Meow~': rising-falling glottal pitch + nasal cat formants."""
    n = int(0.52 * RATE)
    t = np.linspace(0.0, 1.0, n)
    # Cat vocal pitch contour: 480 Hz -> 790 Hz -> 430 Hz with gentle vibrato
    f = np.interp(t, [0.0, 0.22, 0.55, 1.0], [480.0, 790.0, 680.0, 420.0])
    f += 14.0 * np.sin(2 * np.pi * 6.5 * t)
    phase = 2 * np.pi * np.cumsum(f) / RATE
    # Rich harmonic source (saw-like) for vocal formants
    src = (np.sin(phase) + 0.55 * np.sin(2 * phase) + 0.30 * np.sin(3 * phase)
           + 0.16 * np.sin(4 * phase))
    env = np.interp(t, [0.0, 0.08, 0.30, 0.78, 1.0], [0.0, 1.0, 0.92, 0.55, 0.0])
    src *= env
    # Cat mouth opens "ee-aa-oo": blend nasal formants
    f1 = bandpass(src, 1250.0, 6.5) * 1.1
    f2 = bandpass(src, 2350.0, 8.0) * 0.65
    return finish(f1 + f2 + src * 0.35, 520)


def kitten_mew():
    """Short snappy kitten 'Mew!': bright fast chirp great for rapid shooting."""
    n = int(0.24 * RATE)
    t = np.linspace(0.0, 1.0, n)
    f = np.interp(t, [0.0, 0.30, 1.0], [720.0, 1180.0, 780.0])
    phase = 2 * np.pi * np.cumsum(f) / RATE
    src = np.sin(phase) + 0.50 * np.sin(2 * phase) + 0.22 * np.sin(3 * phase)
    env = np.interp(t, [0.0, 0.06, 0.45, 1.0], [0.0, 1.0, 0.75, 0.0])
    src *= env
    f1 = bandpass(src, 1750.0, 6.0)
    f2 = bandpass(src, 3100.0, 8.0) * 0.5
    return finish(f1 + f2 + src * 0.4, 240)


def airhorn():
    """MLG Airhorn: detuned brass horn stack with punchy attack."""
    n = int(0.55 * RATE)
    t = np.arange(n) / RATE
    env = np.interp(t, [0.0, 0.015, 0.42, 0.55], [0.0, 1.0, 0.88, 0.0])
    x = np.zeros(n)
    for freq, amp in ((480.0, 1.0), (506.0, 0.9), (720.0, 0.65), (960.0, 0.45)):
        # Clip sine slightly for brassy horn harmonics
        w = np.tanh(2.2 * np.sin(2 * np.pi * freq * t))
        x += w * amp
    return finish(x * env, 550)


def laser_pew():
    """Sci-Fi Laser 'Pew!': fast exponential frequency drop."""
    n = int(0.26 * RATE)
    t = np.linspace(0.0, 1.0, n)
    f = 2400.0 * np.exp(-3.2 * t) + 180.0
    phase = 2 * np.pi * np.cumsum(f) / RATE
    x = np.tanh(1.8 * np.sin(phase)) * envelope(n, 0.002, 0.09)
    return finish(x, 260)


def cat_uia():
    """Spinning Cat 'U-I-I-A-I-O' (OIIA / UIA) meme — 500 ms (fits 24 KB DMA!)."""
    # Syllables: (duration_s, pitch_hz, formant1_hz, formant2_hz)
    # "U - I - I - A - I - O" rapid meme rhythm
    syllables = [
        (0.085, 360.0,  420.0,  950.0),   # U
        (0.075, 490.0,  340.0, 2350.0),   # I
        (0.075, 530.0,  340.0, 2400.0),   # I
        (0.095, 440.0,  820.0, 1450.0),   # A
        (0.075, 520.0,  350.0, 2380.0),   # I
        (0.095, 390.0,  520.0, 1050.0),   # O
    ]
    parts = []
    for dur, pitch, f1_hz, f2_hz in syllables:
        n = int(dur * RATE)
        t = np.linspace(0.0, 1.0, n, endpoint=False)
        # Slight upward-downward cat pitch inflection per syllable
        f = pitch * (1.0 + 0.06 * np.sin(np.pi * t))
        ph = 2 * np.pi * np.cumsum(f) / RATE
        # Sawtooth-ish glottal pulse for crisp speech/cat formants
        src = (np.sin(ph) + 0.65 * np.sin(2 * ph) + 0.45 * np.sin(3 * ph)
               + 0.30 * np.sin(4 * ph) + 0.18 * np.sin(5 * ph))
        env = np.interp(t, [0.0, 0.08, 0.72, 1.0], [0.0, 1.0, 0.85, 0.05])
        src *= env
        v = bandpass(src, f1_hz, 5.5) * 1.15 + bandpass(src, f2_hz, 7.0) * 0.85 + src * 0.18
        parts.append(v)
    return finish(np.concatenate(parts), 500)


# ---------------------------------------------------------------- output ---

SOUNDS = {
    "VINEBOOM.WAV": vine_boom,
    "COIN.WAV": coin,
    "BONK.WAV": bonk,
    "QUACK.WAV": quack,
    "WINDOWS.WAV": windows_chime,
    "LEICA_M.WAV": leica_shutter,
    "MEOW.WAV": meow,
    "MEW.WAV": kitten_mew,
    "UIA.WAV": cat_uia,
    "AIRHORN.WAV": airhorn,
    "PEW.WAV": laser_pew,
}


def write_wav(path, samples):
    pcm = np.clip(samples * 32767.0, -32768, 32767).astype("<i2")
    with wave.open(path, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(pcm.tobytes())
    return len(pcm.tobytes())


def verify(path):
    with wave.open(path) as w:
        ok = (w.getnchannels() == 1 and w.getsampwidth() == 2
              and w.getframerate() == RATE and 0 < w.getnframes() <= RATE * 2)
        return ok, w.getnframes(), w.getframerate()


def main():
    outdir = sys.argv[1] if len(sys.argv) > 1 else "sd_card/ML/SOUNDS"
    os.makedirs(outdir, exist_ok=True)
    print(f"output: {outdir}")
    for name, fn in SOUNDS.items():
        path = os.path.join(outdir, name)
        size = write_wav(path, fn())
        ok, frames, rate = verify(path)
        ms = frames / rate * 1000
        print(f"  {name:14s} {size:6d} B  {ms:6.2f} ms  "
              f"{'OK' if ok else 'BAD FORMAT'}")
        if not ok:
            return 1
    print("all clips are 24000 Hz / 1ch / 16-bit PCM")
    return 0


if __name__ == "__main__":
    sys.exit(main())

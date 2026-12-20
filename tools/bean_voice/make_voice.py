#!/usr/bin/env python3
"""Bean's reply into the firmware: python3 make_voice.py VOICE.wav [christmas]

Writes main/bean_voice.c (or with `christmas`, main/bean_voice_christmas.c, the
one main/christmas.h picks while BEAN_CHRISTMAS is on): the clip as 16 kHz mono 16-bit PCM (silence trimmed,
peak at -1 dBFS, a soft limiter for the small speaker), and for every 20 ms of
it the level, low and high (0..255) that drive the membrane while Bean speaks,
worked out the way main/mic.c hears the room. Needs ffmpeg.
"""
import array, math, os, subprocess, sys

RATE = 16000
FRAME = RATE // 50
HERE = os.path.dirname(os.path.abspath(__file__))
XMAS = sys.argv[2:] == ["christmas"]
OUT = os.path.join(HERE, "..", "..", "main", "bean_voice_christmas.c" if XMAS else "bean_voice.c")

raw = subprocess.run(
    ["ffmpeg", "-nostdin", "-loglevel", "error", "-i", sys.argv[1], "-ac", "1", "-ar", str(RATE),
     "-af", "highpass=f=90", "-f", "s16le", "-"],
    check=True, capture_output=True).stdout
x = [s / 32768.0 for s in array.array("h", raw)]

# Trim to the speech, with 40 ms either side, and fade the ends.
thr = 0.02 * max(abs(s) for s in x)
first = next(i for i, s in enumerate(x) if abs(s) > thr)
last = len(x) - next(i for i, s in enumerate(reversed(x)) if abs(s) > thr)
x = x[max(0, first - RATE // 25):min(len(x), last + RATE // 25)]
fade = RATE // 100
for i in range(fade):
    x[i] *= i / fade
    x[-1 - i] *= i / fade

# Louder for a 1 W speaker: 6 dB up into a soft limiter, then the peak to -1 dBFS.
peak = max(abs(s) for s in x)
x = [math.tanh(2.0 * s / peak) for s in x]
peak = max(abs(s) for s in x)
x = [s * 0.89 / peak for s in x]
pcm = [max(-32767, min(32767, int(round(s * 32767)))) for s in x]

# The bands as main/mic.c filters them: DC out at 80 Hz, low below 500 Hz.
a_hp = math.exp(-2 * math.pi * 80 / RATE)
a_lp = 1 - math.exp(-2 * math.pi * 500 / RATE)
hp = lp = prev = 0.0
frames = []
for f in range(0, len(pcm) - FRAME + 1, FRAME):
    e = [0.0, 0.0, 0.0]
    for s in pcm[f:f + FRAME]:
        hp = a_hp * (hp + s - prev)
        prev = s
        lp += (hp - lp) * a_lp
        h = hp - lp
        e[0] += hp * hp
        e[1] += lp * lp
        e[2] += h * h
    frames.append([20 * math.log10(math.sqrt(v / FRAME) / 32768 + 1e-9) for v in e])

# Each band 0..1 over the 30 dB below its loudest, with mic.c's fast-up, slow-down envelope.
env = []
tops = [max(fr[b] for fr in frames) for b in range(3)]
gain = [1.0, 1.0, 0.85]
state = [0.0, 0.0, 0.0]
for fr in frames:
    row = []
    for b in range(3):
        v = min(max((fr[b] - (tops[b] - 30)) / 26, 0.0), 1.0) * gain[b]
        state[b] += (v - state[b]) * (0.49 if v > state[b] else 0.064)
        row.append(int(round(state[b] * 255)))
    env.append(row)

with open(OUT, "w") as o:
    o.write("/* Bean's reply, made by tools/bean_voice/make_voice.py from %s. Do not edit. */\n"
            % os.path.basename(sys.argv[1]))
    o.write('#include "bean_voice.h"\n\n')
    # Both clips are built; the flag keeps exactly one of them in the firmware.
    o.write("#if %sBEAN_CHRISTMAS\n\n" % ("" if XMAS else "!"))
    o.write("const int bean_voice_len = %d;\n" % len(pcm))
    o.write("const int bean_voice_frames = %d;\n\n" % len(env))
    o.write("const int16_t bean_voice_pcm[%d] = {\n" % len(pcm))
    for i in range(0, len(pcm), 16):
        o.write("    " + ", ".join(str(v) for v in pcm[i:i + 16]) + ",\n")
    o.write("};\n\nconst uint8_t bean_voice_env[%d][3] = {\n" % len(env))
    for i in range(0, len(env), 6):
        o.write("    " + " ".join("{%d, %d, %d}," % tuple(r) for r in env[i:i + 6]) + "\n")
    o.write("};\n\n#endif\n")
print("%s: %.2f s, %d KB of flash" % (os.path.normpath(OUT), len(pcm) / RATE, (2 * len(pcm) + 3 * len(env)) // 1024))

"""Make a voice clip loud and even enough for the clock's 8-bit sound.

8-bit audio has only 256 levels. Phone recordings average around 5% of full
scale (lots of headroom for loud consonants), so a voice converted as-is uses a
handful of levels and sounds gritty and crackly. This works on the 16-bit
version, before the drop to 8 bits:

  1. high-pass at ~120 Hz: the small speakers can't play it, and it eats level
  2. normalize, then compress: loud and quiet words end up closer together
     (normalizing first makes a quiet recording compress as much as a loud one)
  3. normalize again: the loudest moment just under full scale
  4. gate: the gaps between words go quiet instead of hissing

  python3 tools/level-clip.py in-16bit.wav out-8bit.wav [volume]

volume (0 to 1, default 1) bakes a volume into the clip. Lowering the volume on
the clock rounds every 8-bit sample a second time, which costs another bit of
quality; a clip made at 0.58 and played at 100% sounds like 58% without that.

Standard library only (convert-clip.sh calls it). Input: mono 16-bit WAV.
"""

import array
import math
import sys
import wave

THRESHOLD = 0.12   # compress above this envelope level (of full scale, after step 2's normalize)
RATIO = 5.0
ATTACK_MS, RELEASE_MS = 5, 120
PEAK = 0.95
GATE = 0.02        # after leveling: below this, fade toward silence


def main(src: str, dst: str, volume: float = 1.0) -> None:
    with wave.open(src) as w:
        if w.getnchannels() != 1 or w.getsampwidth() != 2:
            sys.exit(f"{src}: need mono 16-bit (convert-clip.sh makes it)")
        rate = w.getframerate()
        pcm = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        pcm.byteswap()
    x = [s / 32768.0 for s in pcm]

    # 1. One-pole high-pass.
    rc = 1.0 / (2 * math.pi * 120)
    a = rc / (rc + 1.0 / rate)
    prev_in = prev_out = 0.0
    for i, s in enumerate(x):
        prev_out = a * (prev_out + s - prev_in)
        prev_in = s
        x[i] = prev_out

    # 2. Normalize, then a compressor driven by a peak envelope (fast attack,
    # slow release).
    first = max(abs(s) for s in x) or 1.0
    x = [s / first for s in x]
    att = math.exp(-1.0 / (rate * ATTACK_MS / 1000))
    rel = math.exp(-1.0 / (rate * RELEASE_MS / 1000))
    env = 0.0
    envs = []
    for i, s in enumerate(x):
        level = abs(s)
        env = (att if level > env else rel) * env + (1 - (att if level > env else rel)) * level
        envs.append(env)
        if env > THRESHOLD:
            x[i] = s * (THRESHOLD + (env - THRESHOLD) / RATIO) / env

    # 3. Normalize.
    peak = max(abs(s) for s in x) or 1.0
    gain = PEAK * volume / peak
    x = [s * gain for s in x]

    # 4. Gate on the leveled envelope, with a soft knee so words don't click.
    out = bytearray(len(x))
    for i, s in enumerate(x):
        e = envs[i] * gain
        g = 1.0 if e >= GATE * volume else (e / (GATE * volume)) ** 2
        out[i] = max(0, min(255, round(s * g * 127 + 128)))

    with wave.open(dst, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(1)
        w.setframerate(rate)
        w.writeframes(bytes(out))
    rms = math.sqrt(sum((b - 128) ** 2 for b in out) / len(out))
    print(f"{dst}: peak {max(abs(b - 128) for b in out)}/127, average {rms:.0f}/127")


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2], float(sys.argv[3]) if len(sys.argv) > 3 else 1.0)

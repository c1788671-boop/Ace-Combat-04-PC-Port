"""Cuts the files in runtime/sounds out of the recordings they come from.

    python tools/make_sounds.py RECORDINGS ORIGINALS OUT

RECORDINGS holds the source files as 48 kHz mono .s16 (see runtime/sounds/README.md for where they
come from), ORIGINALS the game's own waveforms as <wave name>.s16 at the rate the game plays
them.  Nothing of the game goes into the output: its waveforms only set how loud each new
sound is.  The files in runtime/sounds are finished; this is only needed to change them.  Needs numpy
and ffmpeg, which packs them four to one (MS ADPCM).
"""
import os
import subprocess
import sys

import numpy as np

RATE = 48000
SCALE = 0.25            # 1.0 in the game's terms is stored as 0.25, to leave room for peaks
SRC, ORG, OUT = sys.argv[1:4]
rng = np.random.default_rng(4)


def load(name, a=0.0, b=None):
    path = next(os.path.join(SRC, f) for f in sorted(os.listdir(SRC)) if f.startswith(name))
    x = np.fromfile(path, "<i2").astype(np.float64) / 32768
    return x[int(a * RATE):None if b is None else int(b * RATE)]


def shape(x, points):
    """Filter without delay.  points: (Hz, dB) along a line in log frequency."""
    n = len(x)
    pad = np.pad(x, (0, 4096))
    f = np.maximum(np.fft.rfftfreq(len(pad), 1 / RATE), 1.0)
    hz, db = zip(*points)
    gain = 10 ** (np.interp(np.log(f), np.log(hz), db) / 20)
    return np.fft.irfft(np.fft.rfft(pad) * gain, len(pad))[:n]


def balance(x, points, most=14.0, seconds=None):
    """Sets the balance between low and high.  points: (Hz, dB) of the wanted sound, an octave
    at a time; seconds: judged by the beginning only.  Single notes and the fine structure stay."""
    part = x if seconds is None else x[:int(seconds * RATE)]
    f = np.fft.rfftfreq(len(part), 1 / RATE)
    p = np.abs(np.fft.rfft(part)) ** 2
    hz, want = np.array(points, float).T
    have = np.array([10 * np.log10(p[(f >= h / 1.41) & (f < h * 1.41)].sum() + 1e-12) for h in hz])
    move = want - have
    middle = np.average(move, weights=10 ** (want / 10))    # what counts most is moved least
    return shape(x, list(zip(hz, np.clip(move - middle, -most * 1.5, most))))


def punch(x, db, seconds=0.07):
    """The first moment stands out from what follows."""
    return x * 10 ** (db / 20 * np.exp(-np.arange(len(x)) / RATE / seconds))


def low(x, hz):
    return shape(x, [(hz * 0.8, 0), (hz * 1.7, -24), (hz * 4, -70)])


def high(x, hz):
    return shape(x, [(hz * 0.3, -60), (hz * 0.6, -24), (hz * 1.2, 0)])


def loud(x, best=False):
    """Loudness as the ear weighs it, roughly; best: of the loudest 0.4 s."""
    y = shape(x, [(20, -30), (60, -6), (120, 0), (1200, 0), (2500, 4), (12000, 4)]) ** 2
    if best and len(y) > 19200:
        c = np.concatenate([[0], np.cumsum(y)])
        return np.sqrt(((c[19200:] - c[:-19200]) / 19200).max())
    return np.sqrt(y.mean())


def norm(x):
    return x / loud(x)


def original(name, best=False):
    return loud(np.fromfile(os.path.join(ORG, name + ".s16"), "<i2") / 32768, best)


def speed(x, by):
    return np.interp(np.arange(0, len(x) - 1, by), np.arange(len(x)), x)


def steady(x, part=0.7, seconds=0.6):
    """Evens out slow swells, which would be heard each time a loop comes round."""
    n = int(seconds * RATE)
    c = np.concatenate([[0], np.cumsum(np.pad(x ** 2, n // 2, mode="reflect"))])
    e = np.sqrt((c[n:] - c[:-n]) / n)[:len(x)]
    return x * (np.sqrt((x ** 2).mean()) / np.maximum(e, 1e-6)) ** part


def even(x):
    """The same for each half octave from 700 Hz on by itself: on old tapes the treble of steady rain comes and goes."""
    where, whole, out = 2 * np.log2(np.maximum(np.fft.rfftfreq(len(x), 1 / RATE), 1) / 500), np.fft.rfft(x), 0.0
    for k in range(11):
        share = np.clip(1 - abs(np.clip(where, 0, 10) - k), 0, 1)
        band = np.fft.irfft(whole * share, len(x))
        out = out + (steady(band, 1.0, 0.1) if k else band)
    return out


def loop(x, seconds, fade=1.5):
    n, f = int(seconds * RATE), int(fade * RATE)
    if len(x) < n + f:
        raise SystemExit(f"loop needs {seconds + fade} s, has {len(x) / RATE:.1f}")
    y = x[:n].copy()
    t = np.sin(np.linspace(0, np.pi / 2, f))
    y[:f] = y[:f] * t + x[n:n + f] * t[::-1]
    return y


def onset(name, near, before=0.004):
    """Seconds where the loud part begins, looked for around `near`."""
    first = max(near - 0.8, 0.0)
    x = high(load(name, first, near + 0.8), 150)
    e = np.sqrt(np.convolve(x ** 2, np.ones(96) / 96, "same"))
    k = np.argmax(e > 0.30 * e.max())
    return max(first + k / RATE - before, 0.0)


def take(name, near, seconds, fade=0.8, before=0.004):
    a = onset(name, near, before)
    x = load(name, a, a + seconds)
    n = min(int(fade * RATE), len(x))
    x[-n:] *= np.cos(np.linspace(0, np.pi / 2, n)) ** 2
    x[:96] *= np.linspace(0, 1, 96)
    return x


def mix(*parts):
    """parts: (sound, gain, seconds in)"""
    y = np.zeros(max(len(x) + int(t * RATE) for x, g, t in parts))
    for x, g, t in parts:
        y[int(t * RATE):int(t * RATE) + len(x)] += x * g
    return y


def wide(x, other, share=0.5, begin=0.05):
    """Two channels: the blow in the middle, the tail spread with another take's tail."""
    o = np.zeros(len(x))
    k = min(len(o), len(other))
    o[:k] = high(other, 180)[:k]
    o *= loud(x) / max(loud(o), 1e-9) * share
    t = np.clip(np.arange(len(x)) / RATE / begin - 1, 0, 1)
    return np.stack([x + o * t, x - o * t], 1)


def press(x, drive):
    """Rounds off peaks, the way a loud bang does in a microphone."""
    p = np.abs(x).max() / drive
    return np.tanh(x / p) * p


def save(name, x, level):
    y = x if x.ndim == 2 else x[:, None]
    y = y * level / loud(y.mean(1), "loop" not in name) * SCALE
    peak = np.abs(y).max()
    if peak > 0.98:
        print(f"  {name}: peak {peak:.2f} rounded off")
        y = np.tanh(y / 0.98) * 0.98
    d = np.round(y * 32767 + (rng.random(y.shape) - 0.5)).clip(-32768, 32767).astype("<i2")
    subprocess.run(["ffmpeg", "-v", "error", "-y", "-f", "s16le", "-ar", str(RATE), "-ac", str(y.shape[1]),
                    "-i", "-", "-c:a", "adpcm_ms", "-bitexact", os.path.join(OUT, name + ".wav")],
                   input=d.tobytes(), check=True)
    print(f"{name:16s} {len(y) / RATE:5.1f} s  peak {peak / SCALE:5.2f}  level {level:.3f}")


def hum(x):             # mains hum and rumble of the old tapes
    return high(x, 85)


# How loud each octave is, as measured in recordings of a modern flight game without music: an engine is a
# dark, even bed; what a weapon does is mostly below 125 Hz, with a sharp beginning.
POWER = [(42, -9), (85, 0), (170, 0), (350, -7), (700, -7), (1400, -10), (2800, -18), (5600, -26), (11000, -34)]
COAST = [(42, -8), (85, 0), (170, -1.5), (350, -3), (700, -1.5), (1400, -3.5), (2800, -10), (5600, -19), (11000, -29)]
FULL = [(42, -17), (85, 0), (170, -1.5), (350, -7), (700, -8), (1400, -8), (2800, -13.5), (5600, -22), (11000, -37)]
SEAT = [(42, 0), (85, 0), (170, -3), (350, -8), (700, -9), (1400, -12), (2800, -15), (5600, -22), (11000, -30)]
BANG = [(42, -1), (85, 0), (170, -6), (350, -12), (700, -13), (1400, -13), (2800, -16), (5600, -21), (11000, -32)]
AWAY = [(42, 0), (85, -6), (170, -12), (350, -11), (700, -10), (1400, -12), (2800, -12), (5600, -14), (11000, -19)]
PASS = [(42, -2), (85, -4), (170, -3), (350, -7), (700, -8), (1400, -11), (2800, -13), (5600, -16), (11000, -22)]
LAND = [(42, -10), (85, 0), (170, -6), (350, -17), (700, -18), (1400, -16), (2800, -20), (5600, -26), (11000, -34)]
LEAVE = [(42, -3), (85, 0), (170, -3), (350, -5), (700, -6), (1400, -3.5), (2800, -4), (5600, -8), (11000, -11)]
LIGHTS = [(42, -1.5), (85, 0), (170, -9), (350, -10), (700, -10), (1400, -9.5), (2800, -9.5), (5600, -10), (11000, -17)]
RACK = [(42, -1.5), (85, 0), (170, -2), (350, -2), (700, 0), (1400, -3), (2800, -10.5), (5600, -13), (11000, -24)]
GUN = [(42, -5), (85, 0), (170, -9), (350, -12), (700, -12), (1400, -15), (2800, -18), (5600, -15), (11000, -17)]
RUSH = [(42, -7), (85, 0), (170, 1), (350, -1), (700, -1), (1400, -4), (2800, -6), (5600, -15), (11000, -27)]
PATTER = [(62, -16), (125, -5), (250, -3), (500, -3), (1000, 0), (2000, -6), (4000, -21), (8000, -30), (16000, -45)]
SHOWER = [(62, -16), (125, -4), (250, -1), (500, -1), (1000, 0), (2000, 0), (4000, -1), (8000, -3), (16000, -9)]

# ---- engines, as loops -----------------------------------------------------------------------
deep = low(high(load("AERORckt_Titan", 6, 40), 28), 95)             # real ground rumble

whine = steady(load("G08-26", 5, 66))
save("loop-idle", loop(balance(whine, COAST, 9), 12),
     original("B8004F78"))

body = steady(load("G10-08", 14, 98))
save("loop-body", loop(balance(body, COAST), 14), original("894C83B2"))

air = high(steady(load("G10-08", 40, 98)), 3500)                   # the tapes of the roar are dull above 5 kHz
roar = steady(hum(load("G08-23", 8, 48)))
n = int(20 * RATE)
save("loop-roar", loop(balance(mix((norm(roar)[:n], 1, 0), (norm(air)[:n], 0.28, 0), (norm(deep)[:n], 0.35, 0)), FULL), 14), original("797B4B54") * 1.1)

burn = steady(speed(hum(load("G08-20", 10, 70)), 0.80))
crackle = steady(load("AERORckt_Multiple", 3, 33), 0.4)
save("loop-burner", loop(balance(mix((norm(burn)[:n], 1, 0), (norm(high(crackle, 140))[:n], 0.75, 0),
                                     (norm(air)[-n:], 0.35, 0), (norm(deep)[-n:], 0.5, 0)), FULL), 14),
     original("1B757851") * 1.2)

save("loop-seat", loop(balance(mix((norm(steady(load("G10-05", 5, 34))), 1, 0), (norm(np.tile(deep, 2)[:29 * RATE]), 0.4, 0)), SEAT), 10),
     original("A9BC7321"))

near = steady(hum(load("G08-22", 3, 31)))
save("loop-near", loop(balance(near, POWER, 10), 12), original("D0BD2F60"))
save("loop-whine", loop(balance(steady(load("G10-04", 12, 57)), POWER, 6), 12), original("2114EB11"))
save("loop-far", loop(shape(steady(hum(load("G08-20", 12, 70))), [(500, 0), (2000, -5), (8000, -14)]), 12),
     original("E0F6781C"))
save("loop-distant", loop(shape(load("R02-46", 8, 27), [(700, 0), (3000, -6), (9000, -16)]), 16, 2.5),
     original("A143F7D8"))
prop = steady(hum(load("G07-06", 66, 160)))
save("loop-prop", loop(norm(shape(prop, [(500, 0), (4000, 5), (12000, 6)])), 12), original("E67D36DF"))
save("loop-prop-near", loop(norm(steady(hum(load("G07-17", 26, 78)))), 12), original("D60D9C59"))

# ---- the air, a cloud, rain, snow ----------------------------------------------------------------
save("loop-wind", loop(steady(hum(load("G10-06", 24, 78))), 12), 0.037)
save("loop-cloud", loop(shape(steady(hum(load("G56-18", 8, 74)), 0.4), [(300, 0), (2500, -4), (9000, -10)]), 14), 0.036)
save("loop-rain", loop(high(load("R23-33", 0.4, 11.5), 200), 9), 0.62)
# a cloud of snow does not patter: a storm rushes past, another stretch of it on the sides than in the middle
storm = load("G56-18", 8, 76)
middle, sides = (loop(balance(storm[t * RATE:(t + 13) * RATE], RUSH, 24), 10) for t in (18, 50))
sides *= 0.7 * loud(middle) / loud(sides)
save("loop-snow", np.stack([middle + sides, middle - sides], 1), 0.38)


def stand_out(x, part, wide=121):       # single drops from the rest; below zero: they sink into it
    short = np.convolve(x ** 2, np.hanning(wide) / np.hanning(wide).sum(), "same")
    long_ = np.convolve(short, np.ones(4801) / 4801, "same")
    return x * np.clip(np.sqrt(short / (long_ + 1e-18)), 0.05, 4.0) ** part


def drops(x):                   # they knock around 1 kHz, but neither boom below nor tick above
    deep = low(x, 800)
    middle = low(x - deep, 5000)
    return stand_out(deep, -0.3, 769) + stand_out(middle, 0.45) + stand_out(x - deep - middle, -0.6)


def rain(name, a, points, apart, single):       # left and right are two stretches of it
    middle, sides = (balance(steady(load(name, t, t + 12)), points, 26) for t in (a, a + 13))
    middle, sides = (loop(balance(drops(x), points) if single else even(x), 10) for x in (middle, sides))
    sides *= apart * loud(middle) / loud(sides)
    return np.stack([middle + sides, middle - sides], 1)


# rain below the clouds: a dull patter of single drops in the cockpit, a steady bright rush everywhere else
save("loop-patter", rain("R23-32", 3.5, PATTER, 0.8, True), 0.32)
save("loop-shower", rain("R30-25a", 0.3, SHOWER, 1.0, False), 0.32)

# ---- explosions: a crisp one on top of a deep one -------------------------------------------------
crisp = [("R30-06", 3.05, 4.2), ("R30-07", 4.2, 2.1), ("R30-06", 9.9, 4.2), ("R30-07", 19.6, 4.2),
         ("R30-06", 24.6, 4.2), ("R30-07", 12.6, 4.2)]
booms = [(5.3, 1.0), (13.4, 1.0), (13.4, 0.86), (28.4, 1.0), (5.3, 1.12), (39.4, 1.0)]     # start, speed
cuts = [norm(press(take(a, t, s, s * 0.55), 2.2)) for a, t, s in crisp]
deeps = [norm(low(speed(take("G43-14", t, 4.0, 2.5), v), 110)) for t, v in booms]
want = original("AA93399C", True)
for i, (a, b) in enumerate(zip(cuts, deeps)):
    x = punch(balance(mix((hum(a), 1, 0), (b, 0.7, 0)), BANG, seconds=0.6), 7)
    save(f"blast-{i + 1}", wide(x, cuts[(i + 3) % len(cuts)], 0.18), want * 1.2)
for i, t in enumerate((2.6, 14.9, 47.2)):
    x = punch(balance(take("G33-32", t, 7.0, 4.0), [(hz, db - (4 if hz > 1500 else 0)) for hz, db in BANG], seconds=0.8), 3)
    save(f"blast-far-{i + 1}", wide(x, take("G33-32", (24.7, 35.5, 60.5)[i], 7.0, 4.0), 0.35), want * 1.2)

# ---- a missile leaves: a knock, the motor, and the roar that draws away -----------------------------
pops = [take("R29-59", t, 0.7, 0.6) for t in (0.1, 1.8, 4.55)]
fizz = high(load("AERORckt_Multiple", 8, 12), 250)
fizz *= np.exp(-np.arange(len(fizz)) / RATE / 0.55)
for i, (name, t) in enumerate((("G08-13", 10.6), ("G09-16", 18.6), ("G08-13", 49.6))):
    away = hum(load(name, t, t + 4.5))           # from the loudest moment of a fast pass on
    away[:1440] *= np.linspace(0, 1, 1440)
    away[-120000:] *= np.linspace(1, 0, 120000) ** 2
    push = deeps[(0, 1, 3)[i]][:2 * RATE] * np.exp(-np.arange(2 * RATE) / RATE / 0.45)      # felt more than heard
    x = mix((norm(low(pops[i], 700)), 0.55, 0), (norm(fizz), 0.8, 0.02), (norm(away), 0.8, 0.03), (norm(push), 0.6, 0))
    x = punch(balance(x, LEAVE, seconds=0.6), 5, 0.12)
    save(f"launch-{i + 1}", wide(x, load(name, t + 0.4, t + 4.4) * np.linspace(1, 0, 4 * RATE), 0.3), original("215E516A", True) * 1.35)

# ---- a heavy missile: it is let go with two knocks, falls, and then its motor lights ---------------------
def clunks(times, seed, length):
    """Struck metal, a knock at each of `times`; made here, not recorded."""
    r = np.random.default_rng(seed)
    y = np.zeros(int(length * RATE))
    for k, at in enumerate(times):
        t = np.arange(int(0.16 * RATE)) / RATE
        x = sum(a * np.exp(-t / fade) * np.sin(2 * np.pi * hz * r.uniform(0.96, 1.04) * t + r.uniform(0, 6))
                for hz, a, fade in ((122, 1, 0.030), (215, 0.9, 0.028), (390, 0.7, 0.022), (660, 0.55, 0.018), (1050, 0.35, 0.013), (1720, 0.25, 0.010)))
        x += 1.6 * np.exp(-t / 0.004) * shape(r.standard_normal(len(t)), [(500, -18), (1600, 0), (6000, -2), (14000, -14)])
        x *= (1 - np.exp(-t / 0.0006)) * r.uniform(0.8, 1.0)
        i = int(at * RATE)
        y[i:i + len(x)] += x[:len(y) - i]
    return y


for i, (name, a) in enumerate((("AERORckt_Atlas", 6.0), ("AERORckt_V2", 5.0), ("AERORckt_Atlas", 14.0))):
    n = int(1.7 * RATE)
    t = np.arange(n) / RATE
    burn = high(load(name, a, a + 1.7), 60)[:n]
    burn = steady(burn) * np.exp(-t / 0.55)
    burn[:960] *= np.linspace(0, 1, 960)
    motor = punch(balance(mix((norm(burn), 1, 0), (norm(deeps[(1, 3, 0)[i]][:n] * np.exp(-t / 0.35)), 0.7, 0),
                        (norm(high(fizz, 1500)[:n]), 0.5, 0)), LIGHTS, seconds=0.6), 5, 0.12)      # those tapes are dull above 3 kHz
    motor[-24000:] *= np.linspace(1, 0, 24000) ** 2
    x = mix((norm(clunks((0, 0.05, 0.20), 60 + i, 0.5)), 0.35, 0), (norm(motor), 1, 0.36))
    save(f"special-{i + 1}", wide(x, np.roll(x, 2100), 0.25), 0.50)

# ---- a bomb leaves the rack: a heavy latch springs open, smaller parts follow, the wing shakes and air rushes in
def knock(name, near, seconds, fade):
    x = take(name, near, seconds, seconds * 0.7, 0.002)
    return norm(x * np.exp(-np.arange(len(x)) / RATE / fade))


for i, (small, at) in enumerate((("R08-55", 5.50), ("R16-35", 0.68), ("R16-35", 1.79))):
    r = np.random.default_rng(70 + i)
    n = int(0.72 * RATE)
    t = np.arange(n) / RATE
    rush = shape(r.standard_normal(n), [(150, -24), (500, 0), (1300, 0), (4000, -14), (10000, -30)]) * np.interp(t, [0, 0.10, 0.26, 0.72], [0, 0.5, 1, 0])
    shake = low(knock("R18-37", 1.92, 0.5, 0.25), 150) * np.interp(np.arange(int(0.5 * RATE)) / RATE, [0, 0.12, 0.25, 0.5], [0.2, 1, 0.9, 0])
    x = mix((speed(knock("DOORMetl", 13.40, 0.55, 0.16), (1.0, 1.06, 0.95)[i]), 1, 0), (knock(small, at, 0.18, 0.04), 0.7, 0.065 + 0.008 * i),
            (knock("R16-35", (1.25, 4.17, 1.25)[i], 0.18, 0.04), 0.45, 0.155 - 0.01 * i), (norm(shake), 0.8, 0.13), (norm(rush), 0.35, 0))[:n]
    x = balance(balance(x, RACK), RACK)
    x[-9600:] *= np.linspace(1, 0, 9600) ** 2
    save(f"drop-{i + 1}", wide(x, np.roll(x, 700), 0.2), 0.42)

# ---- it goes off: heavier and longer than an aircraft.  In the sea the water that is thrown up falls back for
# three seconds.  On land there is a crack, a tone that drops from above a kilohertz to 30 Hz within a tenth of a second
# and pushes (the pressure wave), and a quarter of a second later the earth and stones it throws up ----------
def dive(n, r):
    t = np.arange(n) / RATE
    hz = (28 + 1200 * np.exp(-t / 0.005) + 320 * np.exp(-t / 0.024)) * r.uniform(0.94, 1.07)
    swell = np.interp(t, [0, 0.01, 0.17, 0.25, 0.35, 0.55], [0.75, 1, 1, 0.45, 0.12, 0]) * (1 - np.exp(-t / 0.0012))
    return np.tanh(2.2 * np.sin(2 * np.pi * np.cumsum(hz) / RATE)) * swell


def grains(n, r, seconds, power=1.6):
    """Uneven, as when many small things fall: a new value every so many seconds."""
    step = int(seconds * RATE)
    return np.interp(np.arange(n) / step, np.arange(n // step + 2), np.abs(r.standard_normal(n // step + 2)) ** power)


def snap(n, r, at, fade, gain):
    x, i = np.zeros(n), int(at * RATE)
    t = np.arange(min(n - i, int(0.05 * RATE))) / RATE
    y = shape(r.standard_normal(len(t)) * np.exp(-t / fade) * (1 - np.exp(-t / 0.0001)), [(400, -20), (1500, -3), (3500, 0), (16000, 0)])
    x[i:i + len(t)] = gain * y / np.abs(y).max()
    return x


def reach(x, top):
    """A tape that ends at `top` Hz gets what lies above from the octave below, so that it moves with it."""
    f, p, t = np.fft.rfftfreq(len(x), 1 / RATE), np.fft.rfft(x), np.arange(len(x)) / RATE
    octave = np.fft.irfft(np.where((f >= top / 2) & (f < top), p, 0), len(x))
    y = np.fft.irfft(np.where(f < top, p, 0), len(x))
    for k in range(1, int(32000 / top)):
        z = np.fft.rfft(octave * 2 * np.cos(np.pi * top * k * t))
        y += np.fft.irfft(np.where((f >= top * (1 + k) / 2) & (f < top * (2 + k) / 2), z, 0), len(x))
    return y


def water(name, at, top):
    """3.7 s of a breaking wave, evened out so that it can be given its own course; its quick unrest stays."""
    return norm(balance(steady(reach(load(name, at, at + 3.8)[:int(3.7 * RATE)], top), 1.0), SPRAY, 24))


SPRAY = [(85, -4), (170, -2), (350, -3), (700, -2), (1400, 0), (2800, 0), (5600, -2), (11000, -7)]
heavy, splash, surf, waves, four, depth = (("G53-05", 7600), ("R27-12", 11000), ("G53-11", 8000), ("R23-21", 6000), ("R25-03", 9000), ("EXPLReal_Depth", 6000))
for i, (name, a, dense, ragged, side) in enumerate((
        ("EXPLReal_Heavy_explosion_with", 0.4, (heavy, 4.84), (splash, 66.56), (surf, 54.32)),
        ("EXPLReal_Large", 0.4, (waves, 19.04), (depth, 14.12), (four, 15.56)),
        ("EXPLReal_Single_heavy_explosions_1", 0.4, (surf, 10.32), (splash, 22.36), (heavy, 4.84)),
        ("EXPLReal_Single_heavy_explosions_2", 0.4, (four, 7.16), (depth, 32.24), (waves, 19.04)))):
    x = take(name, a, 3.7, 2.4)
    x = punch(balance(mix((hum(press(norm(x), 2.0)), 1, 0), (deeps[i][:len(x)], 0.8, 0)), BANG, seconds=0.6), 5)
    t = np.arange(int(3.7 * RATE)) / RATE
    x = x[:len(t)] * np.exp(-np.maximum(t[:len(x)] - 0.6, 0) / 0.9)     # the bang is over when the water comes down
    dense, ragged, side = (water(tape, at, top) for (tape, top), at in (dense, ragged, side))
    fall = np.interp(t, [0, 1.0, 2.0, 3.7], [0.5, 0.75, 0.9, 0.95])                    # it comes down in single splashes
    spray = np.sqrt(1 - fall) * dense + np.sqrt(fall) * ragged
    course = 10 ** (np.interp(t, [0.05, 0.12, 0.28, 0.9, 1.4, 2.2, 3.0, 3.6], [-30, -5, 0, -1, -4, -7, -10, -24]) / 20)
    x = mix((norm(x), 1, 0), (spray * course, 1.25, 0))[:len(t)]
    x[-24000:] *= np.linspace(1, 0, 24000)
    o = side * course * 0.44
    y = wide(x, cuts[(i + 2) % len(cuts)], 0.2)
    save(f"bomb-sea-{i + 1}", y + np.stack([o, -o], 1), 0.66)
for i, (name, a) in enumerate((("R09-48", 1.16), ("R30-07", 4.23), ("EXPLReal_Violent", 0.6), ("R30-07", 12.58))):
    r = np.random.default_rng(90 + i)
    n = int(2.7 * RATE)
    t = np.arange(n) / RATE
    debris = take(name, a, 2.7, 1.4)
    debris = np.pad(debris, (0, max(n - len(debris), 0)))[:n]
    dirt = shape(r.standard_normal(n), [(200, -30), (700, -8), (1500, 0), (3000, -3), (9000, -14)]) * (0.35 + grains(n, r, 0.0035))
    dirt *= np.interp(t, [0, 0.12, 0.32, 0.6, 1.2, 2.7], [0, 0.25, 1, 0.75, 0.30, 0])
    earth = balance(mix((norm(debris), 1, 0), (norm(dirt), 0.9, 0), (deeps[i][:n], 0.8, 0)), LAND, seconds=1.2)
    earth *= np.interp(t, [0, 0.05, 0.16, 0.30], [0.15, 0.35, 0.6, 1])
    body, push = slice(int(0.35 * RATE), int(0.75 * RATE)), slice(int(0.06 * RATE), int(0.20 * RATE))
    deep_part = shape(earth, [(180, 0), (330, -20), (700, -60)])
    earth = deep_part + (earth - deep_part) * np.exp(-np.maximum(t - 0.5, 0) / 0.8)     # stones settle before the rumble does
    earth /= np.sqrt((earth[body] ** 2).mean())
    blow = dive(n, r)
    blow *= 1.8 / np.sqrt((blow[push] ** 2).mean())
    bang = snap(n, r, 0.0005, 0.0016, 2.8) + snap(n, r, 0.0045, 0.0022, 2.0) + sum(snap(n, r, at, 0.0012, r.uniform(0.4, 0.8)) for at in r.uniform(0.05, 0.38, 4))
    x = mix((earth, 1, 0), (blow, 1, 0), (bang, 1, 0))
    x[:12] *= np.linspace(0, 1, 12)
    x[-38400:] *= np.linspace(1, 0, 38400)
    save(f"bomb-{i + 1}", wide(shape(x, [(13, -24), (22, -4), (30, 0)]), dirt, 0.18, 0.12), 0.45)

# ---- the same bomb two or three kilometres away: the air has taken the crack, it swells, and thumps -----------------
# Bombers drop two a second: each needs a course of its own, or together they are one long rumble.
AWAY_COURSE = [(0, -24), (0.03, -15), (0.06, -7), (0.10, -1.5), (0.14, 0), (0.20, -1), (0.30, -4), (0.40, -6.5), (0.60, -10),
               (0.80, -12), (1.2, -15), (1.6, -18), (2.4, -24), (3.2, -32), (4.2, -50)]
AWAY = [(42, -6), (85, 0), (170, -4), (350, -9), (700, -15), (1400, -20), (2800, -28), (5600, -38), (11000, -52)]
for i, (t, other, by) in enumerate(((26.0, 61.3, 0.92), (37.6, 47.6, 1.0), (15.3, 26.0, 0.86), (61.3, 37.6, 0.95))):
    x = balance(speed(take("G33-32", t, 6.0, 3.0), by), AWAY, 30, seconds=1.2)[:int(4.6 * RATE)]
    x = wide(x, speed(take("G33-32", other, 6.0, 3.0), by), 0.4)
    ragged, slow = (np.sqrt(np.convolve((x ** 2).sum(1), np.hanning(int(s * RATE)) / np.hanning(int(s * RATE)).sum(), "same") + 1e-12)
                    for s in (0.09, 0.5))
    x *= (10 ** (np.interp(np.arange(len(x)) / RATE, *zip(*AWAY_COURSE)) / 20) / ragged * (ragged / slow) ** 0.35)[:, None]
    save(f"bomb-far-{i + 1}", x, 0.24)

# ---- a jet passes close; the game's own swells for 3.2 s first ------------------------------------------
for i, (name, at) in enumerate((("G09-15", 22.3), ("G08-04", 22.4), ("G09-16", 18.6), ("G08-05", 6.0))):
    x = load(name, at - 3.2, at + 4.0)
    f = int(1.6 * RATE)
    x[:f] *= np.linspace(0, 1, f) ** 2
    x[-f:] *= np.linspace(1, 0, f) ** 2
    save(f"pass-{i + 1}", wide(balance(x, PASS), np.roll(x, 1900), 0.35), original("8CD72039", True))

# ---- the cannon: a dense roar with a sharp shot 27 times a second; start, loop and end on one beat ------------
BEAT, FIRST, LEAD = 1783, 2592, 178         # the same as in ps2_sfx.c
shots = [take("R30-43", t, 0.16, 0.12, 0.002) for t in (15.2, 17.9, 20.95, 24.45, 28.95, 32.95)]
shots = [press(s / np.abs(s).max(), 2.0) for s in shots]
kicks = [low(high(p[:len(shots[0])], 60), 260) * np.exp(-np.arange(len(shots[0])) / RATE / 0.012) for p in pops]
shots = [s / loud(s) + 1.1 * kicks[i % 3] / loud(kicks[i % 3]) for i, s in enumerate(shots)]
length = 80 * BEAT
rng = np.random.default_rng(4)
rng.bit_generator.advance(19918190)         # the chance this roar was judged by ear with, whatever is made before it
gun = np.zeros(length)
for k in range(300):
    s = speed(shots[rng.integers(len(shots))], rng.uniform(0.94, 1.06)) * rng.uniform(0.75, 1.1)
    gun[(np.arange(len(s)) + k * length // 300 + rng.integers(-60, 61)) % length] += s
gun = balance(np.tile(gun, 3), GUN)[length:2 * length]
gun /= np.sqrt(np.mean(gun ** 2))
crack = high(shots[2], 2500)
crack = crack[max(int(np.argmax(np.abs(crack))) - 48, 0):][:480] * np.exp(-np.arange(480) / RATE / 0.0025)
crack /= np.abs(crack).max()
sway = np.convolve(np.tile(rng.standard_normal(length // 200), 3).repeat(200), np.hanning(1800), "same")[length // 200 * 200:][:length]
gun *= 10 ** (1.7 * np.resize(sway / sway.std(), length) / 20)         # no two rounds burn alike
tick = high(crack, 6500)
tick /= np.abs(tick).max()
for k in range(80):
    at = (np.arange(480) - 48 + k * BEAT + rng.integers(-40, 41)) % length
    gun[at] += (0.45 * crack + 0.75 * tick) * rng.uniform(0.4, 1.5)
level = original("28F2CEDE") * 1.6
one = level / loud(gun)
save("loop-gun", gun, level)
# Each burst begins a little differently: the click of the gun starting to turn, some rattle, the first shot
# 52 ms later, and a harder knock among the first few.
for i in range(4):
    r = np.random.default_rng(50 + i)
    t = np.arange(int(0.40 * RATE))
    start = gun[(t - FIRST + r.integers(80) * BEAT) % length] * np.where(t < FIRST - 60, 0.03, 0.55 + 0.45 * np.clip((t - FIRST) / (0.04 * RATE), 0, 1))
    start[60:540] += 1.2 * crack
    for at in r.uniform(0.006, 0.048, 3):
        start[int(at * RATE):int(at * RATE) + 480] += r.uniform(0.15, 0.5) * crack
    chunk = low(high(r.standard_normal(4800), 90), 190) * np.exp(-np.arange(4800) / RATE / 0.022)
    start[96:4896] += 0.9 * chunk / np.abs(chunk).max()
    start[FIRST - 48:FIRST + 432] += 1.6 * crack
    at = FIRST + int(r.integers(1, 4)) * BEAT
    knock = shape(r.standard_normal(7200), [(300, -14), (900, 0), (3500, 0), (12000, -8)]) * np.exp(-np.arange(7200) / RATE / 0.022)
    start[at:at + 7200] += (r.uniform(0.6, 1.6) * knock / np.abs(knock).max())[:len(start) - at]
    save(f"gun-start-{i + 1}", start, loud(start, True) * one)
t = np.arange(int(0.262 * RATE))            # the trigger is let go: it fades within a quarter of a second
end = gun[(t - LEAD) % length] * np.clip(1 - (t / RATE - 0.004) / 0.25, 0, 1)
save("gun-end", end, loud(end) * one)

# ---- afterburner lights; the speed of sound ------------------------------------------------------------------
puff = load("EXPLReal_Napalm_bomb_explosion", 0.25, 2.4)
puff[:4800] *= np.linspace(0, 1, 4800)
puff[-48000:] *= np.linspace(1, 0, 48000)
save("burner-on", wide(balance(puff, BANG, seconds=0.6), puff[::-1], 0.3), 0.12)
save("boom", wide(take("G08-18", 2.2, 2.6, 1.6), take("G08-18", 2.5, 2.3, 1.6)), 0.22)

# ---- bullets hit metal: for a seventh of a second a hard, uneven crunch of sixty blows a second, each of them of much
# shorter snaps, with a thud under it; in the next third of a second it dies away while pieces of metal ring; one in
# six flies off whining.  Made here, not recorded.  The game lets them follow each other, up to fifteen a second ---
STRUCK = [(80, 12), (170, 13), (300, 9), (550, 6), (900, 1), (1450, -1), (2200, 1), (3000, -1), (4200, -1), (5000, -6), (6200, -5), (7700, -8), (9500, -12), (11700, -16), (14400, -23), (17000, -34)]


def knocks(n, r, rate, fade):
    """How strong many small knocks at chance moments are, 1 on average: each strikes at once and dies away."""
    y = np.zeros(n + int(0.3 * RATE))
    at = 0.0
    while at * RATE < len(y):
        y[int(at * RATE)] += np.exp(r.normal(0, 0.8))
        at += r.gamma(2.5, 1 / (2.5 * rate))
    y = np.convolve(y, np.exp(-np.arange(int(8 * fade * RATE)) / (fade * RATE)))[len(y) - n:len(y)]
    return y / y.mean()


def clear(x):           # how loud the part is in which hits stand clear of the engine
    return np.sqrt((shape(x, [(2000, -60), (2600, 0), (12000, 0), (15000, -60)]) ** 2).mean())


for i in range(6):
    r = np.random.default_rng(41 + i)
    n = int(0.50 * RATE)
    t = np.arange(n) / RATE
    # each range of pitch has knocks of its own beside those they share
    x = np.zeros((n, 2))
    both, fine = knocks(n, r, 60, 0.028), knocks(n, r, 330, 0.0018)
    edges = [40, 500, 1500, 3200, 6500, 20000]
    for lo, hi in zip(edges, edges[1:]):
        noise = r.standard_normal((n, 1)) + 0.10 * r.standard_normal((n, 2))
        part = np.stack([shape(noise[:, c], [(lo * 0.8, -60), (lo, 0), (hi, 0), (hi * 1.25, -60)]) for c in (0, 1)], 1)
        own = 0.45 * both + 0.55 * knocks(n, r, 60, 0.028)
        x += part * np.sqrt((0.2 + 0.8 * own) * (0.5 + 0.5 * fine) * 10 ** (r.normal(0, 1.5) / 10))[:, None]
    course = np.interp(t * r.uniform(0.92, 1.10), [0, 0.14, 0.17, 0.23, 0.295, 0.375, 0.50], [0, 0, -1.5, -4, -10, -17, -40])
    x = np.stack([shape(x[:, c], STRUCK) for c in (0, 1)], 1) * (10 ** (course / 20))[:, None]
    ring = np.zeros(n)
    for hz, a in zip(np.array([2850, 3300, 3750, 4300, 4800, 7900]) * r.uniform(0.95, 1.05, 6), (0.30, 0.40, 0.45, 0.45, 0.35, 0.15)):
        late = np.maximum(t - r.uniform(0.0, 0.08), 0)
        ring += a * np.sin(2 * np.pi * hz * late) * np.exp(-late / r.uniform(0.06, 0.13)) * (1 - np.exp(-late / 0.0015))
    body = np.sqrt((high(x.mean(1), 800)[:7200] ** 2).mean())
    x += (0.8 * body * ring)[:, None]
    if i == 2:
        hz = 1050 + 1300 / (1 + np.exp((t - 0.215) / 0.030))
        late = np.maximum(t - 0.13, 0)
        x += (0.7 * body * np.sin(2 * np.pi * np.cumsum(hz) / RATE) * (1 - np.exp(-late / 0.025)) * np.exp(-np.maximum(t - 0.255, 0) / 0.07))[:, None]
    x[:36] *= np.linspace(0, 1, 36)[:, None]
    x[-1440:] *= np.linspace(1, 0, 1440)[:, None]
    # there they are twelve decibels louder than the cannon, as ps2_sfx.c expects (STRIKES)
    save(f"hit-{i + 1}", x, 4.1 * clear(gun * one) / clear(x.mean(1)[:8640]) * loud(x.mean(1), True))

"""Five short tracks with a common click at 1.000 s, so alignment inside REAPER can be measured."""
import math, random, struct, sys, wave
fs, secs, out = 48000, 16, sys.argv[1]; random.seed(1)
def write(name, f):
    with wave.open(f"{out}/{name}.wav", "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(fs); w.writeframes(b"".join(struct.pack("<h", int(32767 * .25 * max(-1.2, min(1.2, f(i / fs))))) for i in range(fs * secs)))
def env(t, d): return math.exp(-t / d)
write("a_kick", lambda t: .8 * math.sin(2 * math.pi * (55 * (t % .5) + 2.2 * (1 - env(t % .5, .02)))) * env(t % .5, .1))
write("b_snare", lambda t: .5 * random.uniform(-1, 1) * env((t + .5) % 1, .08))
write("c_bass", lambda t: .4 * sum(math.sin(2 * math.pi * [41.2, 49, 55, 36.7][int(t / 2) % 4] * h * t) / h for h in (1, 2, 3)) * env(t % .25, .3))
write("d_gtr", lambda t: .3 * math.tanh(4 * sum(2 * ((t * f) % 1) - 1 for f in ([82.4, 98, 110, 73.4][int(t / 2) % 4], [123.6, 147, 165, 110][int(t / 2) % 4]))))
write("e_vox", lambda t: 0 if t % 4 > 3 else .3 * sum(math.sin(2 * math.pi * h * (220 * t + 1.2 * math.sin(2 * math.pi * 5.4 * t) / 5.4)) / h for h in range(1, 9)))

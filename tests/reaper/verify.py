"""Reads the files REAPER rendered: level, and timing of the mix against the source files."""
import sys, numpy as np, struct
d, fs = sys.argv[1], 48000
def rd(p):
    b = open(p, "rb").read(); i = 12; fmt = None
    while i < len(b) - 8:
        k, n = b[i:i+4], struct.unpack("<I", b[i+4:i+8])[0]; c = b[i+8:i+8+n]
        if k == b"fmt ": fmt = struct.unpack("<HHIIHH", c[:16])
        if k == b"data":
            bits = fmt[5]; ch = fmt[1]
            x = np.frombuffer(c, np.int16) / 32768 if bits == 16 else np.frombuffer(c, np.float32) if bits == 32 else (np.frombuffer(c[:len(c)//3*3], np.uint8).reshape(-1, 3).astype(np.int32) @ np.array([1 << 8, 1 << 16, 1 << 24])).astype(np.int32) / 2**31
            return x[:len(x)//ch*ch].reshape(-1, ch).astype(float)
        i += 8 + n + (n & 1)
bad = 0
def check(ok, what, v):
    global bad; bad += not ok; print(("[PASS] " if ok else "[FAIL] ") + what, v)
src = [rd(f"{d}/{n}.wav")[:, 0] for n in ("a_kick", "b_snare", "c_bass", "d_gtr", "e_vox")]
def lag(a, b, r=600):
    n = 1 << 20; a, b = a[:n//2], b[:n//2]; c = np.fft.irfft(np.fft.rfft(a, n) * np.conj(np.fft.rfft(b, n)), n); c = np.concatenate([c[-r:], c[:r + 1]]); return int(np.argmax(np.abs(c))) - r
bf, af, re = rd(f"{d}/before.wav"), rd(f"{d}/after.wav"), rd(f"{d}/reopened.wav")
rms = lambda x: 20 * np.log10(np.sqrt((x ** 2).mean()) + 1e-12)
check(rms(bf) > -40, "connected tracks are heard before mixing, dBFS RMS", round(rms(bf), 1))
import os
SENDS = os.path.exists(f"{d}/bypassed.wav")
if SENDS:  # tracks handed over by FIVE CLICK MIX Send: bypassing the mix plays the raw tracks as the plug-in received them, removing it plays them as REAPER does
    N = slice(fs * 2, fs * 14)
    def fit(x, what, equal):
        m = x[:, 0][N]; best = {}
        def left(shift):
            A = np.stack([np.roll(s, k)[N] for s, k in zip(src, shift)], 1); g = np.linalg.lstsq(A, m, rcond=None)[0]; return 20 * np.log10(np.std(m - A @ g) / np.std(m) + 1e-12), g
        base, g = left([0] * 5); check(base < -60, f"{what}: minus all sources, dB left over", round(base, 1))
        for i, n in enumerate(("kick", "snare", "bass", "guitar behind a latent effect", "vocal")):
            e = [left([k if j == i else 0 for j in range(5)])[0] for k in range(-3, 4)]; check(int(np.argmin(e)) == 3, f"{what}: {n}, samples off", int(np.argmin(e)) - 3)
        if equal: check(np.ptp(np.abs(g)) < 0.01, "all tracks arrive at the same gain", np.round(g, 3))
    fit(rd(f"{d}/bypassed.wav"), "handed-over tracks", True); fit(rd(f"{d}/off.wav"), "tracks with the plug-in switched off", False); fit(bf, "tracks after removing the plug-in", False)
else:
    N = slice(fs, fs * 14); m = bf.sum(1)[N]; names = ("kick", "snare", "bass", "guitar behind a latent effect", "vocal")
    def left(shift):
        A = np.stack([np.roll(s, k)[N] for s, k in zip(src, shift)], 1); g = np.linalg.lstsq(A, m, rcond=None)[0]; return 20 * np.log10(np.std(m - A @ g) / np.std(m) + 1e-12), g
    base, g = left([0] * 5); check(base < -60, "render minus all sources, dB left over", round(base, 1)); check(np.ptp(g) < 0.01, "all tracks arrive at the same gain, pan and faders bypassed", np.round(g, 3))
    for i, n in enumerate(names):
        e = [left([k if j == i else 0 for j in range(5)])[0] for k in range(-3, 4)]; check(int(np.argmin(e)) == 3, f"{n}: timing in REAPER, samples off", int(np.argmin(e)) - 3)
check(rms(af) > -30, "mixed song renders, dBFS RMS", round(rms(af), 1)); check(np.abs(af).max() <= 10 ** (-0.9 / 20), "peak stays under the ceiling, dBFS", round(20 * np.log10(np.abs(af).max()), 2)); check(np.abs(rms(af) - rms(bf)) > 1, "the mix differs from the raw tracks, dB", round(rms(af) - rms(bf), 1))
l = lag(af.sum(1), src[1]); check(abs(l) <= 24, "snare after mixing: timing, samples", l)
n = min(len(af), len(re)); c = np.corrcoef(af[fs:n - fs].sum(1), re[fs:n - fs].sum(1))[0, 1]; check(c > 0.99, "reopened project sounds the same, correlation", round(c, 5))
sys.exit(bad > 0)

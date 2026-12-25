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
# separate every source by a least-squares fit at each candidate shift: unmixed render = sum of sources
m = bf.sum(1)[: fs * 15]
for n, s in zip(("kick", "snare", "bass", "guitar behind a latent effect", "vocal"), src):
    l = lag(m, s); check(l == 0, f"{n}: timing in REAPER, samples off", l)
check(rms(af) > -30, "mixed song renders, dBFS RMS", round(rms(af), 1)); check(np.abs(af).max() <= 10 ** (-0.9 / 20), "peak stays under the ceiling, dBFS", round(20 * np.log10(np.abs(af).max()), 2)); check(np.abs(rms(af) - rms(bf)) > 1, "the mix differs from the raw tracks, dB", round(rms(af) - rms(bf), 1))
l = lag(af.sum(1), src[1]); check(abs(l) <= 24, "snare after mixing: timing, samples", l)
n = min(len(af), len(re)); c = np.corrcoef(af[fs:n - fs].sum(1), re[fs:n - fs].sum(1))[0, 1]; check(c > 0.99, "reopened project sounds the same, correlation", round(c, 5))
sys.exit(bad > 0)

#!/usr/bin/env python3
"""Matcher lab for the Goodix 52xd: tries small-area matchers on a touch
dataset (capture-dataset*.sh layout) and reports genuine/impostor separation.

usage: fp_match_lab.py DATASET [method ...] [--enroll N]

Preprocessing matches the driver's build_image() minus the background step
(no background: see docs/image-quality.md for why a learned one is risky).
"""
import glob
import os
import sys

import cv2
import numpy as np


def load_touch(d):
    fr = []
    for p in sorted(glob.glob(d + "/frame-*.pgm")):
        b = open(p, "rb").read()[-10240:]
        fr.append(np.frombuffer(b, ">u2").reshape(80, 64).astype(np.float32))
    return np.mean(fr[1:], axis=0)


def pipe(img, hp_sigma=3.0, smooth=0.8):
    hp = img - cv2.GaussianBlur(img, (0, 0), hp_sigma)
    hp = hp - np.median(hp, axis=1, keepdims=True)
    hp = cv2.GaussianBlur(hp, (0, 0), smooth)[3:-3, 3:-3]
    return (hp - hp.mean()) / (hp.std() + 1e-6)


# ---- band-limited phase-only correlation (Ito et al.) ---------------------

N = 128


def _spec(img):
    h, w = img.shape
    win = np.outer(np.hanning(h), np.hanning(w)).astype(np.float32)
    pad = np.zeros((N, N), np.float32)
    pad[:h, :w] = img * win
    return np.fft.fft2(pad)


def _band(lo=0.06, hi=0.30):
    fy = np.fft.fftfreq(N)[:, None]
    fx = np.fft.fftfreq(N)[None, :]
    r = np.hypot(fx, fy)
    return ((r >= lo) & (r <= hi)).astype(np.float32)


BAND = _band()


def poc_peak(Fa, Fb):
    R = Fa * np.conj(Fb)
    R = R / (np.abs(R) + 1e-9) * BAND
    r = np.real(np.fft.ifft2(R))
    r *= N * N / BAND.sum()  # 1.0 for identical images
    # Peak energy: max + its 4-neighbourhood, so sub-pixel shifts aren't punished.
    i = np.unravel_index(np.argmax(r), r.shape)
    s = 0.0
    for dy in (-1, 0, 1):
        for dx in (-1, 0, 1):
            s += r[(i[0] + dy) % N, (i[1] + dx) % N]
    return s


ANGLES = list(range(-30, 31, 3))


def rotations(img):
    h, w = img.shape
    out = []
    for a in ANGLES:
        M = cv2.getRotationMatrix2D((w / 2, h / 2), a, 1.0)
        out.append(_spec(cv2.warpAffine(img, M, (w, h), borderMode=cv2.BORDER_CONSTANT)))
    return out


def blpoc(probe_rots, tmpl_spec):
    return 100 * max(poc_peak(tmpl_spec, Fr) for Fr in probe_rots)


# ---- evaluation ---------------------------------------------------------

def main():
    args = [a for a in sys.argv[1:] if not a.startswith("--")]
    enroll = 5
    for a in sys.argv[1:]:
        if a.startswith("--enroll="):
            enroll = int(a.split("=")[1])
    ds = args[0]
    fingers = sorted(os.listdir(ds))
    touches = []
    for fi, f in enumerate(fingers):
        for k, d in enumerate(sorted(glob.glob(f"{ds}/{f}/*/"))):
            if os.path.exists(d + "frame-0009.pgm"):
                touches.append((fi, k, pipe(load_touch(d))))
    specs = [_spec(t[2]) for t in touches]
    rots = [rotations(t[2]) for t in touches]
    gen, imp, worst = [], [], []
    for e in range(len(fingers)):
        enr = [i for i, t in enumerate(touches) if t[0] == e and t[1] < enroll]
        for p, t in enumerate(touches):
            if p in enr:
                continue
            s = max(blpoc(rots[p], specs[q]) for q in enr)
            if t[0] == e:
                gen.append(s)
            else:
                imp.append(s)
                worst.append((s, fingers[t[0]], t[1], fingers[e]))
    gen, imp = np.array(gen), np.array(imp)
    worst.sort(reverse=True)
    print(f"blpoc enroll={enroll} genuine n={len(gen)} min={gen.min():.1f} med={np.median(gen):.1f} | "
          f"impostor n={len(imp)} mean={imp.mean():.1f} sd={imp.std():.1f} max={imp.max():.1f} | "
          f"GA>max-imp {np.mean(gen > imp.max()):.0%}")
    print("worst impostors:", [(round(s, 1), f"{a}#{k}->{b}") for s, a, k, b in worst[:5]])
    print("genuine sorted:", np.round(np.sort(gen), 1))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Offline evaluation of preprocessing + matching for the Goodix 52xd sensor.

Dataset layout (capture-dataset.sh): DATASET/<finger>/<nn>/frame-0000..9.pgm,
64x80 16-bit PGM, 12-bit samples.

Each finger is "enrolled" with its first ENROLL touches; every other touch of
every finger is a probe against every enrolled finger. A probe of the same
finger is a genuine attempt, of another finger an impostor attempt. The score
of a probe against a finger is the best score against any of its enrolled
touches. Reports, per method, the impostor score distribution and the
genuine-accept rate at the threshold just above the best impostor.
"""
import glob
import os
import sys

import cv2
import numpy as np

DATASET = os.path.expanduser("~/.cache/fingerprint-work/dataset")
ENROLL = 4


def load_pgm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return np.frombuffer(parts[3][: w * h * 2], dtype=">u2").reshape(h, w).astype(np.float32)


def load_touch(d):
    frames = [load_pgm(p) for p in sorted(glob.glob(d + "/frame-*.pgm"))]
    return np.stack(frames)


# ---- preprocessing --------------------------------------------------------

BACKGROUND = None  # mean raw image of the contact pattern, set by main()


def preprocess(frames, mode="full", scale=3, bg=None):
    img = frames[1:].mean(axis=0)  # first frame can be mid-transition
    if bg is not None:
        img = img - bg
    if mode == "raw":
        out = img
    else:
        # Remove the contact shape (low frequencies) and keep ridge-scale detail.
        low = cv2.GaussianBlur(img, (0, 0), 4.0)
        hp = img - low
        if mode in ("full", "destripe"):
            # Row striping: each row has its own offset.
            hp = hp - np.median(hp, axis=1, keepdims=True)
            hp = hp - np.median(hp, axis=0, keepdims=True) * 0.5
        hp = cv2.GaussianBlur(hp, (0, 0), 0.8)
        if mode == "full":
            # Local contrast normalisation.
            var = cv2.GaussianBlur(hp * hp, (0, 0), 6.0)
            hp = hp / np.sqrt(var + 1e-3)
        out = hp
    # Crop the dark border rows/cols the sensor always has.
    out = out[2:-2, 2:-2]
    lo, hi = np.percentile(out, 1), np.percentile(out, 99)
    out = np.clip((out - lo) / (hi - lo + 1e-6) * 255, 0, 255).astype(np.uint8)
    if scale != 1:
        out = cv2.resize(out, None, fx=scale, fy=scale, interpolation=cv2.INTER_CUBIC)
    return out


# ---- matchers -------------------------------------------------------------

_sift = cv2.SIFT_create()


def sift_features(img):
    kp, des = _sift.detectAndCompute(img, None)
    return kp, des


def sigfm_score(a, b):
    """SIGFM as in goodix-fp-linux-dev/libfprint (sigfm.cpp): ratio-test SIFT
    matches, then count pairs of match pairs that agree on rotation."""
    kp1, d1 = a
    kp2, d2 = b
    if d1 is None or d2 is None or len(kp1) < 2 or len(kp2) < 2:
        return 0
    m = cv2.BFMatcher().knnMatch(d1, d2, k=2)
    good = []
    seen = set()
    for pair in m:
        if len(pair) < 2:
            continue
        x, y = pair
        if x.distance < 0.75 * y.distance:
            p1 = tuple(map(int, kp1[x.queryIdx].pt))
            p2 = tuple(map(int, kp2[x.trainIdx].pt))
            if (p1, p2) not in seen:
                seen.add((p1, p2))
                good.append((np.array(p1, float), np.array(p2, float)))
    if len(good) < 5:
        return 0
    angles = []
    for i in range(len(good)):
        for j in range(i + 1, len(good)):
            v1 = good[i][0] - good[j][0]
            v2 = good[i][1] - good[j][1]
            l1, l2 = np.linalg.norm(v1), np.linalg.norm(v2)
            if l1 == 0 or l2 == 0:
                continue
            if 1 - min(l1, l2) / max(l1, l2) <= 0.05:
                c = np.dot(v1, v2) / (l1 * l2)
                s = (v1[0] * v2[1] - v1[1] * v2[0]) / (l1 * l2)
                angles.append((c, s))
    if len(angles) < 5:
        return 0
    count = 0
    for i in range(len(angles)):
        for j in range(i + 1, len(angles)):
            (c1, s1), (c2, s2) = angles[i], angles[j]
            if abs(c1 - c2) < 0.05 and abs(s1 - s2) < 0.05:
                count += 1
    return count


def ransac_score(a, b):
    """SIFT ratio-test matches, then the number of inliers to a single
    rotation+translation (partial affine, scale ~1) found by RANSAC."""
    kp1, d1 = a
    kp2, d2 = b
    if d1 is None or d2 is None or len(kp1) < 3 or len(kp2) < 3:
        return 0
    m = cv2.BFMatcher().knnMatch(d1, d2, k=2)
    good = [p[0] for p in m if len(p) == 2 and p[0].distance < 0.8 * p[1].distance]
    if len(good) < 4:
        return 0
    src = np.float32([kp1[g.queryIdx].pt for g in good])
    dst = np.float32([kp2[g.trainIdx].pt for g in good])
    M, inl = cv2.estimateAffinePartial2D(src, dst, method=cv2.RANSAC, ransacReprojThreshold=4.0)
    if M is None:
        return 0
    s = np.sqrt(M[0, 0] ** 2 + M[1, 0] ** 2)
    if not 0.85 < s < 1.15:  # same sensor, same scale
        return 0
    return int(inl.sum())


def corr_score(a, b):
    """Best normalised cross-correlation of the probe's centre over the
    template, across rotations -20..20 degrees. Score x100."""
    pa, pb = a, b
    h, w = pa.shape
    best = -1.0
    ch, cw = int(h * 0.6), int(w * 0.6)
    for ang in range(-20, 21, 4):
        M = cv2.getRotationMatrix2D((w / 2, h / 2), ang, 1.0)
        rot = cv2.warpAffine(pa, M, (w, h), borderMode=cv2.BORDER_REFLECT)
        y0, x0 = (h - ch) // 2, (w - cw) // 2
        patch = rot[y0:y0 + ch, x0:x0 + cw]
        r = cv2.matchTemplate(pb, patch, cv2.TM_CCOEFF_NORMED)
        best = max(best, float(r.max()))
    return best * 100


METHODS = {
    # name: (preprocess mode, scale, feature fn, score fn)
    "sigfm-raw": ("raw", 1, sift_features, sigfm_score),
    "sigfm-full": ("full", 3, sift_features, sigfm_score),
    "ransac-full": ("full", 3, sift_features, ransac_score),
    "ransac-bp": ("bandpass", 3, sift_features, ransac_score),
    "corr-full": ("full", 1, lambda x: x.astype(np.float32), corr_score),
    "corr-bp": ("bandpass", 1, lambda x: x.astype(np.float32), corr_score),
}


def main():
    names = sys.argv[1].split(",") if len(sys.argv) > 1 and sys.argv[1] != "all" else list(METHODS)
    fingers = sorted(os.listdir(DATASET))
    touches = {f: [load_touch(d) for d in sorted(glob.glob(f"{DATASET}/{f}/*/"))] for f in fingers}
    avgs = {f: [t[1:].mean(axis=0) for t in ts] for f, ts in touches.items()}
    device_bg = np.mean([a for f in fingers for a in avgs[f][:ENROLL]], axis=0)
    for bgmode in sys.argv[2:3] or ["device", "own"]:
        for name in names:
            mode, scale, feat, score = METHODS[name]
            genuine, impostor = [], []
            for ef in fingers:
                bg = device_bg if bgmode == "device" else np.mean(avgs[ef][:ENROLL], axis=0)
                enrolled = [feat(preprocess(t, mode, scale, bg)) for t in touches[ef][:ENROLL]]
                for pf in fingers:
                    for pi, t in enumerate(touches[pf]):
                        if pf == ef and pi < ENROLL:
                            continue
                        probe = feat(preprocess(t, mode, scale, bg))
                        s = max(score(probe, e) for e in enrolled)
                        (genuine if pf == ef else impostor).append(s)
            genuine, impostor = np.array(genuine), np.array(impostor)
            thr = impostor.max()
            print(f"bg={bgmode:6s} {name:12s} genuine n={len(genuine):3d} median={np.median(genuine):8.1f} min={genuine.min():8.1f} | "
                  f"impostor n={len(impostor):3d} max={thr:8.1f} | accept above max impostor: {(genuine > thr).mean():5.1%}")
            sys.stdout.flush()


if __name__ == "__main__":
    main()

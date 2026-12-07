#!/usr/bin/env python3
"""Score matchers on images made by the driver's own pipeline.

Input: a directory of img-NNN.pgm written by the offline harness
(tools/linux/harness, HARNESS_DUMP=dir, BGMODE=enroll): for each enrolled
finger in turn (sorted names), every touch of every finger, processed with
that finger's background. So image index = enrolled_finger * total + touch.

usage: fp_eval_pipeline.py IMGDIR DATASET [method ...]
"""
import glob
import os
import sys

import cv2
import numpy as np

ENROLL = 5


def corr(probe, tmpl, frac=0.7, angles=range(-30, 31, 3)):
    """Best NCC of the probe's centre (frac of each side), rotated, anywhere
    over the template. x100."""
    h, w = probe.shape
    ch, cw = int(h * frac), int(w * frac)
    y0, x0 = (h - ch) // 2, (w - cw) // 2
    best = -1.0
    for a in angles:
        M = cv2.getRotationMatrix2D((w / 2, h / 2), a, 1.0)
        rot = cv2.warpAffine(probe, M, (w, h), borderMode=cv2.BORDER_REFLECT)
        r = cv2.matchTemplate(tmpl, rot[y0:y0 + ch, x0:x0 + cw], cv2.TM_CCOEFF_NORMED)
        best = max(best, float(r.max()))
    return best * 100


def patches(probe, tmpl, n=2, frac=0.45, tol=4, angles=range(-30, 31, 3)):
    """Rigid consistency: for each rotation, find each of n*n probe patches'
    best position in the template; score = mean NCC of the patches if their
    displacements agree within tol px (same rigid move), else penalised.
    A different finger can match one patch by chance, rarely all with one
    shared offset. x100."""
    h, w = probe.shape
    ph, pw = int(h * frac), int(w * frac)
    best = -1.0
    for a in angles:
        M = cv2.getRotationMatrix2D((w / 2, h / 2), a, 1.0)
        rot = cv2.warpAffine(probe, M, (w, h), borderMode=cv2.BORDER_REFLECT)
        offs, vals = [], []
        for iy in range(n):
            for ix in range(n):
                y = int((h - ph) * (iy + 0.5) / n * (n / (n)) ) if n == 1 else int((h * 0.1) + (h * 0.8 - ph) * iy / (n - 1))
                x = int((w * 0.1) + (w * 0.8 - pw) * ix / (n - 1)) if n > 1 else (w - pw) // 2
                r = cv2.matchTemplate(tmpl, rot[y:y + ph, x:x + pw], cv2.TM_CCOEFF_NORMED)
                _, v, _, loc = cv2.minMaxLoc(r)
                offs.append((loc[0] - x, loc[1] - y))
                vals.append(v)
        offs = np.array(offs, float)
        spread = np.max(np.linalg.norm(offs - np.median(offs, axis=0), axis=1))
        s = np.mean(vals) if spread <= tol else np.mean(vals) - 0.5
        best = max(best, s)
    return best * 100


METHODS = {
    "corr70": lambda p, t: corr(p, t, 0.7),
    "corr60": lambda p, t: corr(p, t, 0.6),
    "patch2": lambda p, t: patches(p, t, 2, 0.45),
    "patch3": lambda p, t: patches(p, t, 3, 0.35),
}


def main():
    imgdir, dataset = sys.argv[1], sys.argv[2]
    names = sys.argv[3:] or list(METHODS)
    fingers = sorted(os.listdir(dataset))
    counts = [len(glob.glob(f"{dataset}/{f}/*/")) for f in fingers]
    starts = np.cumsum([0] + counts[:-1])
    total = sum(counts)
    imgs = [cv2.imread(p, cv2.IMREAD_UNCHANGED).astype(np.float32)
            for p in sorted(glob.glob(imgdir + "/img-*.pgm"))]
    assert len(imgs) == total * len(fingers), (len(imgs), total)
    for name in names:
        fn = METHODS[name]
        gen, imp = [], []
        for ef in range(len(fingers)):
            base = ef * total
            enrolled = [imgs[base + starts[ef] + i] for i in range(ENROLL)]
            for pf in range(len(fingers)):
                for i in range(counts[pf]):
                    if pf == ef and i < ENROLL:
                        continue
                    probe = imgs[base + starts[pf] + i]
                    s = max(fn(probe, e) for e in enrolled)
                    (gen if pf == ef else imp).append(s)
        gen, imp = np.array(gen), np.array(imp)
        mu, sd = imp.mean(), imp.std()
        print(f"{name:8s} genuine n={len(gen)} min={gen.min():5.1f} med={np.median(gen):5.1f} | "
              f"impostor n={len(imp)} mean={mu:5.1f} sd={sd:4.1f} max={imp.max():5.1f} | "
              f"GA>max-imp {np.mean(gen > imp.max()):5.1%} | GA at mean+4.3sd ({mu + 4.3 * sd:5.1f}) "
              f"{np.mean(gen > mu + 4.3 * sd):5.1%}")
        sys.stdout.flush()


if __name__ == "__main__":
    main()

# Matcher lab (offline experiments, 2026-12-07)

Scripts behind the results in [docs/image-quality.md](../../../docs/image-quality.md).
They expect `LAB_DIR` (default `/tmp/fp-lab`) to hold `flat_ab.npy`, the
per-pixel flat-field (offset, gain) fitted from no-finger frames at DAC
offsets 16/32/40/48 (see `flat-field` in the doc), and they read each other
from there, so copy this directory's scripts into `LAB_DIR` first.

| Script | Tests |
|---|---|
| `flat_eval.py` | flat-field + correlation, and masked correlation |
| `feat_eval.py` | flat-field + Gabor enhancement + SIFT/RANSAC (also defines the shared preprocessing) |
| `nbis_eval.py` | libfprint NBIS on prepared images (needs `../harness/nbis_imgs`) |
| `gcorr_eval.py` | correlation on Gabor-enhanced images |
| `agg_eval.py` | pairwise score matrix, for enrollment-size and score-aggregation tests |
| `loo_eval.py` | background from *other* fingers only (no leak), plain or Gabor |

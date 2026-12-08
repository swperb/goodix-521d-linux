# tools/linux

Two kinds of scripts live here: a few you actually run to set up and test the
driver, and a larger set of research tools kept for the record of how the
sensor and matcher were worked out. If you just want fingerprinting working,
you only need the first group.

## Setup & test

| Script | What |
|---|---|
| `fetch-goodix-engine.sh` | Copy Goodix's engine (`GoodixEngineAdapter.dll`, `goodix.dat`) from this machine's own Windows partition, read-only, into `/var/lib/fprint/goodix-engine`. Run once. |
| `install-goodix-engine.sh` | Install the built `libfprint-git` package and the engine files, and restart fprintd. |
| `live-engine-test.sh` | Enrol and verify from the build tree (nothing installed), for trying changes before packaging. |
| `test-sensor-reset.sh` | Force an activation failure to confirm the driver resets and recovers a wedged sensor. |
| `mount-windows-ro.sh` | Mount the Windows partition read-only (used by the fetch/recovery steps). |
| `goodix-dat.py` | Parse/dump the records in `goodix.dat`. |

## Research (how matching was investigated — not needed to use the driver)

| Script | What |
|---|---|
| `capture-dataset.sh`, `capture-dataset2.sh` | Collect labelled raw-frame touch datasets. |
| `capture-debug.sh`, `capture-variants.sh` | One-off captures while tuning the capture path. |
| `dac-finger.sh`, `dac-sweep.sh` | Sweep the sensor's capture DAC to match Windows'. |
| `pgm.py`, `bandpass.py` | Frame image helpers (PGM I/O, band-pass). |
| `fp_eval.py`, `fp_eval_pipeline.py`, `fp_match_lab.py` | Evaluate open matchers (the ones that proved not login-grade). |
| `harness/` | NBIS/bozorth harness built from libfprint's bundled NBIS. |
| `lab/` | Offline evaluation scripts (own README). |

The engine-matcher evaluators that *are* current (`gxeval.c`, `gxlab.c`) live
with the loader in [`../../linux/goodix-engine/`](../../linux/goodix-engine/).

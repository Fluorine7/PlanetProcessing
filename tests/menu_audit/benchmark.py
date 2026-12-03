"""Compare the same median filter before/after on one real lunar crop."""
import argparse
import json
import os
from pathlib import Path
from statistics import median
import subprocess
import sys
import time
import uuid
import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from archive_regression import fits_data


def main():
    parser = argparse.ArgumentParser()
    for key in ("before", "after", "image", "out"):
        parser.add_argument("--" + key, type=Path, required=True)
    args = parser.parse_args()
    job = args.out / uuid.uuid4().hex
    job.mkdir(parents=True)
    env = dict(os.environ, OMP_NUM_THREADS="4")
    def run(*command):
        subprocess.run(list(map(str, command)), check=True, capture_output=True, env=env)

    crop = job / "moon.fits"
    run(args.after, "crop", args.image, crop, "crop-x", 2200, "crop-y", 2300,
        "crop-width", 1400, "crop-height", 1100)
    timings = {"before": [], "after": []}
    for iteration in range(8):
        order = ("before", "after") if iteration % 2 == 0 else ("after", "before")
        for label in order:
            out = job / (label + ".fits")
            out.unlink(missing_ok=True)
            start = time.perf_counter()
            run(getattr(args, label), "menu-median", crop, out, "radius", 1)
            if iteration >= 2:
                timings[label].append(time.perf_counter() - start)
    a = fits_data(job / "before.fits")[1]
    b = fits_data(job / "after.fits")[1]
    np.testing.assert_array_equal(a, b)
    result = {"source": str(args.image), "width": 1400, "height": 1100,
              "identical_pixels": a.size, "seconds": timings,
              "median_seconds": {k: median(v) for k, v in timings.items()}}
    (job / "results.json").write_text(json.dumps(result, indent=2), encoding="utf-8")
    print(json.dumps(result), flush=True)


if __name__ == "__main__":
    main()

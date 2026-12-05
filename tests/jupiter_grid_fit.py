"""Check Jupiter grid geometry against the source pixels of a local observation."""
import argparse
import json
import subprocess
import tempfile
from pathlib import Path

import numpy as np
from PIL import Image


def smooth(image, sigma):
    extent = int(np.ceil(3 * sigma))
    weights = np.exp(-0.5 * (np.arange(-extent, extent + 1) / sigma) ** 2)
    weights /= weights.sum()
    for axis in (0, 1):
        image = np.apply_along_axis(lambda line: np.convolve(line, weights, mode="same"), axis, image)
    return image


def belt_direction(image):
    y, x = np.indices(image.shape)
    dark, bright = np.quantile(image, [0.08, 0.985])
    disk = image > dark + 0.28 * (bright - dark)
    radius = np.sqrt(disk.sum() / np.pi)
    central = np.hypot(x - np.median(x[disk]), y - np.median(y[disk])) < 0.60 * radius
    gy, gx = np.gradient(smooth(image, max(1., 0.022 * radius)) - smooth(image, max(3., 0.115 * radius)))
    xx, yy, xy = (np.mean(term[central]) for term in (gx * gx, gy * gy, gx * gy))
    coherence = np.hypot(xx - yy, 2 * xy) / max(xx + yy, 1e-16)
    if coherence < 0.65:
        raise ValueError("The reference image has no clear bulk direction in its central cloud belts")
    return (np.degrees(np.arctan2(2 * xy, xx - yy)) / 2 + 180) % 180 - 90


def limb_error(image, geometry):
    image = smooth(image, 1.4)
    theta = np.linspace(0, 2 * np.pi, 160, endpoint=False)
    x, y = np.cos(theta), np.sin(theta)
    radius = geometry["equatorial_radius_px"]
    rho = np.arange(0.82 * radius, 1.18 * radius, 0.25)
    px = np.clip(geometry["cx"] + x[:, None] * rho, 0, image.shape[1] - 1.001)
    py = np.clip(geometry["cy"] + y[:, None] * rho, 0, image.shape[0] - 1.001)
    i, j = px.astype(int), py.astype(int)
    u, v = px - i, py - j
    profiles = ((1-u)*(1-v)*image[j, i] + u*(1-v)*image[j, i+1]
                + (1-u)*v*image[j+1, i] + u*v*image[j+1, i+1])
    edges = rho[np.argmin(np.gradient(profiles, axis=1), axis=1)]
    pa = np.radians(geometry["north_clockwise_deg"])
    expected = 1 / np.hypot((x*np.cos(pa) + y*np.sin(pa)) / radius,
                            (x*np.sin(pa) - y*np.cos(pa)) / geometry["apparent_polar_radius_px"])
    return np.median(np.abs(expected - edges))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bin", type=Path, required=True, help="Directory containing pp_image.exe")
    parser.add_argument("source", type=Path)
    parser.add_argument("--utc", help="Observed UTC for an untimed still")
    parser.add_argument("--frame", type=int, default=8, help="One-based frame for SER recordings")
    args = parser.parse_args()
    source = args.source.resolve()

    def run(*arguments):
        output = subprocess.check_output([args.bin.resolve() / "pp_image.exe", *map(str, arguments)], encoding="utf8")
        return json.loads(output.strip().splitlines()[-1])

    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        if source.suffix.lower() == ".ser":
            run("extract-frame", source, work / "frame.fits", "number", args.frame)
            source = work / "frame.fits"
        run("preview", source, work / "source.png", "native", 1)
        params = ["utc", args.utc] if args.utc else []
        geometry = run("disk-calibration", source, work / "result.fits", "target", "Jupiter", "grid", 30, *params)["geometry"]
        with Image.open(work / "source.png") as raster:
            image = np.asarray(raster.convert("L"), dtype=float) / 255
        axis = geometry["north_clockwise_deg"]
        reference = belt_direction(image)
        difference = abs((axis - reference + 90) % 180 - 90)
        residual = limb_error(image, geometry)
        print(json.dumps(dict(reference_deg=reference, measured_deg=axis, difference_deg=difference,
                              median_limb_error_px=residual, axis_source=geometry.get("axis_source"))))
        if geometry.get("axis_source") != "cloud-belts" or difference > 2 or residual > 2:
            raise SystemExit(1)


if __name__ == "__main__":
    main()

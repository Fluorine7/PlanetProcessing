"""Native worker regression for linked PSF sources, local masks, and disk geometry."""
import array
import json
from pathlib import Path
import subprocess
import sys
import tempfile

engine, capture = map(Path, sys.argv[1:3])


def pixels(path):
    with path.open("rb") as f:
        values = {}
        while True:
            block = f.read(2880)
            assert len(block) == 2880, path
            cards = [block[i:i+80].decode("ascii") for i in range(0, 2880, 80)]
            for card in cards:
                if card.startswith("END "):
                    break
                if card[8:10] == "= ":
                    values[card[:8].strip()] = card[10:].split("/")[0].strip()
            else:
                continue
            break
        assert values["BITPIX"] == "-32"
        shape = [int(values["NAXIS"+str(i+1)]) for i in range(int(values["NAXIS"]))]
        count = 1
        for n in shape:
            count *= n
        a = array.array("f", f.read(count*4))
        if sys.byteorder == "little":
            a.byteswap()
        return shape, a


with tempfile.TemporaryDirectory() as root:
    root = Path(root)

    def run(op, source, name, **params):
        dest = root/(name+".fits")
        args = [str(engine), op, str(source), str(dest)]
        for key, value in params.items():
            args.extend([key.replace("_", "-"), str(value)])
        subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
        return dest

    image = run("crop", capture, "frame-0001", crop_x=84, crop_y=81, crop_width=80, crop_height=80)
    shape, original = pixels(image)
    assert shape == [80, 80, 3]
    for op in ("rl", "local-enhance"):
        def result(mm, **extra):
            return pixels(run(op, image, op+str(mm), psf_source="diffraction", aperture=mm,
                              radius=5, iterations=2, gain=0, **extra))[1]
        a, b = result(125), result(400)
        changed = sum(x != y for x, y in zip(a, b))
        assert len(a) == len(b) == 19200 and changed > 18000
        print(op, "125/400 mm, 11x11 kernel:", changed, "/ 19200 changed")
        kernel = run("panel-psf", image, "kernel"+op, aperture=125, radius=5)
        custom = pixels(run(op, image, "custom"+op, psf_source="file", psf_file=kernel, iterations=2, gain=0))[1]
        assert custom == a
        if op == "local-enhance":
            masked = result(250, shape="控制点", point_x=40, point_y=40, point_radius=10, feather=4)
            inside = 0
            for i, (u, v) in enumerate(zip(original, masked)):
                x, y = i % 80, 79 - (i // 80) % 80
                if (x-40)**2+(y-40)**2 >= 100:
                    assert u == v
                elif u != v:
                    inside += 1
            assert inside > 600
            print("Control point: changed", inside, "inside; unchanged outside circle")
    invalid = subprocess.run([str(engine),"rl",str(image),str(root/"invalid.fits"),"psf-source","file","psf-file",str(image)], capture_output=True)
    assert invalid.returncode and not (root/"invalid.fits").exists()

    native = run("panel-psf", image, "forward-kernel", aperture=125, radius=5)
    forward = pixels(run("panel-psf-apply",image,"conv-generated",psf_source="diffraction",aperture=125,radius=5))
    assert forward == pixels(run("panel-psf-apply",image,"conv-file",psf_file=native))
    assert forward[0] == shape and forward[1] != original
    gaussian = pixels(run("rl", image, "gaussian", psf_source="gaussian", psf=1.5, iterations=2))
    assert gaussian[0] == shape and gaussian[1] != original and gaussian[1] != a
    record = dict(arcsec_per_px=.28,width=80,height=80,cx=39.5,cy=39.5,equatorial_radius_px=34,apparent_polar_radius_px=31,north_clockwise_deg=12)
    (root/"derotation.json").write_text(json.dumps(dict(format="planetprocessing-planet-windows/1",
        frames=[dict(file=image.name,reference_frame=1)],calibrations=[record])))
    direct = pixels(run("wavelet", image, "protected", limb_protection=8))[1]
    moved = run("convert", image, "converted")
    assert pixels(moved)[1] == original
    forwarded = pixels(run("wavelet", moved, "forwarded", limb_protection=8))[1]
    off = pixels(run("wavelet", image, "off", limb_protection=0))[1]
    assert direct == forwarded
    different = sum(a != b for a,b in zip(direct,off))
    assert different > 1000
    print("Limb protection: convert + wavelet identical to direct;", different, "samples differ from off")
    scaled = run("menu-resize", moved, "double", scale=200)
    metadata = json.loads(Path(str(scaled)+".disk-context.json").read_text())
    assert metadata["arcsec_per_px"] == .14
    binned = run("menu-bin", image, "binned", factor=2)
    assert json.loads(Path(str(binned)+".disk-context.json").read_text())["arcsec_per_px"] == .56
    assert metadata["width"] == 160 and abs(metadata["cx"]-79.5)<.001

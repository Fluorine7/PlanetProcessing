"""Per-operation checks on real SharpCap archive pixels; results stay in a fresh job directory."""
import argparse
import json
from pathlib import Path
import struct
import subprocess
import time
import uuid

import numpy as np
from archive_regression import fits_data

def verify(release, archive, destination, originals, measurement=None, astro_exe=None, reg_exe=None):
    root=destination.resolve()/uuid.uuid4().hex
    root.mkdir(parents=True)
    report=[]
    jupiter=next((archive/"Jup/070126/AS_P60").glob("*.tif"))
    saturn=next((archive/"Sat/090126/AS_P20").glob("*.tif"))
    moon=next((archive/"Moon/010426/AS_P50").glob("*.tif"))
    src_ser=next((archive/"Jup/181126/pipp_20261119_053101").glob("*.ser"))
    session=next(src_ser.parent.glob("AS_P20/*.as3"))
    def run(exe,*args):
        process=subprocess.run([str(release/(exe+".exe")),*map(str,args)],capture_output=True,timeout=240)
        if process.returncode:raise RuntimeError(f"{args[0]}: {process.stderr.decode('utf8','replace')[-700:]}")
        return {} if exe=="sms_cli" else json.loads(process.stdout)
    def check(name,source,args,action):
        start=time.monotonic()
        try:
            action()
            row=dict(tool=name,source=str(source),parameters=args,passed=True,seconds=round(time.monotonic()-start,3))
        except Exception as ex:
            row=dict(tool=name,source=str(source),parameters=args,passed=False,error=str(ex))
        report.append(row)
        (root/"checks.json").write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding="utf8")
        print(name, "PASS" if row["passed"] else row["error"],flush=True)
    def read(path):
        return fits_data(path)[1]
    def convert(image,name):
        path=root/(name+".fits");run("pp_image","convert",image,path);return read(path)
    a=convert(jupiter,"jupiter");b=convert(saturn,"saturn")
    region=root/"lunar.fits";run("pp_image","crop",moon,region,"crop-x",2200,"crop-y",2300,"crop-width",127,"crop-height",131)
    lunar=read(region)
    def eq(a,b,tol=1e-6):
        np.testing.assert_allclose(a,b,rtol=1e-5,atol=tol)
    def native(op,src,args,reference):
        def compute():
            out=root/(op+".fits")
            run("pp_image",op,src,out,*args)
            arr=read(out);assert np.isfinite(arr).all()
            reference(arr)
        check(op,src,args,compute)
    native("menu-orient",jupiter,["orientation","右转 90°"],lambda v:eq(v,np.rot90(a,-1,axes=(1,2)),0))
    native("menu-bin",region,["factor",3,"mode","求和"],lambda v:eq(v,lunar[:,:129,:126].reshape(1,43,3,42,3).sum((2,4))))
    native("menu-resize",saturn,["scale",200],lambda v:eq(v[:,1:-1:2,1:-1:2],.5625*b[:,:-1,:-1]+.1875*b[:,1:,:-1]+.1875*b[:,:-1,1:]+.0625*b[:,1:,1:]))
    native("menu-translate",jupiter,["x",3,"y",-2],lambda v:eq(v[:,:-2,3:],a[:,2:,:-3],0))
    native("menu-rotate",region,["angle",180],lambda v:eq(v[:,2:-2,2:-2],lunar[:,::-1,::-1][:,2:-2,2:-2],.00003))
    def gaussian(data,sigma):
        r=int(np.ceil(3*sigma));x=np.arange(-r,r+1);k=np.exp(-x*x/(2*sigma**2));k/=k.sum()
        out=data.astype(float)
        for axis in (1,2):
            pad=[(0,0)]*3;pad[axis]=(r,r)
            out=np.apply_along_axis(lambda row:np.convolve(row,k,"valid"),axis,np.pad(out,pad,mode="edge"))
        return out
    native("menu-gaussian",region,["sigma",1.2],lambda v:eq(v,gaussian(lunar,1.2)))
    patch=np.lib.stride_tricks.sliding_window_view(np.pad(lunar,((0,0),(1,1),(1,1)),mode="edge"),(3,3),axis=(1,2))
    med=np.median(patch,axis=(-1,-2))
    native("menu-median",region,["radius",1],lambda v:eq(v,med,0))
    native("menu-impulse",region,["threshold",.015],lambda v:eq(v,np.where(abs(lunar-med)>.015,med,lunar),0))
    native("menu-vancittert",region,["iterations",1,"sigma",1.2,"relax",.6],lambda v:eq(v,lunar+.6*(lunar-gaussian(lunar,1.2))))
    native("menu-invert",saturn,[],lambda v:eq(v,1-b,0))
    native("menu-gamma",saturn,["gain",1.2,"offset",-.1,"gamma",2],lambda v:eq(v,1.2*np.sqrt(b)-.1))
    native("menu-rgb-gain",jupiter,["red",1.15,"blue",.8],lambda v:eq(v,a*np.array([1.15,1,.8])[:,None,None]))
    lum=.2126*b[0]+.7152*b[1]+.0722*b[2]
    native("menu-saturation",saturn,["saturation",1.4],lambda v:eq(v,lum+1.4*(b-lum)))
    native("menu-threshold",region,["cutoff",.2],lambda v:eq(v,(lunar>=.2).astype(float),0))
    if measurement:
        def verify_time():
            import xml.etree.ElementTree as ET
            from datetime import datetime, timezone
            side=ET.parse(measurement).find("ImageMeasurementSettings")
            image=Path(side.findtext("FileName"))
            out=root/"measurement.fits"
            run("pp_image","wj-measurement-time",image,out,"measurement",measurement)
            hdr,arr=fits_data(out);eq(arr,convert(image,"measurement-source"),0)
            stamp=hdr["DATE-AVG"].decode().strip("' ")
            d=datetime.fromisoformat(stamp).replace(tzinfo=timezone.utc)
            assert abs(d.timestamp()-(float(side.findtext("JulianDateUT"))-2440587.5)*86400)<.001
        check("wj-measurement-time",measurement,[],verify_time)
    if originals:
        series=root/"recording.ser"
        run("sms_cli","export-ser",src_ser,"--output",series,"--first",2,"--last",25)
        def header(path):
            with open(path,"rb") as f:return struct.unpack_from("<7I",f.read(178),14)
        _,color,_,width,height,bits,frames=header(series)
        # Test rotation and binning on the original, non-square Saturn RGB image sequence too.
        recordings=root/"rgb";recordings.mkdir()
        for k in range(3):
            import shutil
            shutil.copyfile(saturn,recordings/f"{k}.tif")
        rgb_ser=root/"rgb.ser";run("sms_cli","export-ser",recordings,"--output",rgb_ser)
        basefile=root/"pipp-source.fits"
        run("pp_image","extract-frame",rgb_ser,basefile,"number",1)
        base=read(basefile)
        selections=["RGB","R","G","B","RG","RB","GB"]
        for op,args in [("pipp-orient",["rotate","90°"]),("pipp-bin",["factor",2])]+[("pipp-mono",["channels",choice]) for choice in selections]:
            def verify_pipp(op=op,args=args):
                tag=op+("-"+args[-1] if op=="pipp-mono" else "")
                out=root/(tag+".ser");run("pp_image",op,rgb_ser,out,*args);h=header(out)
                w,hgt=b.shape[2],b.shape[1]
                exp=(hgt,w) if op=="pipp-orient" else (w//2,hgt//2) if op=="pipp-bin" else (w,hgt)
                assert h[3:5]==exp and h[6]==3,(h,exp)
                if op=="pipp-mono":assert h[1]==0
                probe=root/(tag+"-frame.fits");run("pp_image","extract-frame",out,probe,"number",1);arr=read(probe)
                assert np.ptp(arr)>.01
                if op=="pipp-mono":
                    channels=["RGB".index(c) for c in args[-1]]
                    weights=np.array([.299,.587,.114])[channels]
                    eq(arr[0],np.average(base[channels],axis=0,weights=weights),2/65535)
                elif op=="pipp-bin":
                    eq(arr,base.reshape(3,hgt//2,2,w//2,2).mean((2,4)),2/65535)
                else:eq(arr,np.rot90(base,-1,axes=(1,2)),2/65535)
            check(op,saturn,args,verify_pipp)
        def as4():
            out=root/"as4-options";params=["session",session,"pct1",25,"pct2",50,"normalize","启用","level",65,"sharpen","启用","raw",20]
            r=run("pp_original","as4-options",series,out,*params)
            assert len(r["products"])==4,r
            for i,path in enumerate(r["products"]):assert np.ptp(convert(path,"as4-"+str(i)))>.01
        check("as4-options",src_ser,["25%","50%","65%","20%"],as4)
        def as4_counts():
            import re
            out=root/"as4-counts"
            params=["session",session,"pct1",0,"pct2",0,"pct3",30,"pct4",80,
                    "frames1",4,"frames2",8,"frames3",12,"frames4",16,
                    "normalize","启用","independent","启用","align-rgb","启用"]
            result=run("pp_original","as4-options",series,out,*params)
            replay=(out/"applied.as3").read_text(encoding="utf-8-sig")
            for slot,n in enumerate([4,8,12,16],1):
                assert re.search(rf"(?m)^\s*_stack_frames_num_{slot}\s+{n}\s*$",replay)
            for key in ("_stack_normalize_stack_independant_rgb","_stack_rgb_align"):
                assert re.search(rf"(?m)^\s*{key}\s+True\s*$",replay)
            assert len(result["products"])==6
            for i,path in enumerate(result["products"]):
                assert np.ptp(convert(path,"counts-"+str(i)))>.01
        check("as4-options",src_ser,["四档帧数","两档比例","独立归一化","RGB 对齐"],as4_counts)
        def pipp_folder():
            out=root/"folder-bin.ser"
            run("pp_image","pipp-bin",recordings,out,"factor",2)
            assert header(out)[6]==3
            frame=root/"folder-bin.fits";run("pp_image","extract-frame",out,frame,"number",1)
            eq(read(frame),read(root/"pipp-bin-frame.fits"),0)
        check("pipp-bin",saturn,["图像目录"],pipp_folder)
        def stack_folder():
            folder=root/"stack-images";folder.mkdir()
            for i in range(12):
                run("pp_image","extract-frame",series,folder/f"frame{i:02}.fits","number",i+1)
            out=root/"as4-folder"
            r=run("pp_original","as4-options",folder,out,"session",session,"pct1",50)
            assert header(out/"sequence.ser")[6]==12
            assert len(r["products"])==1
            assert np.ptp(convert(r["products"][0],"folder-stack"))>.01
        check("as4-options",src_ser,["12 张实拍帧组成的图像目录"],stack_folder)
        seq=root/"translated";seq.mkdir()
        for i,dx in enumerate([0,4,7]):
            run("pp_image","menu-translate",saturn,seq/f"{i}.fits","x",dx)
        def phase():
            r=run("pp_original","imppg-phase",seq,root/"phase","subpixel","关闭")
            files=sorted(Path(r["products"][0]).glob("*"))
            planes=[convert(path,"phase-"+str(i)) for i,path in enumerate(files)]
            assert len(planes)==3
            for im in planes[1:]:eq(im[:,8:-8,8:-8],planes[0][:,8:-8,8:-8],.002)
        check("imppg-phase",saturn,["known offsets",0,4,7],phase)
        for op,args in [("imppg-normal",["low",.07,"high",.82]),("imppg-awb",[]),("imppg-align-rgb",[]),("imppg-rl",["iterations",3]),("imppg-usm",["max",1.65]),("imppg-curve",["x",.5,"y",.65])]:
            def original(op=op,args=args):
                r=run("pp_original",op,saturn,root/op,*args)
                arr=convert(r["products"][0],op+"-read")
                assert arr.shape[0]==3 and np.isfinite(arr).all() and np.ptp(arr)>.01
                if op=="imppg-normal":eq([arr.min(),arr.max()],[.07,.82],.0001)
                if op in ("imppg-curve","imppg-rl","imppg-usm"):assert np.max(abs(arr-b))>.00001
            check(op,saturn,args,original)
        for op,args,variant in [
            ("astro-local",["strength",2],["strength",12]),
            ("astro-hdr",["reveal",12,"range",0,"sat",0],["reveal",30,"range",1500,"sat",20]),
            ("astro-noise",["radius",1,"gain",100,"sat",0],["radius",3,"gain",125,"sat",8]),
            ("astro-motion",["distance",2,"angle",0,"noise",100],["distance",5,"angle",30,"noise",140])]:
            def verify_astro(op=op,args=args,variant=variant):
                planes=[]
                for k,settings in enumerate([args,variant]):
                    job=op+str(k)
                    params=(["exe",astro_exe] if astro_exe else [])+settings
                    receipt=run("pp_original",op,saturn,root/job,*params)
                    arr=convert(receipt["products"][0],job+"-read")
                    assert arr.shape==b.shape and np.isfinite(arr).all() and np.ptp(arr)>.01
                    planes.append(arr)
                assert np.max(abs(planes[0]-planes[1]))>2/65535,"parameter variants produced identical pixels"
            check(op,saturn,[args,variant],verify_astro)
        for op,args in [("astro-local",["strength",0]),("astro-hdr",["reveal",10,"range",0,"sat",0]),
                        ("astro-noise",["radius",0,"sat",0,"gain",100])]:
            def neutral(op=op,args=args):
                params=(["exe",astro_exe] if astro_exe else [])+args
                r=run("pp_original",op,saturn,root/(op+"-neutral"),*params)
                eq(convert(r["products"][0],op+"-neutral-read"),b,2/65535)
            check(op,saturn,args,neutral)
        def verify_registax():
            import configparser
            rendered=[]
            for index,gain in enumerate([0,10]):
                out=root/f"registax-{index}"
                opts=(["exe",reg_exe] if reg_exe else [])+["gain-1",gain,"gain-2",6 if gain else 0,
                    "sharp-1",1.8,"sharp-2",1.2,"enabled-3","关闭","link","独立","scheme","二进尺度"]
                r=run("pp_original","registax-wavelets",saturn,out,*opts)
                cfg=configparser.ConfigParser();cfg.read(out/"applied.rwv",encoding="ascii")
                assert cfg.getint("slider","layer1")==gain*100 and cfg.getint("checkbox","layer3")==0
                arr=convert(r["products"][0],f"registax-read-{index}")
                assert arr.shape==b.shape and np.isfinite(arr).all()
                rendered.append(arr)
            assert np.max(abs(rendered[0]-rendered[1]))>2/255
        check("registax-wavelets",saturn,["一层增益 0 与 10","第三层关闭"],verify_registax)
    print(root,flush=True)
    return all(r["passed"] for r in report)

if __name__=="__main__":
    p=argparse.ArgumentParser()
    for arg in ["release","archive","out"]:p.add_argument("--"+arg,type=Path,required=True)
    p.add_argument("--measurement",type=Path);p.add_argument("--originals",action="store_true")
    p.add_argument("--astro-exe",type=Path)
    p.add_argument("--reg-exe",type=Path)
    a=p.parse_args()
    raise SystemExit(0 if verify(a.release.resolve(),a.archive.resolve(),a.out.resolve(),a.originals,a.measurement,a.astro_exe,a.reg_exe) else 1)

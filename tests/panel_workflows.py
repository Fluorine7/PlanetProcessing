"""Panel integration checks against the installed engines and read-only SharpCap recordings."""
import argparse
import configparser
import json
from pathlib import Path
import re
import struct
import subprocess
import time
import uuid
import numpy as np
from archive_regression import fits_data

def verify(a):
    job=a.out.resolve()/uuid.uuid4().hex
    job.mkdir(parents=True)
    print(job,flush=True)
    rows=[]
    def run(program,*args):
        p=subprocess.run([str((a.release/(program+".exe")).resolve()),*map(str,args)],capture_output=True,timeout=160)
        if p.returncode: raise RuntimeError(str(args[0])+" "+p.stderr.decode("utf8","replace")[-1600:])
        return json.loads(p.stdout) if program!="sms_cli" else {}
    def render(op,src,name,*args):
        path=job/(name+".fits")
        run("pp_image",op,src,path,*args)
        return fits_data(path)[1]
    def check(name,source,fun):
        start=time.monotonic()
        try:
            details=fun() or {}
            row=dict(tool=name,source=str(source),passed=True,details=details)
        except Exception as err:
            row=dict(tool=name,source=str(source),passed=False,error=repr(err))
        row["seconds"]=round(time.monotonic()-start,3)
        print(row,flush=True);rows.append(row)
        (job/"checks.json").write_text(json.dumps(rows,ensure_ascii=False,indent=2),encoding="utf8")
    sat=next((a.archive/"Sat/090126/AS_P20").glob("*.tif"))
    moon=next((a.archive/"Moon/010426/AS_P50").glob("*.tif"))
    src=next((a.archive/"Jup/181126/pipp_20261119_053101").glob("*.ser"))
    session=next(src.parent.glob("AS_P20/*.as3"))
    if a.originals:
        def curve():
            b=render("convert",sat,"orig-curve")
            outs=[]
            for i,pts in enumerate([[[0,0],[1,1]],[[0,.08],[.18,.37],[.48,.64],[.8,.87],[1,.97]]]):
                receipt=run("pp_original","imppg-points",sat,job/f"curve{i}","curve-points",json.dumps(pts))
                outs.append(render("convert",receipt["products"][0],f"im{i}"))
            assert outs[0].shape==b.shape
            np.testing.assert_allclose(outs[0],b,atol=.0001)
            assert outs[1].min()>=.079 and np.max(abs(outs[1]-b))>.1
            return {"points":5,"max_pixel_delta":float(np.max(abs(outs[1]-b)))}
        check("imppg-points",sat,curve)
        def static_usm():
            outs=[]
            for i,amp in enumerate([1,2.5]):
                r=run("pp_original","imppg-fixed-usm",sat,job/f"usm{i}","amount",amp)
                outs.append(render("convert",r["products"][0],f"usm-read{i}"))
            np.testing.assert_allclose(outs[0],fits_data(job/"orig-curve.fits")[1],atol=.0001)
            delta=float(np.max(abs(outs[1]-outs[0])));assert delta>.002
            return {"amounts":[1,2.5],"max_pixel_delta":delta}
        check("imppg-fixed-usm",sat,static_usm)
        def reg():
            planes=[]
            for i in range(2):
                args=(["exe",a.reg_exe.resolve()] if a.reg_exe else [])+["gain-1",8]
                if i==0 and a.rsf: args+=["rsf",a.rsf.resolve()]
                if i: args+=["k13",38,"k22",1]
                out=job/f"reg{i}"
                r=run("pp_original","registax-filter",sat,out,*args)
                cfg=configparser.ConfigParser();cfg.read(out/"applied.rsf")
                if i:assert cfg.getint("TMainForm","Filter31_Value")==38
                planes.append(render("convert",r["products"][0],f"reg-out{i}"))
            d=float(np.max(abs(planes[0]-planes[1])))
            assert d>2/65535,f"Changing kernel produced maximum pixel delta {d}"
            return {"max_pixel_delta":d}
        check("registax-filter",sat,reg)
        series=job/"recording.ser";run("sms_cli","export-ser",src,"--output",series,"--first",2,"--last",25)
        baseline={}
        for op,settings,keys in [
            ("as4-field",["lat",32,"alt",48,"az",90,"first-angle",-4,"last-angle",4,"duration",150],{"rotation_enabled":"True","rotation_first_frame":"-4","rotation_last_frame":"4"}),
            ("as4-prefilter",["vertical-on","启用","vertical",15,"horizontal-on","启用","horizontal",10,"brightness",15],{"pre_processing_vertical_blur":"15","pre_processing_horizontal_blur":"10","pre_processing_brightness_modifier":"15"}),
            ("as4-banding",["rows","启用","columns","启用","fixed","启用","percentile",12,"background",20],{"row_column_calibration_offset_percentile_sampling":"12","row_column_calibration_fixed_background_value":"20"})]:
            def stack():
                folder=job/op
                r=run("pp_original",op,series,folder,"session",session,*settings)
                text=(folder/"applied.as3").read_text(encoding="utf-8-sig")
                for k,v in keys.items():assert re.search(r"(?m)^\s*_experimental_"+k+r"\s+"+v+r"(?:\.0+)?\s*$",text),k
                plane=render("convert",r["products"][0],op+"-read");assert np.isfinite(plane).all() and np.ptp(plane)>.02
                if not baseline:
                    ref=run("pp_original","as4-original",series,job/"base-stack","session",session)
                    baseline["plane"]=render("convert",ref["products"][0],"base-stack-read")
                ref=baseline["plane"]
                delta=float(np.max(abs(ref-plane))) if ref.shape==plane.shape else None
                assert delta is None or delta>1/65535,(op,"no difference from baseline")
                return {"frames":24,"products":len(r["products"]),"baseline_shape":list(ref.shape),"output_shape":list(plane.shape),"max_pixel_delta":delta}
            check(op,src,stack)
        def sigma():
            # With 20% of 24 exposures, a two-sigma outlier may not exist.
            # Repeat one real detector frame, injecting a known bright patch in two frames only.
            with series.open("rb") as f:
                hdr=bytearray(f.read(178));_,colour,_,w,h,bits,_=struct.unpack_from("<7I",hdr,14)
                channels=3 if colour in (100,101) else 1
                assert bits==16
                raw=f.read(2*w*h*channels)
            # AS!4 documents this control as monochrome-only, with drizzle disabled.
            data=np.frombuffer(raw,dtype="<u2").reshape(h,w,channels)[:,:,channels//2].copy()
            raw=data.tobytes();struct.pack_into("<I",hdr,18,0)
            hot=data.copy();hot[h//2-3:h//2+3,w//2-3:w//2+3]=65535
            struct.pack_into("<I",hdr,38,32)
            trial=job/"controlled-sigma.ser"
            with trial.open("wb") as f:
                f.write(hdr)
                for i in range(32):f.write(hot.tobytes() if i in (9,23) else raw)
            local=job/"all-frames.as3"
            cfg=session.read_text(encoding="utf-8-sig")
            for key,val in {"_stack_frames_percentage_1":"100","_stack_normalize_stack":"False","_status_num_cores":"1"}.items():
                cfg=re.sub(r"(?m)^(\s*"+key+r"\s+)[^\r\n]+",lambda m:m[1]+val,cfg)
            local.write_text(cfg,encoding="utf-8-sig")
            planes=[]
            for i,mode in enumerate(["关闭","两次"]):
                folder=job/f"sigma{i}"
                r=run("pp_original","as4-sigma",trial,folder,"session",local,"passes",mode)
                saved=(folder/"applied.as3").read_text(encoding="utf-8-sig")
                assert re.search(r"(?m)^\s*_experimental_sigma_clipping\s+"+str(2*i)+r"\s*$",saved)
                planes.append(render("convert",r["products"][0],f"sigma-read{i}"))
            delta=planes[0]-planes[1]
            peak=float(np.max(delta));assert peak>2/65535,peak
            try:run("pp_original","as4-sigma",series,job/"rgb-sigma","session",session,"passes","两次")
            except RuntimeError as err:assert "单色" in str(err)
            else:raise AssertionError("RGB Sigma silently accepted")
            return {"frames":32,"monochrome":"green plane","contaminated_frames":2,"patch_size_px":6,"stack_percent":100,"maximum_reduction":peak,"rgb_rejected":True}
        check("as4-sigma",src,sigma)
        def automatic():
            folder=job/"auto-ap"
            r=run("pp_original","as4-options",series,folder,"ap-size",48,"pct1",50)
            text=(folder/"applied.as3").read_text(encoding="utf-8-sig")
            aps=re.findall(r"(?m)^\s*ap \d+ \d+ \d+\s*$",text)
            assert aps and r["products"]
            assert np.ptp(render("convert",r["products"][0],"auto-read"))>.02
            return {"ap_count":len(aps),"stack_percent":50}
        check("as4-options",src,automatic)
        def field_geometry():
            folder=job/"geometry-field"
            # On the meridian, follow the parallactic angle of a source due south.
            r=run("pp_original","as4-field",series,folder,"session",session,"lat",35,"alt",50,"az",180,"duration",180,
                "angle-mode","从首帧观测方位计算")
            angle=float(re.search(r"(?m)^\s*_experimental_rotation_last_frame\s+([-.\d]+)",(folder/"applied.as3").read_text(encoding="utf-8-sig"))[1])
            dec=np.deg2rad(-5);hour=180*2*np.pi/86164.0905
            expected=-np.rad2deg(np.arctan2(np.sin(hour),np.tan(np.deg2rad(35))*np.cos(dec)-np.sin(dec)*np.cos(hour)))
            assert abs(angle-expected)<.00002 and r["products"]
            return {"angle_deg":angle,"duration_s":180}
        check("as4-field",src,field_geometry)
        def anchor():
            from PIL import Image
            seq=job/"sequence";seq.mkdir()
            full=np.asarray(Image.open(moon))
            for i,(dx,dy) in enumerate([(0,0),(3,-2),(6,2),(-3,4)]):
                Image.fromarray(full[1900-dy:2284-dy,520-dx:904-dx]).save(seq/f"{i}.tif")
            Image.fromarray(np.zeros((384,384),dtype=np.uint16)).save(seq/"4.tif")
            opts=["x",145,"y",145,"width",64,"height",64]
            out=job/"tracked.ser";res=run("pp_image","pipp-anchor",seq,out,*opts)
            assert res["frames"]==4
            kept=run("pp_image","pipp-anchor",seq,job/"all.ser",*opts,"reject","关闭")
            assert kept["frames"]==5
            frames=[render("extract-frame",out,f"tracked{i}","number",i+1) for i in range(4)]
            offsets=[]
            for frame in frames[1:]:
                error,dy,dx=min((float(np.mean(abs(np.roll(frame,(dy,dx),(1,2))[:,72:-72,72:-72]-frames[0][:,72:-72,72:-72]))),dy,dx) for dy in range(-4,5) for dx in range(-4,5))
                assert error<.0001 and abs(dx)+abs(dy)<=1,(error,dy,dx)
                offsets.append([dx,dy])
            return {"input_shifts":[[0,0],[3,-2],[6,2],[-3,4]],"residual_offsets_px":offsets,"kept_with_reject":4,"kept_without_reject":5}
        check("pipp-anchor",moon,anchor)
        def aoi():
            out=job/"tracked-aoi.ser"
            r=run("pp_image","pipp-aoi",job/"sequence",out,"x",145,"y",145,"width",64,"height",64,"aoi-x",90,"aoi-y",90,"aoi-width",128,"aoi-height",96)
            arr=render("extract-frame",out,"aoi-frame","number",1)
            assert r["frames"]==4 and arr.shape==(1,96,128) and np.ptp(arr)>.01,(r["frames"],arr.shape,float(np.ptp(arr)))
            return {"frames":4,"width":128,"height":96}
        check("pipp-aoi",moon,aoi)
    if not a.originals:
        native_checks(a,job,run,render,check,moon)
    return all(r["passed"] for r in rows)

def native_checks(a,job,run,render,check,moon):
    # Float FITS fixtures preserve the cropped sensor samples without integer quantization.
    def save(name,arr,utc=None):
        path=job/(name+".fits")
        data=np.asarray(arr,dtype=">f4")
        assert data.ndim==2
        cards=[("SIMPLE","T"),("BITPIX",-32),("NAXIS",2),("NAXIS1",data.shape[1]),("NAXIS2",data.shape[0])]
        if utc:cards.append(("DATE-AVG","'"+utc+"'"))
        hdr="".join(f"{k:8}= {v:>20}".ljust(80) for k,v in cards)+"END".ljust(80)
        pixels=data[::-1].tobytes()
        path.write_bytes(hdr.ljust((len(hdr)+2879)//2880*2880).encode("ascii")+pixels+b"\0"*((-len(pixels))%2880))
        return path
    lunar=render("crop",moon,"lunar","crop-x",520,"crop-y",1900,"crop-width",256,"crop-height",256)[0]
    source=job/"lunar.fits"
    def test(op,src,settings,reference):
        def execute():
            plane=render(op,src,op+"-"+uuid.uuid4().hex[:8],*settings)
            assert np.isfinite(plane).all()
            reference(plane)
            return {"settings":{str(k):str(v) for k,v in zip(settings[::2],settings[1::2])},"shape_cyx":list(plane.shape)}
        check(op,src,execute)
    def eq(arr,ref,eps=.00001):np.testing.assert_allclose(arr,ref,atol=eps,rtol=.000005)
    corners=[v for i in range(1,5) for v in ("x"+str(i),3,"y"+str(i),-2)]
    test("panel-perspective",source,corners,lambda x:eq(x[0,:-2,3:],lunar[2:,:-3]))
    def trapezoid(plane):
        # Fit the inverse homography from the four point correspondences.
        design=[];values=[]
        for (x,y),(u,v) in zip([(24,8),(238,2),(254,248),(4,235)],[(0,0),(255,0),(255,255),(0,255)]):
            design.extend([[x,y,1,0,0,0,-x*u,-y*u],[0,0,0,x,y,1,-x*v,-y*v]]);values.extend([u,v])
        matrix=np.append(np.linalg.solve(design,values),1).reshape(3,3)
        for y in range(30,230,13):
            for x in range(35,220,17):
                u,v,z=matrix@[x,y,1];u/=z;v/=z;i=int(u);j=int(v);a=u-i;b=v-j
                expected=(1-b)*((1-a)*lunar[j,i]+a*lunar[j,i+1])+b*((1-a)*lunar[j+1,i]+a*lunar[j+1,i+1])
                eq(plane[0,y,x],expected,.00002)
    test("panel-perspective",source,["x1",24,"y1",8,"x2",-17,"y2",2,"x3",-1,"y3",-7,"x4",4,"y4",-20],trapezoid)
    test("panel-kernel",source,["k22",1,"divisor",2,"offset",.065],lambda x:eq(x[0],lunar/2+.065))
    test("panel-kernel",source,["k22",0,"k13",1],lambda x:eq(x[0],np.pad(lunar,((1,0),(0,1)),mode="edge")[:-1,1:]))
    fft=np.fft.fft2(lunar);mag=np.fft.fftshift(np.log1p(abs(fft)**2))
    test("panel-spectrum",source,[],lambda x:eq(x[0],mag/mag.max(),.00008))
    noisy=lunar+.03*np.sin(2*np.pi*np.arange(256)[None,:]/8)
    noisy_file=save("noise",noisy)
    uy,ux=np.meshgrid(np.fft.fftfreq(256),np.fft.fftfreq(256),indexing="ij")
    d=np.minimum((ux-.125)**2,(ux+.125)**2)+uy**2
    gain=1-np.exp(-d/(2*.008**2));gain[0,0]=1
    test("panel-notch",noisy_file,["band",.008],lambda x:eq(x[0],np.fft.ifft2(np.fft.fft2(noisy)*gain).real,.00002))
    for kernel in ["Bell","B-Spline","Mitchell","Lanczos 3"]:
        def resize(result,mode=kernel):
            assert result.shape==(1,128,128)
            # Independently evaluate a representative separable antialiasing footprint.
            offsets=np.arange(-6,8);d=np.abs((offsets-.5)/2)
            if mode=="Lanczos 3":w=np.where(d<3,np.sinc(d)*np.sinc(d/3),0)
            elif mode=="Bell":w=np.where(d<.5,.75-d*d,np.where(d<1.5,.5*(d-1.5)**2,0))
            else:
                b,c=(1,0) if mode=="B-Spline" else (1/3,1/3)
                w=np.where(d<1,((12-9*b-6*c)*d**3+(-18+12*b+6*c)*d*d+6-2*b)/6,
                    np.where(d<2,((-b-6*c)*d**3+(6*b+30*c)*d**2+(-12*b-48*c)*d+8*b+24*c)/6,0))
            w/=w.sum()
            for y,x in [(0,0),(63,55),(114,127)]:
                patch=lunar[np.ix_(np.clip(2*y+offsets,0,255),np.clip(2*x+offsets,0,255))]
                eq(result[0,y,x],w@patch@w)
        test("panel-resample",source,["scale",50,"kernel",kernel],resize)
    def psf(v):
        assert v.shape==(1,25,25) and v.min()>=0
        eq(v.sum(),1);eq(v,v[:,:,::-1]);eq(v[0],v[0].T);assert np.argmax(v)==312
    test("panel-psf",source,[],psf)
    def diffraction(v):
        # Convergent J1 series at small arguments gives an independent reference.
        def j1(t):
            term=t/2;total=term.copy()
            for n in range(1,24):
                term=term*(-t*t/4)/(n*(n+1));total+=term
            return total
        y,x=np.mgrid[-4:5,-4:5];q=np.pi*.2*np.hypot(x,y)*(.08*np.pi/(180*3600))/(600e-9)
        intensity=np.ones_like(q);nz=q>0;u=q[nz]
        intensity[nz]=(2*(j1(u)-.43*j1(.43*u))/(u*(1-.43**2)))**2
        eq(v[0],intensity/intensity.sum(),1e-7)
    test("panel-psf",source,["aperture",200,"obstruction",.43,"wave",600,"sampling",.08,"radius",4],diffraction)
    arr=np.array([[0,0,0],[0,.25,.75],[0,0,0]])
    test("panel-psf-apply",source,["psf-file",save("asymmetric",arr)],lambda x:eq(x[0],.25*lunar+.75*np.pad(lunar,((0,0),(1,0)),mode="edge")[:,:-1],.00003))
    jup=sorted((a.archive/"Jup/070126/AS_P60").glob("*.tif"))
    base=render("diskmap",jup[0],"jupiter-map","map-width",512)[0]
    def pair(i,shift):
        first=save("map"+str(i),base)
        second=save("later"+str(i),np.roll(base,shift,axis=1))
        fn=job/f"drift{i}.fits"
        r=run("pp_image","drift-pair",first,fn,"second",second,"hours",2,"time-mode","手动间隔","band-deg",10,"search",16,"corr",.75)
        rows=r["drift"]["rows"]
        assert len(rows)>=10
        eq(np.median([row["delta_deg"] for row in rows]),shift*360/512,.03)
        return str(fn)+".drift.json"
    records=[]
    def pairs():
        for i,shift in enumerate([4,-3]):records.append(pair(i,shift))
        return {"known_column_offsets":[4,-3],"interval_hours":2,"map_width":512}
    check("drift-pair",jup[0],pairs)
    def utc_pair():
        f=save("time-a",base,"2026-01-07T15:26:00.000")
        g=save("time-b",np.roll(base,5,axis=1),"2026-01-07T16:56:00.000")
        result=run("pp_image","drift-pair",f,job/"timed.fits","second",g,"band-deg",10)["drift"]
        eq(result["hours"],1.5);eq(np.median([r["degrees_per_day"] for r in result["rows"]]),360*5/512*24/1.5,.35)
        return {"from_fits_hours":result["hours"],"known_shift_columns":5}
    check("drift-pair",jup[0],utc_pair)
    def actual():
        out=job/"observed-drift.fits"
        # Separate captures. A shared approximate central meridian tests registration only.
        r=run("pp_image","drift-pair",jup[0],out,"second",jup[1],"projection","原始盘面","time-mode","手动间隔","hours",2/60,"search",20,"band-deg",10,"map-width",512)
        assert r["drift"]["rows"] and len(r["drift"]["geometry"])==2
        return {"second":str(jup[1]),"bands":len(r["drift"]["rows"]),"interpretation":"registration only; nominal two-minute spacing"}
    check("drift-pair",jup[0],actual)
    def average():
        out=job/"average.fits"
        r=run("pp_image","drift-average",source,out,"report",records[0],"more-records",json.dumps(records[1:]))
        rows=[v for v in r["drift"]["rows"] if v["count"]==2]
        eq(np.median([v["degrees_per_day"] for v in rows]),.5*360/512*12,.35)
        eq(np.median([v["sd"] for v in rows]),7*360/512*12/np.sqrt(2),.35)
        return {"overlap_bands":len(rows)}
    check("drift-average",jup[0],average)
    def chartpixels(x):
        assert x.shape==(3,460,800) and np.mean(x[:,50:390,:]<.8)>.008
    test("drift-chart",job/"average.fits",[],chartpixels)
    def track():
        path=job/"track.fits";r=run("pp_image","drift-track",jup[0],path,"track-points","[[0,358],[3,1],[7,5]]")
        eq(r["drift"]["degrees_per_day"],24);eq([v["residual"] for v in r["drift"]["rows"]],0)
        chartpixels(fits_data(path)[1]);return {"controlled_longitudes":[358,1,5],"degrees_per_day":24}
    check("drift-track",jup[0],track)
    sat=next((a.archive/"Sat/090126/AS_P20").glob("*.tif"));original=render("convert",sat,"saturn")
    def rings():
        plane=original.mean(axis=0);ys,xs=np.nonzero(plane>np.max(plane)*.65)
        cx,cy=int(np.median(xs)),int(np.median(ys));radius=max(3,round(np.percentile(ys,95)-cy))
        params=["cx",cx,"cy",cy,"radius",radius,"ratio",.90,"latitude",15,"pa",0]
        path=job/"rings.fits";record=run("pp_image","saturn-rings",sat,path,*params)["geometry"];out=fits_data(path)[1]
        a=radius*2.27;b=a*np.sin(np.deg2rad(15));eq(record["outer_semiminor_px"],b)
        eq(out[:,cy,cx+round(a)],[.15,1,.85]);eq(out[:,cy+round(b),cx],[.15,1,.85])
        eq(out[:,cy-round(b),cx],original[:,cy-round(b),cx]);eq(out[:,cy,cx],original[:,cy,cx])
        return {"controlled_opening_deg":15,"outer_semimajor_px":a,"outer_semiminor_px":b,"far_arc_occultation":True}
    check("saturn-rings",sat,rings)
    def offset():
        path=job/"satellite.fits";r=run("pp_image","satellite-offset",sat,path,"x1",20,"y1",30,"x2",17,"y2",26,"scale",.2)
        m=r["astrometry"];eq([m[k] for k in ["east_arcsec","north_arcsec","separation_arcsec","position_angle_deg"]],[.6,.8,1,np.degrees(np.arctan2(.6,.8))])
        eq(fits_data(path)[1],original,0)
        return {"input_offsets_px":[-3,-4],"scale_arcsec_per_pixel":.2,"position_angle_deg":m["position_angle_deg"],"separation_arcsec":m["separation_arcsec"]}
    check("satellite-offset",sat,offset)
    def coordinates():
        first=job/"centric.fits";ratio=.9
        val=run("pp_image","latitude-convert",sat,first,"input-lat",-45,"polar-ratio",ratio)["coordinates"]["planetocentric_deg"]
        eq(val,-np.degrees(np.arctan(ratio**2)))
        back=run("pp_image","latitude-convert",first,job/"graphic.fits","input-lat",val,"polar-ratio",ratio,"from","行星地心纬度")["coordinates"]
        eq(back["planetographic_deg"],-45);eq(fits_data(first)[1],original,0)
        return {"planetographic_deg":-45,"polar_ratio":ratio,"planetocentric_deg":val}
    check("latitude-convert",sat,coordinates)
    def distance():
        r=run("pp_image","surface-distance",sat,job/"distance.fits","lon1",357,"lon2",3,"km-radius",60000)["coordinates"]
        eq(r["angular_distance_deg"],6);eq(r["arc_km"],60000*np.deg2rad(6))
        return {"longitude_pair":[357,3],"degrees":6,"arc_km":r["arc_km"]}
    check("surface-distance",sat,distance)
    def preview_chain():
        dest=job/"chart-preview.bmp";steps=job/"preview.json"
        steps.write_text(json.dumps([{"id":"drift-pair","values":{"second":str(job/"later0.fits"),"time-mode":"手动间隔","hours":2,"band-deg":10}},
                                     {"id":"drift-chart","values":{}}],ensure_ascii=False),encoding="utf8")
        r=run("pp_image","preview",job/"map0.fits",dest,"pipeline",steps,"native",1)
        assert (r["width"],r["height"])==(800,460) and dest.exists()
        return {"steps":["drift-pair","drift-chart"],"dimensions":[800,460]}
    check("程序容器漂移图预览",jup[0],preview_chain)
    def invalid():
        cases=[("panel-notch",source,["fx",0,"fy",0]),("panel-perspective",source,["x1",255,"y1",255]),
               ("drift-average",source,["report",records[0],"more-records",json.dumps([records[0]])]),
               ("drift-track",jup[0],["track-points","[[0,15],[0,20]]"]),
               ("satellite-offset",sat,["x1",0,"y1",0,"x2",3,"y2",4,"scale",0])]
        for i,(op,image,params) in enumerate(cases):
            output=job/f"invalid{i}.fits"
            try:run("pp_image",op,image,output,*params)
            except RuntimeError:assert not output.exists()
            else:raise AssertionError("accepted invalid "+op)
        return {"rejected_without_output":[c[0] for c in cases]}
    check("参数错误与重复观测",jup[0],invalid)


if __name__=="__main__":
    p=argparse.ArgumentParser()
    for n in ["release","archive","out"]:p.add_argument("--"+n,type=Path,required=True)
    p.add_argument("--originals",action="store_true")
    p.add_argument("--reg-exe",type=Path);p.add_argument("--rsf",type=Path)
    raise SystemExit(0 if verify(p.parse_args()) else 1)

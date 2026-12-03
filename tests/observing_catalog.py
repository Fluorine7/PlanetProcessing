import json,struct,time,subprocess,uuid,shutil
from pathlib import Path
import numpy as np
from PIL import Image
import argparse
from datetime import datetime,timedelta
import re
from archive_regression import fits_data
cli=argparse.ArgumentParser(description="Exercise the workbench engines on a real 16-bit RGGB planetary recording.")
cli.add_argument("--release",required=True,type=Path)
cli.add_argument("--recording",required=True,type=Path)
cli.add_argument("--output",required=True,type=Path)
cli.add_argument("--winjupos",type=Path,help="Installed original WinJUPOS executable for the atlas ephemeris")
config=cli.parse_args()
out=config.output.resolve();out.mkdir(parents=True,exist_ok=False)
release=config.release.resolve()
records={}
def call(tool,engine,args):
    st=time.perf_counter();p=subprocess.run([str(release/(engine+'.exe')),*map(str,args)],capture_output=True)
    if p.returncode:raise RuntimeError(tool+' '+p.stderr.decode('utf8','replace')[-600:])
    try:d=json.loads(p.stdout)
    except (ValueError,UnicodeDecodeError):d={}
    records[tool]=round((time.perf_counter()-st)*1000);print(tool,records[tool],flush=True);return d
def stack(tool,op,src,dest,*args):return call(tool,'sms_cli',[op,src,'--output',dest,*args])
def image(tool,src,*args):
    dst=out/(tool+'.fits');data=call(tool,'pp_image',[tool,src,dst,*args]);assert dst.is_file() and dst.stat().st_size>=2880;return data
src=config.recording.resolve();seq=out/'16.ser'
stack('range','export-ser',src,seq,'--first',0,'--last',15)
with seq.open('rb') as f:
    head=f.read(178);cfa,endian,w,h,bits,n=struct.unpack_from('<6I',head,18);assert n==16 and cfa==8
    raw=np.fromfile(f,dtype='<u2',count=w*h).reshape(h,w)
mosaic=out/'raw.tif';Image.fromarray(raw).save(mosaic)
a=image('debayer',mosaic);assert a['channels']==3
one=image('extract-frame',seq,'number',1);assert one['width']==w
def pixels(p):
    with p.open('rb') as f:
        f.seek(2880);return np.fromfile(f,dtype='>f4',count=w*h*3)
assert np.max(np.abs(pixels(out/'debayer.fits')-pixels(out/'extract-frame.fits')))<2e-7
for name,val in [('darks',300),('flats',30000)]:
    d=out/name;d.mkdir()
    for n in range(4):
        x=np.full((h,w),val+n,dtype='uint16');x[10,12]=val+5000 if name=='darks' else val+n
        Image.fromarray(x).save(d/(str(n)+'.tif'))
for tool,args in [('dark',[]),('flat',['--dark',out/'dark.tif'])]:
    stack(tool,'make-'+tool,out/(tool+'s'),out/(tool+'.tif'),*args)
    assert Image.open(out/(tool+'.tif')).size==(w,h)
image('hotpixels',out/'dark.tif','sigma',6)
with (out/'hotpixels.fits').open('rb') as f:
    f.seek(2880);mask=np.fromfile(f,dtype='>f4',count=w*h).reshape(h,w)[::-1,:];assert mask[10,12]==1
center=out/'center';call('center','pp_image',['center',seq,center,'width',220,'height',220]);assert len(list(center.glob('*.tif')))==16
stack('best','export-ser',seq,out/'best.ser','--top',5)
with (out/'best.ser').open('rb') as f:f.seek(38);assert struct.unpack('<I',f.read(4))[0]==5
for tool,extra in [('calibrate',['--dark',out/'dark.tif','--flat',out/'flat.tif','--defect-map',out/'hotpixels.fits']),('stabilize',['--stabilized'])]:
    stack(tool,'export-frames',seq,out/tool,*extra);assert len(list((out/tool).glob('*.tif')))==16
stack('analyze','analyze',seq,out/'analyze');assert len(json.loads((out/'analyze/analysis.json').read_text())['frames'])==16
for tool,extra in [('stack',[]),('drizzle',['--drizzle','1.5']),('cfa-drizzle',['--drizzle','1.5','--raw-cfa-drizzle']),('sigma-stack',['--sigma-clip','2']),('fourier',['--method','fourier'])]:
    d=stack(tool,'stack',seq,out/tool,'--target','planet','--percent',50,'--ap-size',48,'--no-png',*extra)
    im=Path(d['outputs'][0]['file']);assert im.exists() and d['outputs'][0]['frames']==8
    assert Image.open(im).width==(round(w*1.5) if 'drizzle' in tool else w)
    if tool=='stack':planet=im
stack('as3','save-as3',seq,out/'planet.as3');assert (out/'planet.as3').stat().st_size>100
for tool in ['wavelet','wiener','rl','unsharp','rgbalign','chroma','stretch','autostf','extract-channel']:image(tool,planet)
geometry=['cx',(w-1)/2,'cy',(h-1)/2,'radius',min(w,h)*.375]
for tool,args in [('diskgrid',[]),('derotate',['minutes',3]),('derotate-rgb',['r-offset',1,'b-offset',-1]),('derotate-stack',[]),('diskmap',['map-width',720])]:
    d=image(tool,seq if tool=='derotate-stack' else planet,*geometry,*args)
    assert d['geometry'] and d['width']==(720 if tool=='diskmap' else w)
for tool,args,name in [('temporal',['--stack','mean','--stack-align','none'],'stack_linear.fits'),('animate',['--format','gif','--mode','none'],'animation.gif')]:
    d=call(tool,'solar_cli',['--input',center,'--export',out/tool,'--hf-strength',0,'--lf-strength',0,*args]);product=Path(d['output'])/name
    assert product.exists() and product.stat().st_size>0
    if tool=='animate':
        with Image.open(product) as im:assert im.n_frames>1
for tool in ['wavelet-layers','rgb-shift']:image(tool,planet)
crop=image('crop',out/'extract-frame.fits','crop-x',19,'crop-y',21,'crop-width',55,'crop-height',39)
assert crop['width']==55 and crop['height']==39
header,region=fits_data(out/'crop.fits');original_header,original=fits_data(out/'extract-frame.fits')
assert np.array_equal(region,original[:,21:60,19:74]) and header['DATE-AVG']==original_header['DATE-AVG']
image('banding',planet,'direction','先横后纵','percentile',5)
speckle=stack('speckle','stack',seq,out/'speckle','--method','speckle','--percent',50,'--ap-size',48,'--no-png','--threads',2)
speckle_record=json.loads(Path(speckle['outputs'][0]['file']).with_suffix('.json').read_bytes())
assert speckle_record['speckle_status']=='applied' and speckle_record['speckle_frames']>=2
samples=out/'sky.csv'
samples.write_text('\n'.join(f'{x},{y},8' for x,y in [(12,12),(w-13,12),(12,h-13),(w-13,h-13)])+'\n',encoding='ascii')
fit=image('background-plane',planet,'samples',samples)['background']
assert len(fit['channels'])==3 and len(fit['samples'])==4
diff=image('difference',out/'wavelet-layers.fits','reference',planet,'difference-mode','带符号残差')['difference']
assert len(diff['channels'])==3 and max(c['rms'] for c in diff['channels'])>0
channels=[]
for channel in ['红','绿','蓝']:
    name=out/(channel+'.fits');p=subprocess.run([str(release/'pp_image.exe'),'extract-channel',str(planet),str(name),'channel',channel],capture_output=True)
    assert p.returncode==0 and name.exists();channels.append(name)
image('register',channels[0],'reference',channels[1])
image('rgb-combine',channels[0],'green',channels[1],'blue',channels[2],'registration','平移到绿色')
image('lrgb',planet,'luma',channels[1],'registration','平移到 RGB')
variants=stack('multi-stack','stack',seq,out/'variants','--target','planet','--percent','12.5,25,50','--threads',2,'--no-png')
assert [r['frames'] for r in variants['outputs']]==[2,4,8]
replay=call('as3-stack','sms_cli',['stack',seq,'--as3',out/'planet.as3','--output',out/'as3-stack','--fits','--no-tiff','--no-png','--threads',2])
assert replay['outputs'] and all(Path(r['file']).suffix=='.fits' for r in replay['outputs'])
ranking=out/'analyze/analysis.pprank';ranked=out/'ranked.ser'
call('ranked-export','pp_image',['ranked-export',seq,ranked,'ranking',ranking,'top',5])
assert ranked.read_bytes()==(out/'best.ser').read_bytes()
plan=out/'segments.ppsegments';result=call('segment-plan','pp_image',['segment-plan',seq,plan,'seconds',.01,'fps',100])
assert result['segments']==16
seg=call('segment-export','pp_image',['segment-export',seq,out/'parts','plan',plan,'segment-first',2,'segment-last',4]);assert seg['frames']==3 and seg['segments']==3
views=out/'atlas-observations';views.mkdir()
times=[]
for frame in [1,8,16]:
    file=views/(f'{frame:02d}.fits')
    result=subprocess.run([str(release/'pp_image.exe'),'extract-frame',str(seq),str(file),'number',str(frame)],capture_output=True)
    assert result.returncode==0
    times.append(datetime.fromisoformat(fits_data(file)[0]['DATE-AVG'].decode().strip("' ")))
start=min(times).replace(second=0,microsecond=0)-timedelta(minutes=1);end=max(times)+timedelta(minutes=2)
table=out/'map-ephemeris.csv';rows=['utc,body,cm_iii_deg'];epoch=start
while epoch<=end:
    cm=180.
    if config.winjupos:
        path=config.winjupos.resolve()
        proc=subprocess.run([str(path),'Jupiter','/GetCM:'+epoch.strftime('%Y-%m-%d_%H:%M:%S')],cwd=path.parent,capture_output=True,timeout=30)
        assert proc.returncode==0
        cm=float(re.search(rb'CM III\s*=\s*([-.\d]+)',proc.stdout).group(1))
    rows.append(f'{epoch.isoformat()}Z,Jupiter,{cm}');epoch+=timedelta(minutes=1)
table.write_text('\n'.join(rows)+'\n',encoding='ascii')
atlas=call('disk-atlas','pp_image',['disk-atlas',views,out/'atlas','ephemeris',table,'map-width',360,*geometry])
assert atlas['frames']==3 and 0<atlas['covered_fraction']<1 and fits_data(Path(atlas['coverage']))[1].max()==1
assert len(records)==49,sorted(records)
(out/'catalog.json').write_text(json.dumps({'source':str(src),'frames':16,'calibration':'controlled dark/flat fixtures','ephemeris':'official WinJUPOS' if config.winjupos else 'constant CM fixture','elapsed_ms':records},ensure_ascii=False,indent=2),encoding='utf8')

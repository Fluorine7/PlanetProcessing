"""Build the offline menu and parameter comparison from the installed programs and their UI metadata."""
import argparse
import ast
from collections import Counter
import configparser
import json
from pathlib import Path
import re
import xml.etree.ElementTree as ET
from delphi_forms import forms

def clean(value):
    return " ".join(re.sub(r"&(?=\w)", "", str(value or "").replace("&&","&")).split())

def inventory(a):
    rows=[]
    def add(app,group,key,label,kind,detail="",route="",state="待核实独立入口",proof="读取原版定义"):
        rows.append((app,clean(group),clean(key),clean(label) or key,kind,detail,state,route,proof))
    asa,reg,wj,astro,im,pipp="AutoStakkert! 4.0.13","RegiStax 6","WinJUPOS 12.5.1","AstroSurface X3","ImPPG 2.1.0","PIPP 2.5.9"
    def load(name):
        return json.loads((a.data/name).read_text(encoding="utf8"))
    astro_related={"levels and gamma":"中间调拉伸","white balance":"ImPPG 原版自动白平衡","gamma - offset - gain":"伽马、增益与偏置",
        "gain rgb channels":"RGB 通道增益","color saturation":"色彩饱和度","invert levels":"反转亮度","gaussian filter":"高斯平滑",
        "median filter":"中值滤波","impulse noise":"脉冲噪声剔除","deconvolution van cittert":"Van Cittert 反卷积",
        "deconvolution wiener":"Wiener 反卷积","deconvolution richardson-lucy":"Richardson–Lucy 反卷积","translate":"图像平移",
        "rotate":"绕图心旋转","crop":"精确裁切","resize : factor":"按比例缩放图像","binning or mean":"图像合像素","threshold":"亮度阈值蒙版"}
    exact={"contrast : local contrast":"AstroSurface 原版局部对比度","contrast : hdr":"AstroSurface 原版 HDR 对比度",
           "contrast : equalize histogram":"AstroSurface 原版直方图均衡","hue and saturation":"AstroSurface 原版色相、饱和度与明度",
           "color noise":"AstroSurface 原版色彩降噪","motion blur reducer":"AstroSurface 原版运动模糊校正"}
    dialogs={}
    for path in sorted(a.data.glob("astro-fields*.json")):
        entries=load(path.name)
        for r in entries if isinstance(entries,list) else [entries]:
            key=r["path"],r["name"]
            if len(r.get("fields",[]))>=len(dialogs.get(key,{}).get("fields",[])):dialogs[key]=r
    astro_related.update({"split rgb to files":"提取颜色通道","align rgb channels":"RGB 通道对齐",
        "l + color --> rgb":"LRGB 亮度合成","make a dark":"制作主暗场","make a flat":"制作主平场",
        "statistics":"像素统计","histogram ( right click )":"像素统计"})
    for item in load("astro-all.json"):
        title=item["name"];group=item["path"];k=clean(title).lower()
        route=exact.get(k,astro_related.get(k,""))
        state="原版独立程序" if k in exact else "工作台有对应功能" if route else "界面或文件操作" if group in ("Files","Menu","About") else "待核实独立入口"
        if k in ("perspective","fourier : periodic-noise reduction","kernel psf generate"):
            route={"perspective":"四角透视校正","fourier : periodic-noise reduction":"傅里叶周期噪声抑制","kernel psf generate":"生成环形光瞳衍射 PSF"}[k];state="工作台独立实现"
        pixel_tools={"increase working area":"扩展图像画布","algebraic operations":"图像代数运算",
                     "swap channels":"交换 RGB 通道","resize : w x h":"按宽高重采样","resize : duplicate pixels":"按宽高重采样 · 最近邻（复制像素）"}
        if k in pixel_tools:route=pixel_tools[k];state="工作台独立实现"
        if k=="clone stamp ( cosmetic )":route="定点克隆图章 · 在共享预览选取样中心和目标";state="工作台部分实现"
        if k=="curve : slice intensity":route="两点间强度剖面";state="工作台独立实现"
        panel=dialogs.get((group,title),{})
        add(astro,group,"",title,"菜单","",route,state,"实拍运行" if k in exact else "已打开原版面板" if panel.get("fields") else "读取菜单")
        if not panel.get("opened"):continue
        for f in panel["fields"]:
            typ=f["type"];label=clean(f.get("name"))
            if not label or len(label)>110 or typ not in ("Spinner","Slider","CheckBox","RadioButton","ComboBox","Button","Edit","Group"):continue
            detail="范围 {} … {}，读值 {}".format(f["min"],f["max"],f["value"]) if "min" in f else ""
            connected=k in exact and typ=="Spinner"
            add(astro,group+" / "+title,"",label,typ,detail,route,"原版参数已接入" if connected else "原版面板控件","读取实际控件")
    for r in load("pipp.json"):
        if r["type"] in ("UpDownButtons","UpDownEdit","ProgressBar","Form1"):continue
        group=r["path"];key=r["name"];route=""
        if key in ("binningCB","binning_calculationCB"):route="PIPP 原版序列合像素"
        if key in ("convmonoCB","conv_mono_comboBox"):route="PIPP 原版序列转单色"
        if key in ("rotationCB","flip_xCB","flip_yCB"):route="PIPP 原版序列翻转与旋转"
        if key in ("input_gainNUD","gammaNUD"):route="PIPP 原版序列增益与伽马"
        if key in ("resize_framesCB","resize_widthNUD","resize_heightNUD","resize_keep_aspect_ratioCB"):route="PIPP 原版序列宽高缩放"
        if key in ("hs_white_pointCB","hs_white_pointNUD","hs_black_pointCB","rgbhistoCB"):route="PIPP 原版序列直方图拉伸"
        if key in ("minsizeNUD","overexposedNUD","overexposedCB","thresholdNUD","autothresholdCB","centreplanetCB","cropwidthNUD","cropheightNUD"):
            route="PIPP 原版盘面检测与过曝剔帧"
        detail=" / ".join(r.get("choices",[]))
        if "Minimum" in r:detail=f"范围 {r['Minimum']} … {r['Maximum']}，步长 {r.get('Increment','')}，读值 {r.get('Value','')}"
        if "Checked" in r:detail="勾选 "+str(r["Checked"])
        if r.get("choices") and r.get("SelectedIndex",-1)>=0:detail+="；当前 "+str(r["choices"][r["SelectedIndex"]])
        status="原版独立程序" if route else "待核实独立入口"
        if key.startswith("afb_") or key in ("enableSurfaceTrackingCB","anchor_feature_boxGB","surface_stabiliseGB","enablestabilisationCB"):
            route="PIPP 原版地表锚点跟踪";status="原版独立程序"
        if key.startswith("aoi_"):route="PIPP 原版跟踪兴趣区裁切";status="原版独立程序"
        add(pipp,group,key,r["text"] or key,r["type"],detail,route,status,"读取原控件")
    def delphi(exe,app):
        def walk(n,parents):
            cls,key,props,children=n;label=clean(props.get("Caption") or captions.get(key) or props.get("Text") or key)
            group=" / ".join(parents);route="";state="待核实独立入口"
            if re.search("MenuItem|SpTBXItem|SubmenuItem|ComboBox|Radio|CheckBox|SpinEdit|TrackBar|Button|Toggle|Edit$|UpDown|ColorBox|ListBox|DateTimePicker",cls,re.I) and "Separator" not in cls and label!="-":
                detail=[k+"="+str(props[k]) for k in ("MinValue","MaxValue","Min","Max","Increment","Frequency","Value","Position","ItemIndex","Checked","ShortCut") if k in props]
                options=props.get("Items.Strings",[])
                if options and all(isinstance(x,str) for x in options):detail.append(" / ".join(clean(x) for x in options))
                if props.get("Hint"):detail.append(clean(props["Hint"]))
                if app==asa and key in ("checkNormBrightnessStack","udStackBrightness2"):
                    state="原版参数已接入";route="AS!4 原版多档叠加与归一化"
                if app==reg and (key in ("Waveletscheme","ConvolveMethod","LinkLayers1") or re.fullmatch("ShowLayer[1-6]|Layer[1-6]Slider|(Gauss|Blur)Layer[1-6]",key,re.I) or re.search("linked wavelet|waveletscheme|initial layer|load scheme|save scheme",label,re.I)):
                    state="原版或预设入口";route="RegiStax 原版六层小波参数"
                if app==reg and (key in ("SaveFilter","Loadfilter","ResizeFilters") or re.fullmatch("Filter[0-4][0-4]",key)):
                    state="工作台独立实现" if key=="ResizeFilters" else "原版参数已接入"
                    route="重采样滤镜缩放" if key=="ResizeFilters" else "RegiStax 原版自定义小波滤波核"
                if app==asa:
                    if key in ("checkDrizzleNone","checkDrizzle15","checkDrizzle30","checkResample20"):
                        route="AS!4 原版 Drizzle 与重采样";state="原版参数已接入"
                    if key in ("checkAutoQuality","udGradient2","radLocalQuality","radGlobalQuality"):
                        route="AS!4 原版估质设置与叠加";state="原版参数已接入"
                    if key in ("trackRefCount","checkRestack","editRefCount","radRefAuto","radRefManual","udReferenceMidpointPercentage"):
                        route="AS!4 原版参考帧构建";state="原版参数已接入"
                    for keys,tool in [
                        (("obs_lat","obj_alt","obj_az","rec_dur","rot_first","rot_last","checkActive","btnApplyRotation"),"AS!4 原版地平式视场去旋转"),
                        (("checkVerticalBlur","checkHorizontalBlur","checkOnlyHorizontalQuality","udBlur","udBlurMultiplier"),"AS!4 原版配准预滤波"),
                        (("checkSigmaOne","checkSigmaTwo","checkSigmaNone"),"AS!4 原版 Sigma 剔除叠加"),
                        (("udRowColScaling","udRowColPercentile"),"AS!4 原版行列背景标定")]:
                        if key in keys and "formAltAz" in group:route=tool;state="原版参数已接入"
                if app==reg and key in ("LovalSpin","Hivalspin","HistoChannel","GammaHisto","ImageSizeX","ImageSizey","MaintainAspect","ResizeFilters"):
                    route="分通道直方图黑白点与伽马" if key in ("LovalSpin","Hivalspin","HistoChannel","GammaHisto") else "按宽高重采样"
                    state="工作台独立实现"
                if app==wj:
                    for token,action in [("DeRotationOfImages","图像去自转"),("DeRotationOfRGBFrames","RGB 去自转"),("DeRotationOfVideoStreams","视频去自转"),("ImageMeasurements","图像测量"),("ExecuteMacro","执行宏")]:
                        if token in group:route="WinJUPOS 原版 · "+action;state="原版面板控件";break
                if label.lower() in ("ok","cancel","help","close","exit","open","save","apply","reset"):state="界面或文件操作"
                add(app,group,key,label,cls,"，".join(detail),route,state)
            if not parents or re.search("GroupBox|TabSheet|DockablePanel|MainMenu|PopupMenu",cls) or ("Menu" in cls and children):
                parents=parents+[key if not parents else label[:65]]
            for ch in children:walk(ch,parents)
        def labels(node):
            _,_,props,children=node
            if props.get("FocusControl") and props.get("Caption"):captions[props["FocusControl"]]=props["Caption"]
            for child in children:labels(child)
        for form in forms(exe):
            captions={}
            labels(form)
            walk(form,[])
    delphi(a.as4,asa);delphi(a.reg,reg)
    wjroot=a.project/"local-tools/WinJUPOS-12.5.1"
    delphi(next(wjroot.glob("*.exe")),wj)
    settings=False
    for line in a.session.read_text(encoding="utf-8-sig",errors="replace").splitlines():
        if line.strip()=="Settings":settings=True;continue
        if settings and line and not line[0].isspace():break
        m=re.match(r"\s*(_\w+)\s*(.*?)\s*$",line)
        if not settings or not m:continue
        k,v=m.groups();custom=re.fullmatch(r"_stack_(frames_(percentage|num)_[1-4]|normalize_stack(_independant_rgb|_percentage)?|sharpened(_raw_blend)?|rgb_align)",k)
        if re.search(r"[:\\/]",v) and len(v)>12:v="本机会话路径或模板"
        managed=k in ("_working_directory","_file_id") or k.startswith("_stack_send_to_")
        panel=next((tool for prefix,tool in [("_experimental_rotation_","AS!4 原版地平式视场去旋转"),("_experimental_pre_processing_","AS!4 原版配准预滤波"),("_experimental_sigma_clipping","AS!4 原版 Sigma 剔除叠加"),("_experimental_row_column_calibration_","AS!4 原版行列背景标定")] if k.startswith(prefix)),"")
        if k in ("_menu_image_calibration_row_noise","_menu_image_calibration_column_noise","_menu_image_calibration_new_background"):panel="AS!4 原版行列背景标定"
        if k in ("_quality_auto","_quality_gradient_noise_robust","_quality_gradient_local"):panel="AS!4 原版估质设置与叠加"
        if k=="_advanced_drizzle_resample":panel="AS!4 原版 Drizzle 与重采样"
        if k in ("_reference_size_auto","_reference_size_manual","_reference_num_frames","_reference_midpoint_percentage","_reference_last_stack"):panel="AS!4 原版参考帧构建"
        add(asa,"原版 .as3 / Settings",k,k,"会话键","实拍会话值 "+v,panel or ("AS!4 原版多档叠加与归一化" if custom else "AS!4 原版会话叠加"),"任务目录与输出由工作台设置" if managed else "原版参数已接入" if custom or panel else "随原版会话传递")
    cfg=configparser.ConfigParser();cfg.optionxform=str;cfg.read(next(a.reg.parent.glob("*.rwv")),encoding="ascii")
    for section in cfg.sections():
        for key,val in cfg.items(section):add(reg,"RWV / "+section,key,key,"预设键","样本值 "+val,"RegiStax 原版六层小波参数","原版参数已接入")
    lang=wjroot/"_lang";zh={i.get("id"):i.get("text") for i in ET.parse(lang/"WinJUPOS_Chinese_simplified.xml").findall(".//item")}
    for i in ET.parse(lang/"WinJUPOS_English.xml").findall(".//item"):
        k=i.get("id","");v=clean(i.get("text",""));menu="MainMenu" in k
        if not menu and (not k.startswith(("_Dlg","_Dialog")) or len(v)>100 or "%" in v or "?" in v):continue
        modules={"_PDMainMenu10":"WinJUPOS 原版 · 图像测量","_PDMainMenu02a":"WinJUPOS 原版 · 图像去自转",
                 "_PDMainMenu02":"WinJUPOS 原版 · RGB 去自转","_PDMainMenu02b":"WinJUPOS 原版 · 视频去自转",
                 "_PDMainMenu00":"WinJUPOS 星历与观测高度","_PDMainMenu01":"多时刻行星地图拼接","_MainMenuMakro":"WinJUPOS 原版 · 执行宏"}
        route=modules.get(k,"");state="工作台有对应功能" if route else "原版菜单" if menu else "原版界面标签"
        if k=="_PDMainMenu70":route="六角度线偏振测量 · 已配准单色图，输入六个检偏角";state="工作台部分实现"
        if k=="_PDMainMenu53":route="经度漂移、风速与恒星周期换算";state="工作台独立实现"
        if k in ("_PDMainMenu56","_PDMainMenu58","_PDMainMenu59","_PDMainMenu59a"):
            route={"_PDMainMenu56":"特征经度随时间变化图","_PDMainMenu58":"图像对分纬带经度漂移","_PDMainMenu59":"多次观测经度漂移平均","_PDMainMenu59a":"绘制经度漂移纬度图"}[k];state="工作台独立实现"
        if k in ("_PDMainMenu06","_PDMainMenu08"):
            route="行星地理纬度与地心纬度换算" if k=="_PDMainMenu06" else "经纬度两点球面距离";state="工作台独立实现"
        add(wj,"主菜单" if menu else k.rsplit("_",1)[0],k,v,"菜单" if menu else "对话框标签",clean(zh.get(k,"")),route,state)
    src=(a.imppg/"src/main_window.cpp").read_text(encoding="utf8")
    for exp in re.findall(r"menu\w*->Append\w*\s*\(.*?\);",src,re.S):
        found=re.search(r'_\(\s*L?"([^"]+)',exp);ident=re.search(r"\(\s*(\w+)",exp)
        key=ident.group(1) if ident else "";label=found.group(1) if found else key
        if not label:continue
        routes={"Load processing settings...":"ImPPG 原版 Lua / XML 处理","Run script...":"ImPPG 原版 Lua / XML 处理",
                "Normalize brightness levels...":"ImPPG 原版亮度归一化","Tone curve":"ImPPG 原版色调曲线",
                "Zoom in":"图像窗口放大","Zoom out":"图像窗口缩小","Fit image in window":"图像窗口适配大小"}
        add(im,exp.split("->")[0],key,label,"菜单","",routes.get(label,""),"工作台有对应功能" if label in routes else "原版菜单","同版源码")
    for entry in (a.imppg/"lang/de/imppg.po").read_text(encoding="utf8").split("\n\n"):
        m=re.search(r'^msgid (".*"(?:\n".*")*)\nmsgstr',entry,re.M);refs=re.findall(r'src/[\w/]+\.cpp:\d+',entry)
        if not m or not refs:continue
        title="".join(ast.literal_eval(line) for line in m.group(1).splitlines())
        if not title or len(title)>100 or "\n" in title:continue
        add(im,refs[0].split(":")[0],"",title,"界面标签","","","原版界面标签","同版语言表")
    api=(a.imppg/"doc/scripting/api_reference.md").read_text(encoding="utf8")
    for line in api.splitlines():
        m=re.fullmatch("- "+chr(96)+r"(\w+)"+chr(96),line.strip())
        if not m:continue
        k=m.group(1);route=next((tool for prefix,tool in [("lr_deconv","带去振铃的反卷积"),("unsh_mask","自适应 USM"),("normalization","亮度归一化"),("tc_","色调曲线"),("align_images","相位相关 / 日缘配准"),("awb","自动白平衡"),("align_rgb","RGB 相位对齐")] if k.removeprefix("get_").startswith(prefix)),None)
        if k in ("get_unsh_mask_amount","unsh_mask_amount"):route="定增益 USM"
        if k=="multiply":route="线性强度倍率"
        if k=="load_image_split_rgb":route="提取 RGB 通道 / 分通道 XML 处理"
        if k in ("combine_rgb","load_settings","process_image"):route="分通道 XML 处理"
        if k in ("tc_set_point","tc_add_point"):route="多控制点曲线"
        if k.startswith("get_"):route=None
        add(im,"原版 Lua",k,k,"脚本 API","","ImPPG 原版"+(route or " Lua / XML 处理"),"原版独立程序" if route else "随原版脚本执行","同版 API")
    return list(dict.fromkeys(rows))

if __name__=="__main__":
    p=argparse.ArgumentParser()
    for key in ("project","data","as4","reg","session","imppg","out"):p.add_argument("--"+key,type=Path,required=True)
    a=p.parse_args();rows=inventory(a)
    template=Path(__file__).with_name("inventory.html").read_text(encoding="utf8")
    packed=json.dumps(rows,ensure_ascii=False,separators=(",",":")).replace("<","\\u003c")
    a.out.write_text(template.replace("/*ROWS*/[]",packed),encoding="utf8")
    print(dict(Counter(r[0] for r in rows)))

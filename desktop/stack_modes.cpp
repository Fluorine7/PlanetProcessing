#include "catalog.h"

QStringList stackModeArguments(const Tool& tool,const QString& input,const QString& output,QVariantMap p){
    for(const auto& field:tool.fields)if(!p.contains(field.key))p[field.key]=field.initial;
    QStringList args{"stack",input};
    auto s=[&](const QString& key){return p.value(key).toString();};
    auto v=[&](const QString& key){return p.value(key).toDouble();};
    auto num=[](double x){return QString::number(x,'g',14);};
    auto flag=[&](const char* key,const char* yes,const char* no){args<<(s(key)=="启用"?yes:no);};
    if(!s("session").isEmpty())args<<"--as3"<<s("session");
    else{
        args<<"--target"<<(s("ap-target")=="月面或日面"?"surface":"planet")<<"--percent"<<"20";
        if(p.contains("ap-size"))args<<"--ap-size"<<s("ap-size");
        for(const auto* key:{"ap-brightness","ap-contrast","ap-center-brightness"})
            if(p.contains(key))args<<("--"+QString(key))<<s(key);
    }
    if(!s("aps").isEmpty())args<<"--aps"<<s("aps");
    args<<"--output"<<output<<"--tiff"<<"--no-png";
    const auto& id=tool.id;
    if(id=="as4-original")args<<"--sharpen"<<(s("variants").contains("锐化")?".5":"0");
    else if(id=="as4-drizzle"){
        const auto mode=s("mode");args<<"--drizzle"<<(mode.contains("1.5")?"1.5":mode.contains("3.0")?"3":"1");
        if(mode.startsWith("Drizzle"))args<<"--drizzle-kernel"<<"auto-gaussian";
        if(mode.startsWith("Resample"))args<<"--resample-2x";
    }else if(id=="as4-quality")args<<"--noise"<<(s("auto")=="自动"?"0":s("noise"))<<(s("local")=="局部"?"--local-quality":"--global-quality");
    else if(id=="as4-reference"){
        if(s("ref-mode")=="自动")args<<"--reference-auto";else args<<"--reference"<<s("frames");
        args<<"--reference-center"<<s("midpoint");flag("double","--double-reference","--single-reference");
    }else if(id=="as4-options"){
        QStringList percentages,counts;
        for(int i=1;i<=4;++i){
            const auto pct="pct"+QString::number(i),frames="frames"+QString::number(i);
            if(v(pct)>0)percentages<<s(pct);if(v(frames)>0)counts<<s(frames);
        }
        if(!percentages.isEmpty())args<<"--percent"<<percentages.join(',');
        if(!counts.isEmpty())args<<(percentages.isEmpty()?"--count":"--also-count")<<counts.join(',');
        if(percentages.isEmpty()&&counts.isEmpty())args<<"--percent"<<"0";
        args<<"--normalize"<<(s("normalize")=="启用"?num(v("level")/100):"0");
        flag("independent","--normalize-rgb","--normalize-joint");flag("align-rgb","--rgb-align","--no-rgb-align");
        args<<"--sharpen"<<(s("sharpen")=="启用"?".5":"0")<<"--sharp-raw-blend"<<num(v("raw")/100);
    }else if(id=="as4-field"){
        if(s("angle-mode")=="手动指定首末角")args<<"--rotation-endpoints"<<s("first-angle")+","+s("last-angle");
        else{args<<"--field-rotation"<<QStringList{s("lat"),s("alt"),s("az"),s("duration")}.join(',');
            if(s("angle-mode").contains("反号"))args<<"--reverse-field-rotation";}
    }else if(id=="as4-prefilter"){
        args<<"--blur-x"<<num(s("horizontal-on")=="启用"?std::min(20.,v("horizontal")/3):0)
            <<"--blur-y"<<num(s("vertical-on")=="启用"?std::min(20.,v("vertical")/3):0)
            <<"--pre-gain"<<num(v("brightness")/10)<<"--quality"<<(s("horizontal-only")=="启用"?"horizontal":"gradient");
    }else if(id=="as4-sigma"){
        args<<"--sigma-clip"<<(s("passes")=="关闭"?"0":"2.5")<<"--sigma-passes"<<(s("passes")=="两次"?"2":"1");
    }else if(id=="as4-banding"){
        flag("rows","--row-noise","--no-row-noise");flag("columns","--column-noise","--no-column-noise");
        args<<"--background-percentile"<<s("percentile")<<"--background-adu"<<(s("fixed")=="启用"?num(v("background")*2.55):"-1");
    }
    return args;
}

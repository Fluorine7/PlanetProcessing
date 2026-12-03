#include "map_ephemeris.h"
#include "observation.h"
#include <QFile>
#include <QHash>
#include <algorithm>
#include <cmath>
#include <stdexcept>

MapEphemeris::MapEphemeris(const QString& path,const QString& requested):system(requested){
    static const QHash<QString,QByteArray> names{{"CM","cm_deg"},{"CM I","cm_i_deg"},{"CM II","cm_ii_deg"},{"CM III","cm_iii_deg"}};
    QFile f(path);if(!f.open(QIODevice::ReadOnly))throw std::runtime_error("无法读取 WinJUPOS 星历 CSV");
    const auto header=f.readLine().trimmed().split(',');
    const int col=header.indexOf(names.value(system)),ut=header.indexOf("utc"),target=header.indexOf("body");
    if(col<0||ut<0||target<0||!names.contains(system))throw std::runtime_error("星历表缺少所选中央经线、天体或 UTC 列");
    while(!f.atEnd()){
        const auto line=f.readLine().trimmed();if(line.isEmpty())continue;
        const auto cells=line.split(',');
        const auto t=sms::observationFromCards({{"DATE-AVG",cells.value(ut).toStdString()}},{}).ticks;
        const auto name=QString::fromUtf8(cells.value(target));bool ok=false;const auto cm=cells.value(col).toDouble(&ok);
        if(!t||!ok||!std::isfinite(cm)||cm< -360||cm>360||name.isEmpty()||(!rows.isEmpty()&&(t<=rows.back().utc||name!=body)))
            throw std::runtime_error("星历 CSV 中有无效的经度、UTC、混合天体或时刻倒序");
        body=name;rows.push_back({t,cm});
    }
    if(rows.isEmpty())throw std::runtime_error("星历表没有数据行");
}
double MapEphemeris::meridian(quint64 t,double maxGapSeconds) const{
    auto hi=std::lower_bound(rows.begin(),rows.end(),t,[](const Row& r,quint64 utc){return r.utc<utc;});
    if(hi!=rows.end()&&hi->utc==t)return std::fmod(hi->degrees+360.,360.);
    if(hi==rows.begin()||hi==rows.end())throw std::runtime_error("有图像 UTC 超出星历表时段，请在两端各增加一个星历时刻");
    const auto& lo=*(hi-1);const auto duration=hi->utc-lo.utc;
    if(double(duration)>maxGapSeconds*1e7)throw std::runtime_error("相邻星历时刻间隔过大，请增加采样密度");
    const double delta=std::remainder(hi->degrees-lo.degrees,360.);
    if(std::abs(delta)>=180.)throw std::runtime_error("相邻星历经度方向不确定，请增加采样密度");
    return std::fmod(lo.degrees+delta*(double(t-lo.utc)/double(duration))+720.,360.);
}

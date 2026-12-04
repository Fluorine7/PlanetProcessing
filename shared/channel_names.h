#pragma once
#include <QStringList>

inline QString channelLetter(const QString& channel){
    const auto index=QStringList{"红","绿","蓝","亮度"}.indexOf(channel);
    return QStringList{"R","G","B","L"}.value(index);
}

inline QString channelSuffix(const QString& stem){
    if(stem.size()<3||stem.at(stem.size()-2)!='_')return {};
    const auto letter=stem.right(1).toUpper();
    return QStringList{"L","R","G","B"}.contains(letter)?letter:QString();
}

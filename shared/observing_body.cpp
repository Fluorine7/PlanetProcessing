#include "observing_body.h"
#include <QMap>
QString observationBody(const QString& text){
    static const QMap<QString,QString> bodies{{"木星","Jupiter"},{"土星","Saturn"},{"火星","Mars"},{"天王星","Uranus"},
        {"海王星","Neptune"},{"金星","Venus"},{"水星","Mercury"},{"月球","Moon"},{"太阳","Sun"}};
    for(auto i=bodies.begin();i!=bodies.end();++i)
        if(text.contains(i.key())||text.contains(i.value(),Qt::CaseInsensitive))return i.value();
    return {};
}

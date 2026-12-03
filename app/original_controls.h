#pragma once
#include <QString>
#include <functional>
class QWidget;
class QLabel;
void openOriginalControls(QWidget* owner,QLabel* status,qint64 pid,const QString& id,
                          const QString& module,const QString& source,const QString& preset,const QString& outputDirectory,
                          std::function<bool(const QString&)> acceptImage={});

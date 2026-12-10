#pragma once
#include <QJsonObject>
#include <QSize>
#include <QVariantMap>

QJsonObject diskContext(const QString& path,QSize size,const QStringList& openMeasurements={});
QJsonObject mapDiskContext(QJsonObject record,const QString& operation,const QVariantMap& params,QSize output);
QString diskContextSidecar(const QString& path);
void saveDiskContext(const QString& path,QJsonObject record);

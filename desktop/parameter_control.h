#pragma once
#include "catalog.h"
#include <QWidget>
#include <functional>

class ParameterControl final : public QWidget {
    Q_OBJECT
public:
    ParameterControl(const Field& field,const QVariant& initial,QWidget* parent);
    QVariant value() const {return read();}
    void setValue(const QVariant& value) {write(value);}
signals:
    void valueChanged();
private:
    std::function<QVariant()> read;
    std::function<void(const QVariant&)> write;
};

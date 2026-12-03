#pragma once
#include "catalog.h"
#include <QWidget>
#include <functional>

class ParameterControl final : public QWidget {
public:
    ParameterControl(const Field& field,const QVariant& initial,QWidget* parent);
    QVariant value() const {return read();}
private:
    std::function<QVariant()> read;
};

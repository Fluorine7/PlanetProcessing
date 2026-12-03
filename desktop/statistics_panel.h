#pragma once
#include <QWidget>
#include <QJsonObject>
#include <functional>
class QComboBox;

class StatisticsPanel final : public QWidget {
public:
    StatisticsPanel();
    void setRecord(QJsonObject info);
    std::function<void()> resetRegion;
private:
    QComboBox* selection;
    QJsonObject record;
    std::function<void()> refresh;
};

#pragma once
#include <QtWidgets>
#include <functional>

class StackScriptPanel final : public QWidget {
public:
    explicit StackScriptPanel(QWidget* parent);
    QFormLayout* section(const QString& key) const;
    std::function<void(const QVariantMap&)> loadPreset;
    QPushButton* analyze;
private:
    QFormLayout *source,*quality,*stack,*corrections;
};

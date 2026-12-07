#pragma once
#include <QStringList>
#include <functional>
#include <QString>

class QWidget;
void markDiscardedResult(const QString& jobDirectory);
struct ResultCacheReferences {
    QStringList openAssets,recentWorkspaces;
};
void manageResultCache(QWidget* parent,const QString& root,std::function<ResultCacheReferences()> references);

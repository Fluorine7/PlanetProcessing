#pragma once

#include <QFile>
#include <QTemporaryDir>

// A session outlives its workspace and workers. Only the log is stored outside it.
class ProcessingSession {
public:
    explicit ProcessingSession(const QString& settingsPath,const QString& logFolder={});
    static QString standardLogDirectory();
    ~ProcessingSession();
    bool contains(const QString& path) const;
    QString log(const QString& message);

    const QString settingsPath;
    QTemporaryDir files;
    const QString logDirectory;
    QFile journal;
};

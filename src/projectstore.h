#pragma once

#include <QJsonObject>
#include <QObject>
#include <QString>

class ProjectStore : public QObject {
    Q_OBJECT

public:
    struct Project {
        QString folder;
        QJsonObject manifest;
    };

    static QString create(const QString &folder, Project &project);
    static QString open(const QString &folder, Project &project);
    static QString save(const Project &project);
};

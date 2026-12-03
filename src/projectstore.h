#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

class ProjectStore : public QObject {
    Q_OBJECT

public:
    struct Song {
        QString path;
        QString name;
        qint64 durationUs = 0;
    };

    struct Project {
        QString folder;
        QJsonObject manifest;
        QList<Song> soundtrack;
    };

    static QString create(const QString &folder, Project &project);
    static QString open(const QString &folder, Project &project);
    static QString save(const Project &project);
    static QString normalizeMediaPath(QString path);
    static QString copyMedia(const Project &project, const QString &source, QString &relativePath);
};

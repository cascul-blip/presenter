#pragma once

#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>

#include "timeline.h"

class ProjectStore : public QObject {
    Q_OBJECT

public:
    using Song = Timeline::Song;
    using Picture = Timeline::Picture;

    struct Project {
        QString folder;
        QJsonObject manifest;
        QList<Song> soundtrack;
        QList<Picture> pictures;
    };

    static QString create(const QString &folder, Project &project);
    static QString open(const QString &folder, Project &project);
    static QString save(const Project &project);
    static QString normalizeMediaPath(QString path);
    static QString copyMedia(const Project &project, const QString &source, QString &relativePath);
};

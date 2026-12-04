#pragma once

#include <QCoreApplication>
#include <QJsonObject>
#include <QList>
#include <QString>

#include "timeline.h"

class ProjectStore {
    Q_DECLARE_TR_FUNCTIONS(ProjectStore)

public:
    using Song = Timeline::Song;
    using Picture = Timeline::Picture;

    struct Project {
        QString folder;
        QJsonObject manifest;
        QList<Song> soundtrack;
        QList<Picture> pictures;
        QString initialZoneName;
    };

    static QString create(const QString &folder, Project &project);
    static QString open(const QString &folder, Project &project);
    static QString save(const Project &project);
    static QString normalizeMediaPath(QString path);
    static QString copyMedia(const Project &project, const QString &source, QString &relativePath);
};

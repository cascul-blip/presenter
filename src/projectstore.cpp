#include "projectstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QUuid>

#include <limits>
#include <utility>

namespace {
QString manifestPath(const QString &folder) {
    return QDir(folder).filePath("presenter.json");
}

QString existingFolder(const QString &path) {
    const QFileInfo folder(path);
    return folder.isDir() ? folder.canonicalFilePath() : QString();
}
}

QString ProjectStore::create(const QString &path, Project &project) {
    const QString folder = existingFolder(path);
    if (folder.isEmpty())
        return tr("The Project folder does not exist.");

    const QString pathToManifest = manifestPath(folder);
    QLockFile lock(pathToManifest + ".lock");
    if (!lock.tryLock(0))
        return tr("Could not create a Project in %1. Check folder permissions or try again.").arg(folder);

    const QFileInfo manifest(pathToManifest);
    if (manifest.exists() || manifest.isSymLink())
        return tr("This folder already has a Project. Choose Open Project to load it.");

    Project initial{folder, {{"version", 1}}, {}, {}, {}};
    const QString error = save(initial);
    if (error.isEmpty())
        project = std::move(initial);
    return error;
}

QString ProjectStore::open(const QString &path, Project &project) {
    const QString folder = existingFolder(path);
    if (folder.isEmpty())
        return tr("The Project folder does not exist.");

    QFile manifest(manifestPath(folder));
    if (!QFileInfo(manifest).isFile() || !manifest.open(QIODevice::ReadOnly))
        return tr("Could not open the Project manifest in %1.").arg(folder);

    QJsonObject data = QJsonDocument::fromJson(manifest.readAll()).object();
    if (manifest.error() != QFileDevice::NoError || data.value("version") != QJsonValue(1)
        || !data.value("pictures").isArray() || !data.value("soundtrack").isArray())
        return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);

    const QJsonValue initialZoneNameValue = data.take("initialZoneName");
    if (!initialZoneNameValue.isUndefined() && !initialZoneNameValue.isString())
        return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);
    const QString initialZoneName = initialZoneNameValue.isUndefined()
        ? QString()
        : Timeline::normalizeZoneName(initialZoneNameValue.toString());

    QList<Song> soundtrack;
    qint64 totalDuration = 0;
    for (const QJsonValue &entry : data.take("soundtrack").toArray()) {
        const QJsonObject song = entry.toObject();
        const QString relativePath = normalizeMediaPath(song.value("path").toString());
        const QString name = song.value("name").toString();
        const qint64 duration = song.value("durationUs").toInteger();
        if (relativePath.isEmpty() || name.isEmpty() || duration <= 0
            || duration > std::numeric_limits<qint64>::max() - totalDuration)
            return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);

        soundtrack.append({relativePath, name, duration});
        totalDuration += duration;
    }

    QList<Picture> pictures;
    QSet<QString> pictureIds;
    for (const QJsonValue &entry : data.take("pictures").toArray()) {
        const QJsonObject picture = entry.toObject();
        const QString id = picture.value("id").toString();
        const QString relativePath = normalizeMediaPath(picture.value("path").toString());
        const QString name = picture.value("name").toString();
        const QJsonValue start = picture.value("fixedStartUs");
        const QJsonValue end = picture.value("fixedEndUs");
        const QJsonValue startZoneNameValue = picture.value("startZoneName");
        const QJsonValue endZoneNameValue = picture.value("endZoneName");
        const QJsonValue kindValue = picture.value("kind");
        const QJsonValue durationValue = picture.value("durationUs");
        const QJsonValue thumbnailValue = picture.value("thumbnailPath");

        Timeline::MediaKind kind = Timeline::MediaKind::Picture;
        if (!kindValue.isUndefined()) {
            if (kindValue.toString() == "video")
                kind = Timeline::MediaKind::VideoClip;
            else if (kindValue.toString() != "picture")
                return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);
        }
        const bool isVideo = kind == Timeline::MediaKind::VideoClip;
        const qint64 durationUs = isVideo ? durationValue.toInteger(0) : 0;
        const QString thumbnailPath = thumbnailValue.isUndefined()
            ? QString()
            : normalizeMediaPath(thumbnailValue.toString());

        // A pair of distinct fallbacks distinguishes invalid values from any integer.
        if (id.isEmpty() || pictureIds.contains(id) || relativePath.isEmpty() || name.isEmpty()
            || (!start.isUndefined() && start.toInteger(0) != start.toInteger(1))
            || (!end.isUndefined() && end.toInteger(0) != end.toInteger(1))
            || (!startZoneNameValue.isUndefined() && !startZoneNameValue.isString())
            || (!endZoneNameValue.isUndefined() && !endZoneNameValue.isString())
            || (isVideo && (durationUs <= 0 || durationValue.toInteger(0) != durationValue.toInteger(1)
                            || durationUs > std::numeric_limits<qint64>::max() - totalDuration))
            || (!thumbnailValue.isUndefined() && thumbnailPath.isEmpty()))
            return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);

        if (isVideo)
            totalDuration += durationUs;

        const QString startZoneName = !start.isUndefined() && !startZoneNameValue.isUndefined()
            ? Timeline::normalizeZoneName(startZoneNameValue.toString())
            : QString();
        const QString endZoneName = !isVideo && !end.isUndefined() && !endZoneNameValue.isUndefined()
            ? Timeline::normalizeZoneName(endZoneNameValue.toString())
            : QString();

        pictureIds.insert(id);
        pictures.append({id, relativePath, name,
                         start.isUndefined() ? std::nullopt : std::optional(start.toInteger()),
                         isVideo || end.isUndefined() ? std::nullopt : std::optional(end.toInteger()),
                         startZoneName, endZoneName, kind, durationUs, thumbnailPath});
    }

    project = {folder, std::move(data), std::move(soundtrack), std::move(pictures), initialZoneName};
    return {};
}

QString ProjectStore::save(const Project &project) {
    QSaveFile manifest(manifestPath(project.folder));
    manifest.setDirectWriteFallback(false);
    QJsonArray soundtrack;
    for (const Song &song : project.soundtrack)
        soundtrack.append(QJsonObject{{"path", song.path}, {"name", song.name}, {"durationUs", song.durationUs}});

    QJsonArray pictures;
    for (const Picture &picture : project.pictures) {
        QJsonObject entry{{"id", picture.id}, {"path", picture.path}, {"name", picture.name}};
        if (picture.isVideo()) {
            entry.insert("kind", "video");
            entry.insert("durationUs", picture.durationUs);
            if (!picture.thumbnailPath.isEmpty())
                entry.insert("thumbnailPath", picture.thumbnailPath);
        }
        if (picture.fixedStartUs) {
            entry.insert("fixedStartUs", *picture.fixedStartUs);
            const QString normalizedStart = Timeline::normalizeZoneName(picture.startZoneName);
            if (!normalizedStart.isEmpty())
                entry.insert("startZoneName", normalizedStart);
        }
        if (!picture.isVideo() && picture.fixedEndUs) {
            entry.insert("fixedEndUs", *picture.fixedEndUs);
            const QString normalizedEnd = Timeline::normalizeZoneName(picture.endZoneName);
            if (!normalizedEnd.isEmpty())
                entry.insert("endZoneName", normalizedEnd);
        }
        pictures.append(entry);
    }

    QJsonObject manifestData = project.manifest;
    manifestData.insert("pictures", pictures);
    manifestData.insert("soundtrack", soundtrack);
    const QString normalizedInitial = Timeline::normalizeZoneName(project.initialZoneName);
    if (normalizedInitial.isEmpty())
        manifestData.remove("initialZoneName");
    else
        manifestData.insert("initialZoneName", normalizedInitial);
    const QByteArray data = QJsonDocument(manifestData).toJson();
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(data) != data.size() || !manifest.commit())
        return tr("Could not save the Project manifest in %1.").arg(project.folder);
    return {};
}

QString ProjectStore::normalizeMediaPath(QString path) {
    path.replace('\\', '/');
    // Reject drive-qualified paths on Linux as well as Windows.
    if (path.isEmpty() || path.startsWith('/') || path.contains(':')
        || path.split('/').contains(".."))
        return {};
    path = QDir::cleanPath(path);
    return path == "." ? QString() : path;
}

QString ProjectStore::copyMedia(const Project &project, const QString &source, QString &relativePath) {
    const QFileInfo file(source);
    const QString actualSource = file.canonicalFilePath();
    const QDir root(project.folder);
    const QString mediaFolder = root.filePath("media");
    if (QFileInfo(mediaFolder).isSymLink() || !root.mkpath("media"))
        return tr("Could not create the media folder in %1.").arg(project.folder);

    // Generated names avoid filesystem-specific reserved names and collisions.
    const QString name = QUuid::createUuid().toString(QUuid::WithoutBraces) + "." + file.suffix().toLower();
    const QString destination = "media/" + name;
    if (actualSource.isEmpty() || !QFile::copy(actualSource, root.filePath(destination)))
        return tr("Could not copy %1 into the Project.").arg(file.fileName());

    relativePath = destination;
    return {};
}

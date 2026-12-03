#include "projectstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>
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

    Project initial{folder, {{"version", 1}, {"pictures", QJsonArray{}}}, {}};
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

    project = {folder, std::move(data), std::move(soundtrack)};
    return {};
}

QString ProjectStore::save(const Project &project) {
    QSaveFile manifest(manifestPath(project.folder));
    manifest.setDirectWriteFallback(false);
    QJsonArray soundtrack;
    for (const Song &song : project.soundtrack)
        soundtrack.append(QJsonObject{{"path", song.path}, {"name", song.name}, {"durationUs", song.durationUs}});

    QJsonObject manifestData = project.manifest;
    manifestData.insert("soundtrack", soundtrack);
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

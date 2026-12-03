#include "projectstore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>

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

    Project initial{folder, {{"version", 1}, {"pictures", QJsonArray{}}, {"soundtrack", QJsonArray{}}}};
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

    const QJsonObject data = QJsonDocument::fromJson(manifest.readAll()).object();
    if (manifest.error() != QFileDevice::NoError || data.value("version") != QJsonValue(1)
        || !data.value("pictures").isArray() || !data.value("soundtrack").isArray())
        return tr("The Project manifest in %1 is invalid or uses an unsupported version.").arg(folder);

    project = {folder, data};
    return {};
}

QString ProjectStore::save(const Project &project) {
    QSaveFile manifest(manifestPath(project.folder));
    manifest.setDirectWriteFallback(false);
    const QByteArray data = QJsonDocument(project.manifest).toJson();
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(data) != data.size() || !manifest.commit())
        return tr("Could not save the Project manifest in %1.").arg(project.folder);
    return {};
}

#include "backend.h"

#include <QDir>
#include <QFileInfo>
#include <QPointer>
#include <QSettings>

#include <limits>
#include <utility>

namespace {
constexpr auto recentProjectsKey = "recentProjects";
constexpr qsizetype maxRecentProjects = 10;

bool supportedSong(const QString &path) {
    const QString extension = QFileInfo(path).suffix().toLower();
    return extension == "mp3" || extension == "wav" || extension == "m4a";
}
}

Backend::Backend(FilePicker &filePicker, QSettings &settings, QObject *parent)
    : QObject(parent), m_filePicker(filePicker), m_settings(settings),
      m_recentProjects(settings.value(recentProjectsKey).toStringList()) {}

Backend::Backend(FilePicker &filePicker, QSettings &settings, MediaProcessRunner &mediaRunner, QObject *parent)
    : Backend(filePicker, settings, parent) {
    m_mediaRunner = &mediaRunner;
}

Backend::~Backend() {
    delete std::exchange(m_songImportContext, nullptr);
}

QString Backend::projectName() const {
    if (m_project.folder.isEmpty())
        return {};
    const QString name = QDir(m_project.folder).dirName();
    return name.isEmpty() ? m_project.folder : name;
}

void Backend::newProject() {
    chooseProjectFolder(true);
}

void Backend::openProject() {
    chooseProjectFolder(false);
}

void Backend::openRecentProject(const QString &folder) {
    loadProject(folder, false);
}

void Backend::closeProject() {
    setErrorMessage({});
    if (m_project.folder.isEmpty())
        return;
    ++m_projectSession;
    cancelSongImports();
    m_project = {};
    emit projectChanged();
    emit soundtrackChanged();
}

void Backend::chooseProjectFolder(bool create) {
    setErrorMessage({});
    FilePicker::Request request;
    request.title = create ? tr("Choose a folder for the New Project") : tr("Open Project Folder");
    m_filePicker.pick(request, [backend = QPointer<Backend>(this), create](FilePicker::Result result) {
        if (!backend)
            return;
        if (!result.error.isEmpty()) {
            backend->setErrorMessage(result.error);
        } else if (!result.urls.isEmpty()) {
            const QUrl url = result.urls.first();
            if (url.isLocalFile())
                backend->loadProject(url.toLocalFile(), create);
            else
                backend->setErrorMessage(tr("Choose a local folder for the Project."));
        }
    });
}

void Backend::loadProject(const QString &folder, bool create) {
    ProjectStore::Project project;
    const QString error = create ? ProjectStore::create(folder, project) : ProjectStore::open(folder, project);
    setErrorMessage(error);
    if (!error.isEmpty())
        return;

    ++m_projectSession;
    cancelSongImports();
    m_project = std::move(project);
    const QStringList previous = m_recentProjects;
    m_recentProjects.removeAll(m_project.folder);
    m_recentProjects.prepend(m_project.folder);
    if (m_recentProjects.size() > maxRecentProjects)
        m_recentProjects.resize(maxRecentProjects);
    if (previous != m_recentProjects) {
        m_settings.setValue(recentProjectsKey, m_recentProjects);
        m_settings.sync();
        emit recentProjectsChanged();
    }
    emit projectChanged();
    emit soundtrackChanged();
}

void Backend::setErrorMessage(const QString &message) {
    if (m_errorMessage == message)
        return;
    m_errorMessage = message;
    emit errorMessageChanged();
}

QVariantList Backend::soundtrack() const {
    QVariantList result;
    for (const ProjectStore::Song &song : m_project.soundtrack)
        result.append(QVariantMap{{"name", song.name}, {"path", song.path}, {"durationUs", song.durationUs}});
    return result;
}

qint64 Backend::soundtrackDurationUs() const {
    qint64 total = 0;
    for (const ProjectStore::Song &song : m_project.soundtrack)
        total += song.durationUs;
    return total;
}

QVariantList Backend::songSeams() const {
    QVariantList seams;
    qint64 position = 0;
    for (qsizetype i = 1; i < m_project.soundtrack.size(); ++i) {
        position += m_project.soundtrack.at(i - 1).durationUs;
        seams.append(position);
    }
    return seams;
}

void Backend::importSongs() {
    if (projectFolder().isEmpty())
        return;
    setErrorMessage({});
    FilePicker::Request request;
    request.mode = FilePicker::Mode::OpenFiles;
    request.title = tr("Import Songs");
    request.initialFolder = projectFolder();
    request.multiple = true;
    request.filters = {{tr("Audio files"), {"*.mp3", "*.MP3", "*.wav", "*.WAV", "*.m4a", "*.M4A"}}};
    m_filePicker.pick(request, [backend = QPointer<Backend>(this), session = m_projectSession](FilePicker::Result result) {
        if (!backend || session != backend->m_projectSession)
            return;
        if (!result.error.isEmpty())
            backend->setErrorMessage(result.error);
        else
            backend->importSongUrls(result.urls);
    });
}

void Backend::importSongUrls(const QList<QUrl> &urls) {
    if (projectFolder().isEmpty() || urls.isEmpty())
        return;
    setErrorMessage({});
    for (const QUrl &url : urls) {
        const QFileInfo source(url.toLocalFile());
        if (!url.isLocalFile() || !source.isFile() || !supportedSong(source.fileName())) {
            setErrorMessage(tr("Choose local MP3, WAV, or M4A files to import."));
            continue;
        }
        m_pendingSongs.append(source.absoluteFilePath());
    }
    if (!m_songImportContext && !m_pendingSongs.isEmpty()) {
        m_songImportContext = new QObject(this);
        emit importingSongsChanged();
        probeNextSong();
    }
}

void Backend::probeNextSong() {
    if (m_pendingSongs.isEmpty()) {
        cancelSongImports();
        return;
    }

    const QString source = m_pendingSongs.takeFirst();
    const QPointer<QObject> context(m_songImportContext);
    m_mediaRunner->probeAudio(source, context,
                              [backend = QPointer<Backend>(this), context, source](MediaProcessRunner::ProbeResult result) {
        if (!backend || !context || backend->m_songImportContext != context)
            return;
        backend->addProbedSong(source, result);
        // Saving a song can emit signals that close or replace the Project.
        if (backend && backend->m_songImportContext == context)
            backend->probeNextSong();
    });
}

void Backend::cancelSongImports() {
    m_pendingSongs.clear();
    if (QObject *context = std::exchange(m_songImportContext, nullptr)) {
        context->deleteLater();
        emit importingSongsChanged();
    }
}

void Backend::addProbedSong(const QString &source, const MediaProcessRunner::ProbeResult &result) {
    if (!result.error.isEmpty()) {
        setErrorMessage(result.error);
        return;
    }
    if (result.durationUs <= 0 || result.durationUs > std::numeric_limits<qint64>::max() - soundtrackDurationUs()) {
        setErrorMessage(tr("Could not read the audio duration of %1.").arg(QFileInfo(source).fileName()));
        return;
    }

    QString path;
    const QString error = ProjectStore::copyMedia(m_project, source, path);
    if (!error.isEmpty()) {
        setErrorMessage(error);
        return;
    }
    auto songs = m_project.soundtrack;
    songs.append({path, QFileInfo(source).fileName(), result.durationUs});
    saveSoundtrack(std::move(songs));
}

void Backend::moveSong(int from, int to) {
    auto songs = m_project.soundtrack;
    if (from < 0 || from >= songs.size() || to < 0 || to >= songs.size() || from == to)
        return;
    setErrorMessage({});
    songs.move(from, to);
    saveSoundtrack(std::move(songs));
}

void Backend::removeSong(int index) {
    auto songs = m_project.soundtrack;
    if (index < 0 || index >= songs.size())
        return;
    setErrorMessage({});
    songs.removeAt(index);
    saveSoundtrack(std::move(songs));
}

void Backend::saveSoundtrack(QList<ProjectStore::Song> songs) {
    auto next = m_project;
    next.soundtrack = std::move(songs);
    const QString error = ProjectStore::save(next);
    if (!error.isEmpty()) {
        setErrorMessage(error);
        return;
    }
    m_project = std::move(next);
    emit soundtrackChanged();
}

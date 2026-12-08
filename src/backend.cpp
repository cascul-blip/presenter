#include "backend.h"

#include <QDir>
#include <QFileInfo>
#include <QImageReader>
#include <QPointer>
#include <QSettings>
#include <QUuid>

#include <algorithm>
#include <limits>
#include <utility>

namespace {
constexpr auto recentProjectsKey = "recentProjects";
constexpr qsizetype maxRecentProjects = 10;

bool supportedPicture(const QString &path) {
    const QString extension = QFileInfo(path).suffix().toLower();
    return extension == "jpg" || extension == "jpeg" || extension == "png";
}

bool supportedVideo(const QString &path) {
    const QString extension = QFileInfo(path).suffix().toLower();
    return extension == "mp4" || extension == "mov" || extension == "mkv"
        || extension == "webm" || extension == "avi" || extension == "m4v";
}

QString newPictureId() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

bool supportedSong(const QString &path) {
    const QString extension = QFileInfo(path).suffix().toLower();
    return extension == "mp3" || extension == "wav" || extension == "m4a";
}

void transferCoincidentStartZoneName(ProjectStore::Project &project, qsizetype index) {
    auto &picture = project.pictures[index];
    if (!picture.fixedStartUs)
        return;
    if (index == 0 && *picture.fixedStartUs == 0)
        picture.startZoneName = std::exchange(project.initialZoneName, QString());
    else if (index > 0 && project.pictures.at(index - 1).fixedEndUs == picture.fixedStartUs)
        picture.startZoneName = std::exchange(project.pictures[index - 1].endZoneName, QString());
}
}

Backend::Backend(FilePicker &filePicker, QSettings &settings, QObject *parent)
    : QObject(parent), m_filePicker(filePicker), m_settings(settings),
      m_recentProjects(settings.value(recentProjectsKey).toStringList()) {
    connect(&m_preview, &PreviewPlayback::positionChanged, this, [this] {
        emit previewPositionChanged();
        const QString nextId = activePreviewPictureId();
        if (nextId != m_activePreviewPictureId) {
            m_activePreviewPictureId = nextId;
            emit previewPictureChanged();
        }
    });
    connect(&m_preview, &PreviewPlayback::playingChanged, this, &Backend::previewPlayingChanged);
    connect(&m_preview, &PreviewPlayback::playbackError, this, &Backend::setErrorMessage);
}

Backend::Backend(FilePicker &filePicker, QSettings &settings, MediaProcessRunner &mediaRunner, QObject *parent)
    : Backend(filePicker, settings, parent) {
    m_mediaRunner = &mediaRunner;
}

Backend::~Backend() {
    delete std::exchange(m_songImportContext, nullptr);
    delete std::exchange(m_videoImportContext, nullptr);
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
    cancelVideoImports();
    m_project = {};
    resetHistory();
    updateTimeline();
    emit projectChanged();
    emit soundtrackChanged();
    emit historyChanged();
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
    cancelVideoImports();
    m_project = std::move(project);
    resetHistory();
    updateTimeline();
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
    emit historyChanged();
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
    return m_timeline.durationUs;
}

QVariantList Backend::songSeams() const {
    QVariantList seams;
    for (Timeline::Time position : m_timeline.songSeams)
        seams.append(position);
    return seams;
}

void Backend::importSongs() {
    pickImportFiles(tr("Import Songs"), {tr("Audio files"), {"*.mp3", "*.MP3", "*.wav", "*.WAV", "*.m4a", "*.M4A"}},
                    &Backend::importSongUrls);
}

void Backend::pickImportFiles(const QString &title, const FilePicker::Filter &filter,
                              void (Backend::*import)(const QList<QUrl> &)) {
    if (projectFolder().isEmpty())
        return;
    setErrorMessage({});
    FilePicker::Request request;
    request.mode = FilePicker::Mode::OpenFiles;
    request.title = title;
    request.initialFolder = projectFolder();
    request.multiple = true;
    request.filters = {filter};
    m_filePicker.pick(request, [backend = QPointer<Backend>(this), session = m_projectSession, import](FilePicker::Result result) {
        if (!backend || session != backend->m_projectSession)
            return;
        if (!result.error.isEmpty())
            backend->setErrorMessage(result.error);
        else
            (backend.data()->*import)(result.urls);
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
    commitEdit(std::move(next));
}

void Backend::importPictures() {
    pickImportFiles(tr("Import Pictures"),
                    {tr("Image and video files"),
                     {"*.jpeg", "*.JPEG", "*.jpg", "*.JPG", "*.png", "*.PNG",
                      "*.mp4", "*.MP4", "*.mov", "*.MOV", "*.mkv", "*.MKV",
                      "*.webm", "*.WEBM", "*.avi", "*.AVI", "*.m4v", "*.M4V"}},
                    &Backend::importPictureUrls);
}

void Backend::importPictureUrls(const QList<QUrl> &urls) {
    if (projectFolder().isEmpty() || urls.isEmpty())
        return;

    auto pictures = m_project.pictures;
    QString error;
    for (const QUrl &url : urls) {
        const QFileInfo source(url.toLocalFile());
        if (!url.isLocalFile() || !source.isFile()) {
            error = tr("Choose local JPEG or PNG files to import.");
            continue;
        }
        if (supportedVideo(source.fileName())) {
            m_pendingVideos.append(source.absoluteFilePath());
            continue;
        }
        if (!supportedPicture(source.fileName())) {
            error = tr("Choose local JPEG or PNG files to import.");
            continue;
        }
        QImageReader reader(source.filePath());
        reader.setDecideFormatFromContent(true);
        if (!reader.canRead() || (reader.format() != "jpeg" && reader.format() != "png")) {
            error = tr("Could not read the image %1.").arg(source.fileName());
            continue;
        }

        // A Project's own media can be used again, including after removing its last Picture.
        const QDir folder(projectFolder());
        const QString relative = folder.relativeFilePath(source.canonicalFilePath());
        const bool ownsMedia = relative.startsWith("media/") && ProjectStore::normalizeMediaPath(relative) == relative
            && !QFileInfo(folder.filePath("media")).isSymLink();
        QString path = ownsMedia ? relative : QString();
        if (!ownsMedia) {
            const QString copyError = ProjectStore::copyMedia(m_project, source.absoluteFilePath(), path);
            if (!copyError.isEmpty()) {
                error = copyError;
                continue;
            }
        }
        pictures.append({newPictureId(), path, source.fileName(), {}, {}});
    }

    setErrorMessage(error);
    if (pictures.size() != m_project.pictures.size())
        savePictures(std::move(pictures));

    if (!m_videoImportContext && !m_pendingVideos.isEmpty()) {
        m_videoImportContext = new QObject(this);
        probeNextVideo();
    }
}

void Backend::probeNextVideo() {
    if (m_pendingVideos.isEmpty()) {
        cancelVideoImports();
        return;
    }

    const QString source = m_pendingVideos.takeFirst();
    const QFileInfo sourceInfo(source);
    const QDir folder(projectFolder());
    const QString relative = folder.relativeFilePath(sourceInfo.canonicalFilePath());
    const bool ownsMedia = relative.startsWith("media/") && ProjectStore::normalizeMediaPath(relative) == relative
        && !QFileInfo(folder.filePath("media")).isSymLink();
    QString path = ownsMedia ? relative : QString();
    if (!ownsMedia) {
        const QString copyError = ProjectStore::copyMedia(m_project, sourceInfo.absoluteFilePath(), path);
        if (!copyError.isEmpty()) {
            setErrorMessage(copyError);
            probeNextVideo();
            return;
        }
    }

    const QString thumbRel = "media/" + QUuid::createUuid().toString(QUuid::WithoutBraces) + "-thumb.png";
    const QString thumbAbs = folder.filePath(thumbRel);
    const QPointer<QObject> context(m_videoImportContext);
    m_mediaRunner->probeVideo(folder.filePath(path), thumbAbs, context,
                              [backend = QPointer<Backend>(this), context, source, path, thumbRel](
                                  MediaProcessRunner::ProbeResult result) {
        if (!backend || !context || backend->m_videoImportContext != context)
            return;
        backend->addProbedVideo(source, path, thumbRel, result);
        if (backend && backend->m_videoImportContext == context)
            backend->probeNextVideo();
    });
}

void Backend::cancelVideoImports() {
    m_pendingVideos.clear();
    if (QObject *context = std::exchange(m_videoImportContext, nullptr))
        context->deleteLater();
}

void Backend::addProbedVideo(const QString &source, const QString &relativePath, const QString &thumbnailRelativePath,
                             const MediaProcessRunner::ProbeResult &result) {
    if (!result.error.isEmpty()) {
        setErrorMessage(result.error);
        return;
    }
    if (result.durationUs <= 0 || result.durationUs > std::numeric_limits<qint64>::max() - soundtrackDurationUs()) {
        setErrorMessage(tr("Could not read the video duration of %1.").arg(QFileInfo(source).fileName()));
        return;
    }
    const QString actualThumb = QFileInfo(QDir(projectFolder()).filePath(thumbnailRelativePath)).isFile()
        ? thumbnailRelativePath : QString();
    auto pictures = m_project.pictures;
    pictures.append({newPictureId(), relativePath, QFileInfo(source).fileName(), {}, {}, {}, {},
                     Timeline::MediaKind::VideoClip, result.durationUs, actualThumb});
    savePictures(std::move(pictures));
}

void Backend::importMediaUrls(const QList<QUrl> &urls) {
    if (projectFolder().isEmpty() || urls.isEmpty())
        return;

    setErrorMessage({});
    QList<QUrl> pictures, songs;
    bool unsupported = false;
    for (const QUrl &url : urls) {
        if (supportedPicture(url.path()) || supportedVideo(url.path()))
            pictures.append(url);
        else if (supportedSong(url.path()))
            songs.append(url);
        else
            unsupported = true;
    }
    importSongUrls(songs);
    const QString songError = errorMessage();
    importPictureUrls(pictures);
    if (errorMessage().isEmpty()) {
        if (!songError.isEmpty())
            setErrorMessage(songError);
        else if (unsupported)
            setErrorMessage(tr("Choose local JPEG, PNG, MP3, WAV, or M4A files to import."));
    }
}

qsizetype Backend::pictureIndex(const QString &pictureId) const {
    for (qsizetype index = 0; index < m_project.pictures.size(); ++index) {
        if (m_project.pictures.at(index).id == pictureId)
            return index;
    }
    return -1;
}

void Backend::reusePicture(const QString &pictureId) {
    const qsizetype index = pictureIndex(pictureId);
    if (index < 0)
        return;

    const auto &original = m_project.pictures.at(index);
    auto pictures = Timeline::insertPictureWithShift(
        m_project.pictures, index + 1,
        {newPictureId(), original.path, original.name, {}, {}, {}, {},
         original.kind, original.durationUs, original.thumbnailPath});
    setErrorMessage({});
    savePictures(std::move(pictures));
}

void Backend::removePicture(const QString &pictureId) {
    removePictures(QStringList{pictureId});
}

void Backend::removePictures(const QStringList &pictureIds) {
    if (pictureIds.isEmpty())
        return;

    auto pictures = Timeline::removePicturesWithShift(m_project.pictures, pictureIds);
    if (pictures.size() == m_project.pictures.size())
        return;

    setErrorMessage({});
    savePictures(std::move(pictures));
}

void Backend::toggleFixedTime(const QString &pictureId, bool start, bool fixed) {
    const qsizetype index = pictureIndex(pictureId);
    if (index < 0 || m_timeline.durationUs <= 0)
        return;
    if (!start && m_project.pictures.at(index).isVideo())
        return;
    auto next = m_project;
    auto &pictures = next.pictures;
    auto &picture = pictures[index];
    auto &time = start ? picture.fixedStartUs : picture.fixedEndUs;
    if (time.has_value() == fixed)
        return;

    if (fixed) {
        for (const auto &zone : m_timeline.zones) {
            for (const auto &interval : zone.pictures) {
                if (interval.pictureId == pictureId)
                    time = start ? interval.startUs : interval.endUs;
            }
        }
        if (!time)
            return;
        if (start)
            transferCoincidentStartZoneName(next, index);
    } else {
        time.reset();
        (start ? picture.startZoneName : picture.endZoneName).clear();
    }
    setErrorMessage({});
    commitEdit(std::move(next));
}

void Backend::setFixedTime(const QString &pictureId, bool start, qint64 timeUs) {
    const qsizetype index = pictureIndex(pictureId);
    if (index < 0 || m_timeline.durationUs <= 0)
        return;
    const bool hadFixedStart = m_project.pictures.at(index).fixedStartUs.has_value();
    auto next = m_project;
    next.pictures = Timeline::editFixedTime(m_project.pictures, index,
        start ? Timeline::Boundary::Start : Timeline::Boundary::End, timeUs);
    if (start && !hadFixedStart)
        transferCoincidentStartZoneName(next, index);
    if (next.pictures != m_project.pictures || next.initialZoneName != m_project.initialZoneName) {
        setErrorMessage({});
        commitEdit(std::move(next));
    }
}

void Backend::snapFixedTime(const QString &pictureId, bool start, qint64 seamUs) {
    if (m_timeline.songSeams.contains(seamUs))
        setFixedTime(pictureId, start, seamUs);
}

void Backend::renameZone(int zoneIndex, const QString &name) {
    if (zoneIndex < 0 || zoneIndex >= m_timeline.zones.size())
        return;
    const QString normalized = Timeline::normalizeZoneName(name);
    const auto &opener = m_timeline.zones.at(zoneIndex).opener;
    auto next = m_project;
    if (opener.kind == Timeline::ZoneAnchorKind::TimelineStart) {
        next.initialZoneName = normalized;
    } else {
        const qsizetype index = pictureIndex(opener.pictureId);
        if (index < 0)
            return;
        auto &target = opener.kind == Timeline::ZoneAnchorKind::PictureStart
            ? next.pictures[index].startZoneName
            : next.pictures[index].endZoneName;
        target = normalized;
    }
    setErrorMessage({});
    commitEdit(std::move(next));
}

bool Backend::beginPictureDrag(const QString &pictureId) {
    return beginPictureDrag(QStringList{pictureId});
}

bool Backend::beginPictureDrag(const QStringList &pictureIds) {
    if (m_pictureDrag || pictureIds.isEmpty())
        return false;
    QStringList orderedIds;
    for (const auto &picture : m_project.pictures) {
        if (pictureIds.contains(picture.id))
            orderedIds.append(picture.id);
    }
    if (orderedIds.isEmpty())
        return false;
    m_pictureDrag = PictureDrag{std::move(orderedIds), m_project.pictures, m_project.pictures,
                                m_project.initialZoneName, m_project.initialZoneName, -1, {}};
    emit pictureDragChanged();
    return true;
}

void Backend::previewPictureDrag(int slot) {
    if (!m_pictureDrag || slot < 0 || slot > m_pictureDrag->base.size())
        return;
    const auto &drag = *m_pictureDrag;
    updatePictureDrag(Timeline::previewMove(drag.base, drag.pictureIds, slot), slot);
}

void Backend::previewPictureDragWithFixedStart(int slot, qint64 fixedStartUs) {
    if (!m_pictureDrag || m_timeline.durationUs <= 0 || slot < 0 || slot > m_pictureDrag->base.size())
        return;
    const auto &drag = *m_pictureDrag;
    QString initialZoneName;
    auto candidate = Timeline::previewEmptyZoneDrop(
        drag.base, drag.baseInitialZoneName, m_timeline, drag.pictureIds, slot, fixedStartUs, initialZoneName);
    updatePictureDrag(std::move(candidate), slot, initialZoneName);
}

void Backend::previewFixedPictureDrag(int slot, qint64 startUs, qint64 snapToleranceUs) {
    if (!m_pictureDrag || m_timeline.durationUs <= 0 || slot < 0 || slot > m_pictureDrag->base.size()
        || m_pictureDrag->pictureIds.size() != 1)
        return;
    const auto &drag = *m_pictureDrag;
    const QString &pictureId = drag.pictureIds.first();
    auto candidate = Timeline::previewFixedStartMove(drag.base, pictureId, slot, startUs,
                                                     m_timeline.songSeams, snapToleranceUs);
    const qsizetype source = pictureIndex(pictureId);
    for (qsizetype target = 0; target < candidate.size(); ++target) {
        if (candidate.at(target).id == pictureId) {
            slot = target == source ? std::clamp<qsizetype>(slot, source, source + 1)
                                    : target > source ? target + 1 : target;
            break;
        }
    }
    updatePictureDrag(std::move(candidate), slot);
}

void Backend::previewFixedStartTransferDrag(int targetSlot) {
    if (!m_pictureDrag || m_timeline.durationUs <= 0 || targetSlot < 0 || targetSlot >= m_pictureDrag->base.size())
        return;
    const auto &drag = *m_pictureDrag;
    updatePictureDrag(Timeline::previewFixedStartTransfer(drag.base, drag.pictureIds, targetSlot), targetSlot);
}

void Backend::updatePictureDrag(QList<ProjectStore::Picture> candidate, int slot,
                                std::optional<QString> initialZoneName) {
    auto &drag = *m_pictureDrag;
    const QString nextInitialZoneName = initialZoneName.value_or(drag.baseInitialZoneName);
    if (drag.slot == slot && drag.candidate == candidate && drag.candidateInitialZoneName == nextInitialZoneName)
        return;
    drag.candidate = std::move(candidate);
    drag.candidateInitialZoneName = nextInitialZoneName;
    drag.slot = slot;
    const auto timing = Timeline::deriveTimeline(m_project.soundtrack, drag.candidate, drag.candidateInitialZoneName);
    drag.preview.clear();
    if (timing.zones.isEmpty()) {
        for (const auto &picture : drag.candidate)
            drag.preview.insert(picture.id, pictureTiming(picture, timing, nullptr));
    } else {
        qsizetype index = 0;
        for (const auto &zone : timing.zones) {
            for (const auto &interval : zone.pictures)
                drag.preview.insert(interval.pictureId, pictureTiming(drag.candidate.at(index++), timing, &interval));
        }
    }
    emit pictureDragChanged();
}

void Backend::commitPictureDrag() {
    if (!m_pictureDrag)
        return;
    auto candidate = std::move(m_pictureDrag->candidate);
    auto initialZoneName = std::move(m_pictureDrag->candidateInitialZoneName);
    cancelPictureDrag();
    if (candidate != m_project.pictures || initialZoneName != m_project.initialZoneName) {
        setErrorMessage({});
        auto next = m_project;
        next.pictures = std::move(candidate);
        next.initialZoneName = std::move(initialZoneName);
        commitEdit(std::move(next));
    }
}

void Backend::cancelPictureDrag() {
    if (!m_pictureDrag)
        return;
    m_pictureDrag.reset();
    emit pictureDragChanged();
}

void Backend::savePictures(QList<ProjectStore::Picture> pictures) {
    auto next = m_project;
    next.pictures = std::move(pictures);
    commitEdit(std::move(next));
}

void Backend::resetHistory() {
    m_history = {m_project};
    m_historyIndex = 0;
}

void Backend::commitEdit(ProjectStore::Project next) {
    if (next.pictures == m_project.pictures && next.soundtrack == m_project.soundtrack
        && next.initialZoneName == m_project.initialZoneName)
        return;
    if (!persistEdit(next))
        return;

    m_history.resize(m_historyIndex + 1);
    m_history.append(next);
    ++m_historyIndex;
    publishEdit(std::move(next));
}

void Backend::undo() {
    if (canUndo())
        restoreEdit(m_historyIndex - 1);
}

void Backend::redo() {
    if (canRedo())
        restoreEdit(m_historyIndex + 1);
}

void Backend::restoreEdit(qsizetype index) {
    setErrorMessage({});
    auto next = m_history.at(index);
    if (!persistEdit(next))
        return;

    m_historyIndex = index;
    publishEdit(std::move(next));
}

bool Backend::persistEdit(const ProjectStore::Project &next) {
    const QString error = ProjectStore::save(next);
    if (error.isEmpty())
        return true;
    setErrorMessage(error);
    return false;
}

void Backend::publishEdit(ProjectStore::Project next) {
    const bool changedSoundtrack = m_project.soundtrack != next.soundtrack;
    const auto prevDuration = m_timeline.durationUs;
    const auto prevSeams = m_timeline.songSeams;
    m_project = std::move(next);
    updateTimeline();
    if (changedSoundtrack || m_timeline.durationUs != prevDuration || m_timeline.songSeams != prevSeams)
        emit soundtrackChanged();
    emit historyChanged();
}

void Backend::togglePreviewPlayback() {
    if (soundtrackDurationUs() == 0)
        return;
    if (!previewPlaying())
        setErrorMessage({});
    m_preview.togglePlaying();
}

QUrl Backend::previewPictureUrl() const {
    // The last playable instant holds the final Picture or black at the end.
    const auto position = std::min(previewPositionUs(), m_timeline.durationUs - 1);
    const auto *interval = Timeline::pictureAt(m_timeline, position);
    if (!interval)
        return {};
    const qsizetype index = pictureIndex(interval->pictureId);
    if (index < 0 || m_project.pictures.at(index).isVideo())
        return {};
    return QUrl::fromLocalFile(QDir(projectFolder()).filePath(m_project.pictures.at(index).path));
}

bool Backend::previewIsVideo() const {
    if (m_timeline.durationUs <= 0)
        return false;
    const auto position = std::min(previewPositionUs(), m_timeline.durationUs - 1);
    const auto *interval = Timeline::pictureAt(m_timeline, position);
    if (!interval)
        return false;
    const qsizetype index = pictureIndex(interval->pictureId);
    return index >= 0 && m_project.pictures.at(index).isVideo();
}

QUrl Backend::previewVideoUrl() const {
    if (m_timeline.durationUs <= 0)
        return {};
    const auto position = std::min(previewPositionUs(), m_timeline.durationUs - 1);
    const auto *interval = Timeline::pictureAt(m_timeline, position);
    if (!interval)
        return {};
    const qsizetype index = pictureIndex(interval->pictureId);
    if (index < 0 || !m_project.pictures.at(index).isVideo())
        return {};
    return QUrl::fromLocalFile(QDir(projectFolder()).filePath(m_project.pictures.at(index).path));
}

qint64 Backend::previewVideoOffsetMs() const {
    if (m_timeline.durationUs <= 0)
        return 0;
    const auto position = std::min(previewPositionUs(), m_timeline.durationUs - 1);
    const auto *interval = Timeline::pictureAt(m_timeline, position);
    if (!interval)
        return 0;
    const qsizetype index = pictureIndex(interval->pictureId);
    if (index < 0 || !m_project.pictures.at(index).isVideo())
        return 0;
    return std::max<qint64>(0, (position - interval->startUs) / 1000);
}

QString Backend::activePreviewPictureId() const {
    if (m_timeline.durationUs <= 0)
        return {};
    const auto position = std::min(previewPositionUs(), m_timeline.durationUs - 1);
    const auto *interval = Timeline::pictureAt(m_timeline, position);
    return interval ? interval->pictureId : QString{};
}

void Backend::updateTimeline() {
    m_timeline = Timeline::deriveTimeline(m_project.soundtrack, m_project.pictures, m_project.initialZoneName);
    Timeline::Time rawSoundtrackDuration = 0;
    for (const auto &song : m_project.soundtrack) {
        if (song.durationUs > 0)
            rawSoundtrackDuration += song.durationUs;
    }
    const auto segments = Timeline::deriveSoundtrackSegments(m_timeline, m_project.pictures, rawSoundtrackDuration);
    m_preview.setSoundtrack(m_project.folder, m_project.soundtrack, segments, m_timeline.durationUs, m_projectSession);
    cancelPictureDrag();
    m_activePreviewPictureId = activePreviewPictureId();
    emit timelineChanged();
    emit previewPictureChanged();
}

QVariantMap Backend::pictureCard(const ProjectStore::Picture &picture, qsizetype slot,
                                 const Timeline::Interval *interval) const {
    QVariantMap card = pictureTiming(picture, m_timeline, interval);
    card.insert("id", picture.id);
    card.insert("name", picture.name);
    card.insert("path", picture.path);
    card.insert("slot", slot);
    card.insert("isVideo", picture.isVideo());
    card.insert("durationUs", picture.durationUs);
    const QString displayPath = picture.isVideo() ? picture.thumbnailPath : picture.path;
    card.insert("source", displayPath.isEmpty() ? QUrl{} : QUrl::fromLocalFile(QDir(projectFolder()).filePath(displayPath)));
    card.insert("mediaSource", QUrl::fromLocalFile(QDir(projectFolder()).filePath(picture.path)));
    return card;
}

QVariantMap Backend::pictureTiming(const ProjectStore::Picture &picture, const Timeline::Derived &timing,
                                    const Timeline::Interval *interval) const {
    QStringList conflicts;
    for (const auto conflict : timing.conflicts.value(picture.id)) {
        switch (conflict) {
        case Timeline::Conflict::StartOutOfRange:
            conflicts << tr("Fixed Start is outside the Soundtrack.");
            break;
        case Timeline::Conflict::EndOutOfRange:
            conflicts << tr("Fixed End is outside the Soundtrack.");
            break;
        case Timeline::Conflict::NonPositiveSpan:
            conflicts << tr("Fixed End must be after Fixed Start.");
            break;
        case Timeline::Conflict::Overlap:
            conflicts << tr("Fixed Times overlap another Picture or disagree with the Storyboard order.");
            break;
        }
    }
    const qint64 fallbackEnd = picture.isVideo()
        ? (picture.fixedStartUs ? *picture.fixedStartUs + picture.durationUs : picture.durationUs)
        : picture.fixedEndUs.value_or(0);
    return {{"timed", interval != nullptr}, {"conflicts", conflicts},
            {"isVideo", picture.isVideo()}, {"durationUs", picture.durationUs},
            {"hasFixedStart", picture.fixedStartUs.has_value()},
            {"hasFixedEnd", !picture.isVideo() && picture.fixedEndUs.has_value()},
            {"startUs", interval ? interval->startUs : picture.fixedStartUs.value_or(0)},
            {"endUs", interval ? interval->endUs : fallbackEnd}};
}

bool Backend::exportReady() const {
    return !m_project.pictures.isEmpty() && m_timeline.durationUs > 0 && m_timeline.conflicts.isEmpty();
}

QVariantList Backend::pictures() const {
    QVariantList cards;
    for (const auto &zone : m_timeline.zones) {
        for (const auto &interval : zone.pictures) {
            const qsizetype slot = cards.size();
            cards.append(pictureCard(m_project.pictures.at(slot), slot, &interval));
        }
    }
    if (m_timeline.zones.isEmpty()) {
        for (const auto &picture : m_project.pictures)
            cards.append(pictureCard(picture, cards.size(), nullptr));
    }
    return cards;
}

QVariantList Backend::storyboard() const {
    const QVariantList cards = pictures();
    const auto &songs = m_project.soundtrack;
    QVariantList rows;
    qsizetype slot = 0;
    qsizetype seam = 0;
    auto seamMap = [&](qsizetype seamIndex, Timeline::Time timeUs, qsizetype dropSlot) {
        return QVariantMap{{"kind", "seam"}, {"index", seamIndex}, {"timeUs", timeUs}, {"slot", dropSlot},
                           {"name", songs.at(seamIndex + 1).name}};
    };
    auto appendZone = [&](QVariantMap row) {
        if (rows.isEmpty() && !songs.isEmpty())
            row.insert("openingSong", QVariantMap{{"name", songs.first().name}, {"timeUs", 0}});
        rows.append(row);
    };
    auto appendSeams = [&](Timeline::Time end) {
        while (seam < m_timeline.songSeams.size() && m_timeline.songSeams.at(seam) <= end) {
            rows.append(seamMap(seam, m_timeline.songSeams.at(seam), slot));
            ++seam;
        }
    };
    if (m_timeline.zones.isEmpty()) {
        QVariantList segments;
        if (!cards.isEmpty())
            segments.append(QVariantMap{{"kind", "pictures"}, {"pictures", cards}});
        appendZone({{"kind", "zone"}, {"timed", false}, {"slot", 0},
                    {"pictures", cards}, {"segments", segments}});
        appendSeams(m_timeline.durationUs);
    }
    int nextDefaultNumber = 1;
    for (qsizetype index = 0; index < m_timeline.zones.size(); ++index) {
        const auto &zone = m_timeline.zones.at(index);
        appendSeams(zone.startUs);
        const qsizetype zoneStartSlot = slot;
        const bool hasPictures = !zone.pictures.isEmpty();
        const int defaultNumber = hasPictures ? (zone.name.isEmpty() ? nextDefaultNumber++ : nextDefaultNumber) : 0;
        QVariantList segments;
        if (zone.pictures.isEmpty()) {
            while (seam < m_timeline.songSeams.size() && m_timeline.songSeams.at(seam) < zone.endUs) {
                segments.append(seamMap(seam, m_timeline.songSeams.at(seam), zoneStartSlot));
                ++seam;
            }
        } else {
            qsizetype cursor = 0;
            while (seam < m_timeline.songSeams.size() && m_timeline.songSeams.at(seam) < zone.endUs) {
                const Timeline::Time seamTime = m_timeline.songSeams.at(seam);
                qsizetype nextCursor = cursor;
                while (nextCursor < zone.pictures.size() && zone.pictures.at(nextCursor).startUs < seamTime)
                    ++nextCursor;
                if (nextCursor > cursor) {
                    segments.append(QVariantMap{
                        {"kind", "pictures"},
                        {"pictures", cards.mid(zoneStartSlot + cursor, nextCursor - cursor)},
                    });
                }
                segments.append(seamMap(seam, seamTime, zoneStartSlot + nextCursor));
                cursor = nextCursor;
                ++seam;
            }
            if (cursor < zone.pictures.size()) {
                segments.append(QVariantMap{
                    {"kind", "pictures"},
                    {"pictures", cards.mid(zoneStartSlot + cursor, zone.pictures.size() - cursor)},
                });
            }
        }
        appendZone({{"kind", "zone"}, {"index", index}, {"timed", true},
                    {"name", zone.name}, {"defaultNumber", defaultNumber},
                    {"startUs", zone.startUs}, {"endUs", zone.endUs},
                    {"slot", zoneStartSlot}, {"pictures", cards.mid(zoneStartSlot, zone.pictures.size())},
                    {"segments", segments}});
        slot += zone.pictures.size();
    }
    appendSeams(m_timeline.durationUs);
    return rows;
}

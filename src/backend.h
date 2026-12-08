#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

#include "filepicker.h"
#include "mediaprocessrunner.h"
#include "previewplayback.h"
#include "projectstore.h"

class QSettings;

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString projectFolder READ projectFolder NOTIFY projectChanged)
    Q_PROPERTY(QString projectName READ projectName NOTIFY projectChanged)
    Q_PROPERTY(QStringList recentProjects READ recentProjects NOTIFY recentProjectsChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    Q_PROPERTY(QVariantList soundtrack READ soundtrack NOTIFY soundtrackChanged)
    Q_PROPERTY(qint64 soundtrackDurationUs READ soundtrackDurationUs NOTIFY soundtrackChanged)
    Q_PROPERTY(QVariantList songSeams READ songSeams NOTIFY soundtrackChanged)
    Q_PROPERTY(bool importingSongs READ importingSongs NOTIFY importingSongsChanged)
    Q_PROPERTY(QVariantList pictures READ pictures NOTIFY timelineChanged)
    Q_PROPERTY(QVariantList storyboard READ storyboard NOTIFY timelineChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY historyChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY historyChanged)
    Q_PROPERTY(bool exportReady READ exportReady NOTIFY timelineChanged)
    Q_PROPERTY(bool choosingExportDestination READ choosingExportDestination NOTIFY exportChanged)
    Q_PROPERTY(bool exportInProgress READ exportInProgress NOTIFY exportChanged)
    Q_PROPERTY(bool exportCancelling READ exportCancelling NOTIFY exportChanged)
    Q_PROPERTY(double exportProgress READ exportProgress NOTIFY exportChanged)
    Q_PROPERTY(QString exportMessage READ exportMessage NOTIFY exportChanged)
    Q_PROPERTY(bool exportError READ exportError NOTIFY exportChanged)
    Q_PROPERTY(int pictureInsertionSlot READ pictureInsertionSlot NOTIFY pictureDragChanged)
    Q_PROPERTY(QVariantMap pictureDragPreview READ pictureDragPreview NOTIFY pictureDragChanged)
    Q_PROPERTY(QString draggedPictureId READ draggedPictureId NOTIFY pictureDragChanged)
    Q_PROPERTY(QStringList draggedPictureIds READ draggedPictureIds NOTIFY pictureDragChanged)
    Q_PROPERTY(qint64 previewPositionUs READ previewPositionUs NOTIFY previewPositionChanged)
    Q_PROPERTY(QUrl previewPictureUrl READ previewPictureUrl NOTIFY previewPictureChanged)
    Q_PROPERTY(bool previewIsVideo READ previewIsVideo NOTIFY previewPictureChanged)
    Q_PROPERTY(QUrl previewVideoUrl READ previewVideoUrl NOTIFY previewPictureChanged)
    Q_PROPERTY(qint64 previewVideoOffsetMs READ previewVideoOffsetMs NOTIFY previewPositionChanged)
    Q_PROPERTY(bool previewPlaying READ previewPlaying NOTIFY previewPlayingChanged)

public:
    explicit Backend(FilePicker &filePicker, QSettings &settings, QObject *parent = nullptr);
    Backend(FilePicker &filePicker, QSettings &settings, MediaProcessRunner &mediaRunner, QObject *parent = nullptr);

    ~Backend() override;

    QString projectFolder() const { return m_project.folder; }
    QString projectName() const;
    QStringList recentProjects() const { return m_recentProjects; }
    QString errorMessage() const { return m_errorMessage; }

    QVariantList soundtrack() const;
    qint64 soundtrackDurationUs() const;
    QVariantList songSeams() const;
    bool importingSongs() const { return m_songImportContext != nullptr; }

    const ProjectStore::Project &project() const { return m_project; }
    const Timeline::Derived &timeline() const { return m_timeline; }
    QVariantList pictures() const;
    QVariantList storyboard() const;
    bool canUndo() const { return m_historyIndex > 0; }
    bool canRedo() const { return m_historyIndex + 1 < m_history.size(); }
    bool exportReady() const;
    bool choosingExportDestination() const { return m_choosingExportDestination; }
    bool exportInProgress() const { return m_exportInProgress; }
    bool exportCancelling() const { return m_exportCancelling; }
    double exportProgress() const { return m_exportProgress; }
    QString exportMessage() const { return m_exportMessage; }
    bool exportError() const { return m_exportError; }
    int pictureInsertionSlot() const { return m_pictureDrag ? m_pictureDrag->slot : -1; }
    QVariantMap pictureDragPreview() const { return m_pictureDrag ? m_pictureDrag->preview : QVariantMap{}; }
    QString draggedPictureId() const {
        return m_pictureDrag && !m_pictureDrag->pictureIds.isEmpty() ? m_pictureDrag->pictureIds.first() : QString{};
    }
    QStringList draggedPictureIds() const { return m_pictureDrag ? m_pictureDrag->pictureIds : QStringList{}; }

    qint64 previewPositionUs() const { return m_preview.positionUs(); }
    QUrl previewPictureUrl() const;
    bool previewIsVideo() const;
    QUrl previewVideoUrl() const;
    qint64 previewVideoOffsetMs() const;
    bool previewPlaying() const { return m_preview.playing(); }

    Q_INVOKABLE void seekPreview(qint64 positionUs) { m_preview.seek(positionUs); }
    Q_INVOKABLE void togglePreviewPlayback();

    Q_INVOKABLE void startExport();
    Q_INVOKABLE void cancelExport();
    Q_INVOKABLE void dismissExportMessage();

    Q_INVOKABLE void newProject();
    Q_INVOKABLE void openProject();
    Q_INVOKABLE void openRecentProject(const QString &folder);
    Q_INVOKABLE void closeProject();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE void importSongs();
    Q_INVOKABLE void importSongUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void moveSong(int from, int to);
    Q_INVOKABLE void removeSong(int index);
    Q_INVOKABLE void importPictures();
    Q_INVOKABLE void importPictureUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void importMediaUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void reusePicture(const QString &pictureId);
    Q_INVOKABLE void removePicture(const QString &pictureId);
    Q_INVOKABLE void removePictures(const QStringList &pictureIds);
    Q_INVOKABLE void toggleFixedTime(const QString &pictureId, bool start, bool fixed);
    Q_INVOKABLE void setFixedTime(const QString &pictureId, bool start, qint64 timeUs);
    Q_INVOKABLE void snapFixedTime(const QString &pictureId, bool start, qint64 seamUs);
    Q_INVOKABLE void renameZone(int zoneIndex, const QString &name);
    Q_INVOKABLE bool beginPictureDrag(const QString &pictureId);
    Q_INVOKABLE bool beginPictureDrag(const QStringList &pictureIds);
    Q_INVOKABLE void previewPictureDrag(int slot);
    Q_INVOKABLE void previewPictureDragWithFixedStart(int slot, qint64 fixedStartUs);
    Q_INVOKABLE void previewFixedPictureDrag(int slot, qint64 startUs, qint64 snapToleranceUs);
    Q_INVOKABLE void previewFixedStartTransferDrag(int targetSlot);
    Q_INVOKABLE void commitPictureDrag();
    Q_INVOKABLE void cancelPictureDrag();

signals:
    void projectChanged();
    void recentProjectsChanged();
    void errorMessageChanged();
    void soundtrackChanged();
    void importingSongsChanged();
    void timelineChanged();
    void historyChanged();
    void pictureDragChanged();
    void previewPositionChanged();
    void previewPictureChanged();
    void previewPlayingChanged();
    void exportChanged();

private:
    void exportTo(const QString &destination);
    void chooseProjectFolder(bool create);
    void loadProject(const QString &folder, bool create);
    void setErrorMessage(const QString &message);
    void pickImportFiles(const QString &title, const FilePicker::Filter &filter,
                         void (Backend::*import)(const QList<QUrl> &));
    void probeNextSong();
    void cancelSongImports();
    void addProbedSong(const QString &source, const MediaProcessRunner::ProbeResult &result);
    void probeNextVideo();
    void cancelVideoImports();
    void addProbedVideo(const QString &source, const QString &relativePath, const QString &thumbnailRelativePath,
                        const MediaProcessRunner::ProbeResult &result);
    void saveSoundtrack(QList<ProjectStore::Song> songs);
    qsizetype pictureIndex(const QString &pictureId) const;
    void savePictures(QList<ProjectStore::Picture> pictures);
    void resetHistory();
    void commitEdit(ProjectStore::Project next);
    void restoreEdit(qsizetype index);
    bool persistEdit(const ProjectStore::Project &next);
    void publishEdit(ProjectStore::Project next);
    void updateTimeline();
    QString activePreviewPictureId() const;
    void updatePictureDrag(QList<ProjectStore::Picture> candidate, int slot,
                           std::optional<QString> initialZoneName = std::nullopt);
    QVariantMap pictureCard(const ProjectStore::Picture &picture, qsizetype slot,
                            const Timeline::Interval *interval) const;
    QVariantMap pictureTiming(const ProjectStore::Picture &picture, const Timeline::Derived &timing,
                              const Timeline::Interval *interval) const;

    FilePicker &m_filePicker;
    QSettings &m_settings;
    ProjectStore::Project m_project;
    QList<ProjectStore::Project> m_history;
    qsizetype m_historyIndex = 0;
    Timeline::Derived m_timeline;
    PreviewPlayback m_preview;
    QString m_activePreviewPictureId;
    struct PictureDrag {
        QStringList pictureIds;
        QList<ProjectStore::Picture> base;
        QList<ProjectStore::Picture> candidate;
        QString baseInitialZoneName;
        QString candidateInitialZoneName;
        int slot = -1;
        QVariantMap preview;
    };
    std::optional<PictureDrag> m_pictureDrag;
    QStringList m_recentProjects;
    QString m_errorMessage;
    FfmpegMediaProcessRunner m_defaultMediaRunner;
    MediaProcessRunner *m_mediaRunner = &m_defaultMediaRunner;
    quint64 m_projectSession = 0;
    QObject *m_songImportContext = nullptr;
    QStringList m_pendingSongs;
    QObject *m_videoImportContext = nullptr;
    QStringList m_pendingVideos;
    bool m_choosingExportDestination = false;
    bool m_exportInProgress = false;
    bool m_exportCancelling = false;
    bool m_exportError = false;
    double m_exportProgress = 0.0;
    QString m_exportMessage;
    MediaProcessRunner::CancelExport m_cancelExport;
};

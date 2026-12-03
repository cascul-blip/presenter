#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantList>

#include "filepicker.h"
#include "mediaprocessrunner.h"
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

    Q_INVOKABLE void newProject();
    Q_INVOKABLE void openProject();
    Q_INVOKABLE void openRecentProject(const QString &folder);
    Q_INVOKABLE void closeProject();
    Q_INVOKABLE void importSongs();
    Q_INVOKABLE void importSongUrls(const QList<QUrl> &urls);
    Q_INVOKABLE void moveSong(int from, int to);
    Q_INVOKABLE void removeSong(int index);

signals:
    void projectChanged();
    void recentProjectsChanged();
    void errorMessageChanged();
    void soundtrackChanged();
    void importingSongsChanged();

private:
    void chooseProjectFolder(bool create);
    void loadProject(const QString &folder, bool create);
    void setErrorMessage(const QString &message);
    void probeNextSong();
    void cancelSongImports();
    void addProbedSong(const QString &source, const MediaProcessRunner::ProbeResult &result);
    void saveSoundtrack(QList<ProjectStore::Song> songs);

    FilePicker &m_filePicker;
    QSettings &m_settings;
    ProjectStore::Project m_project;
    QStringList m_recentProjects;
    QString m_errorMessage;
    FfmpegMediaProcessRunner m_defaultMediaRunner;
    MediaProcessRunner *m_mediaRunner = &m_defaultMediaRunner;
    quint64 m_projectSession = 0;
    QObject *m_songImportContext = nullptr;
    QStringList m_pendingSongs;
};

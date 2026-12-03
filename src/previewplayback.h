#pragma once

#include <QObject>
#include <QUrl>

#include "timeline.h"

class QAudioOutput;
class QMediaPlayer;

class PreviewPlayback : public QObject {
    Q_OBJECT

public:
    Timeline::Time positionUs() const { return m_positionUs; }
    bool playing() const { return m_playing; }
    void setSoundtrack(const QString &folder, const QList<Timeline::Song> &songs,
                       Timeline::Time durationUs, quint64 projectSession);
    void seek(Timeline::Time positionUs);
    void togglePlaying();

signals:
    void positionChanged();
    void playingChanged();
    void playbackError(const QString &message);

private:
    void setPosition(Timeline::Time positionUs);
    void setPlaying(bool playing);
    void loadSong(const QUrl &source);
    void unloadSong();
    void applyPendingSeek();

    QString m_folder;
    QList<Timeline::Song> m_songs;
    quint64 m_projectSession = 0;
    Timeline::Time m_durationUs = 0;
    Timeline::Time m_positionUs = 0;
    bool m_playing = false;

    QAudioOutput *m_audio = nullptr;
    QMediaPlayer *m_player = nullptr;
    Timeline::Time m_songStartUs = 0;
    Timeline::Time m_songEndUs = 0;
    std::optional<qint64> m_pendingSeekMs;
};

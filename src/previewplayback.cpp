#include "previewplayback.h"

#include <QAudioOutput>
#include <QDir>
#include <QMediaPlayer>

#include <algorithm>
#include <utility>

void PreviewPlayback::setSoundtrack(const QString &folder, const QList<Timeline::Song> &songs,
                                    const QList<Timeline::SoundtrackSegment> &segments,
                                    Timeline::Time durationUs, quint64 projectSession) {
    const bool projectChanged = projectSession != m_projectSession;
    if (!projectChanged && durationUs == m_durationUs && m_segments == segments
        && std::equal(m_songs.cbegin(), m_songs.cend(), songs.cbegin(), songs.cend(),
                      [](const auto &left, const auto &right) {
                          return left.path == right.path && left.durationUs == right.durationUs;
                      }))
        return;

    m_projectSession = projectSession;
    m_folder = folder;
    m_songs = songs;
    m_segments = segments;
    m_durationUs = durationUs;
    if (projectChanged || durationUs == 0) {
        setPlaying(false);
        unloadSong();
    }
    seek(projectChanged ? 0 : m_positionUs);
}

void PreviewPlayback::seek(Timeline::Time positionUs) {
    setPosition(std::clamp(positionUs, Timeline::Time{0}, m_durationUs));
    if (!m_playing)
        return;
    if (m_positionUs >= m_durationUs) {
        setPlaying(false);
        return;
    }

    const auto state = Timeline::soundtrackStateAt(m_segments, m_positionUs);
    if (!state.playing) {
        m_pendingSeekMs.reset();
        if (m_player)
            m_player->pause();
        if (m_audio)
            m_audio->setVolume(0.0f);
        startClipTimer();
        return;
    }

    stopClipTimer();
    for (const auto &seg : m_segments) {
        if (m_positionUs >= seg.presStartUs && m_positionUs < seg.presEndUs) {
            m_segmentPresStartUs = seg.presStartUs;
            m_segmentPresEndUs = seg.presEndUs;
            m_segmentSoundtrackStartUs = seg.soundtrackStartUs;
            break;
        }
    }

    const auto song = Timeline::songAt(m_songs, state.soundtrackPositionUs);
    if (!song) {
        setPlaying(false);
        return;
    }
    const auto &entry = m_songs.at(song->index);
    const QUrl source = QUrl::fromLocalFile(QDir(m_folder).filePath(entry.path));
    const auto songStartAudioUs = state.soundtrackPositionUs - song->offsetUs;
    // A repeated file at another Song Seam starts a separate playback segment.
    const bool songChanged = !m_player || m_songStartUs != songStartAudioUs || m_player->source() != source;
    m_songStartUs = songStartAudioUs;
    m_songEndUs = songStartAudioUs + entry.durationUs;
    m_pendingSeekMs = song->offsetUs / 1000;
    if (songChanged)
        loadSong(source);
    updateAudioGain(m_positionUs);
    applyPendingSeek();
}

void PreviewPlayback::togglePlaying() {
    if (m_playing) {
        setPlaying(false);
    } else if (m_durationUs > 0) {
        setPlaying(true);
        seek(m_positionUs == m_durationUs ? 0 : m_positionUs);
    }
}

void PreviewPlayback::setPosition(Timeline::Time positionUs) {
    if (m_positionUs == positionUs)
        return;
    m_positionUs = positionUs;
    emit positionChanged();
}

void PreviewPlayback::setPlaying(bool playing) {
    if (m_playing == playing)
        return;
    m_playing = playing;
    if (!playing) {
        m_pendingSeekMs.reset();
        stopClipTimer();
        if (m_player)
            m_player->pause();
    }
    emit playingChanged();
}

void PreviewPlayback::loadSong(const QUrl &source) {
    unloadSong();
    // Leave multimedia construction and codec discovery off the start view and paused scrub path.
    if (!m_audio)
        m_audio = new QAudioOutput(this);
    auto *player = new QMediaPlayer(this);
    m_player = player;
    player->setAudioOutput(m_audio);
    connect(player, &QMediaPlayer::positionChanged, this, [this, player](qint64 positionMs) {
        if (player != m_player || !m_playing || m_pendingSeekMs || m_clipTimer.isActive())
            return;
        const auto maxOffsetUs = m_songEndUs - m_songStartUs - 1;
        const auto offsetUs = positionMs > maxOffsetUs / 1000 ? maxOffsetUs : positionMs * 1000;
        const auto audioPosUs = m_songStartUs + offsetUs;
        const auto presPosUs = m_segmentPresStartUs + (audioPosUs - m_segmentSoundtrackStartUs);
        if (presPosUs >= m_segmentPresEndUs) {
            seek(m_segmentPresEndUs);
            return;
        }
        setPosition(std::max(m_positionUs, presPosUs));
        updateAudioGain(m_positionUs);
    });
    connect(player, &QMediaPlayer::seekableChanged, player, [this, player] {
        if (player == m_player)
            applyPendingSeek();
    }, Qt::QueuedConnection);
    connect(player, &QMediaPlayer::mediaStatusChanged, player, [this, player] {
        if (player != m_player)
            return;
        if (player->mediaStatus() == QMediaPlayer::EndOfMedia && m_playing && !m_pendingSeekMs && !m_clipTimer.isActive()) {
            const auto nextPresUs = m_segmentPresStartUs + (m_songEndUs - m_segmentSoundtrackStartUs);
            seek(std::min(nextPresUs, m_segmentPresEndUs));
        } else {
            applyPendingSeek();
        }
    }, Qt::QueuedConnection);
    connect(player, &QMediaPlayer::errorOccurred, player, [this, player](QMediaPlayer::Error, const QString &message) {
        if (player != m_player)
            return;
        if (m_playing) {
            setPlaying(false);
            emit playbackError(tr("Could not play %1: %2").arg(player->source().fileName(), message));
        }
        unloadSong();
    }, Qt::QueuedConnection);
    player->setSource(source);
}

void PreviewPlayback::startClipTimer() {
    m_clipTimerBaseUs = m_positionUs;
    m_clipElapsed.restart();
    if (!m_clipTimer.isActive()) {
        disconnect(&m_clipTimer, nullptr, this, nullptr);
        connect(&m_clipTimer, &QTimer::timeout, this, &PreviewPlayback::advanceClipTimer);
        m_clipTimer.start(33);
    }
}

void PreviewPlayback::stopClipTimer() {
    m_clipTimer.stop();
}

void PreviewPlayback::advanceClipTimer() {
    if (!m_playing) {
        stopClipTimer();
        return;
    }
    const Timeline::Time nextPos = std::min(m_durationUs, m_clipTimerBaseUs + m_clipElapsed.elapsed() * 1000);
    setPosition(nextPos);
    if (nextPos >= m_durationUs) {
        setPlaying(false);
        return;
    }
    if (Timeline::soundtrackStateAt(m_segments, nextPos).playing) {
        stopClipTimer();
        seek(nextPos);
    }
}

void PreviewPlayback::updateAudioGain(Timeline::Time presPosUs) {
    if (!m_audio)
        return;
    const auto state = Timeline::soundtrackStateAt(m_segments, presPosUs);
    m_audio->setVolume(static_cast<float>(state.gain));
}

void PreviewPlayback::unloadSong() {
    if (auto *player = std::exchange(m_player, nullptr)) {
        player->stop();
        player->setAudioOutput(nullptr);
        player->deleteLater();
    }
}

void PreviewPlayback::applyPendingSeek() {
    if (!m_pendingSeekMs || !m_playing)
        return;
    const auto status = m_player->mediaStatus();
    if (status == QMediaPlayer::NoMedia || status == QMediaPlayer::LoadingMedia || status == QMediaPlayer::InvalidMedia)
        return;
    if (*m_pendingSeekMs > 0 && !m_player->isSeekable())
        return;
    if (m_player->isSeekable()) {
        const auto lastMs = std::max(qint64{0}, m_player->duration() - 1);
        m_player->setPosition(std::min(*m_pendingSeekMs, lastMs));
    }
    m_pendingSeekMs.reset();
    m_player->play();
}

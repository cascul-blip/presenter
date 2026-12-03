#pragma once

#include <QList>
#include <QString>

#include <optional>

namespace Timeline {
using Time = qint64; // Microseconds from the beginning of the presentation.

struct Song {
    QString path;
    QString name;
    Time durationUs = 0;
};

struct Picture {
    QString id;
    QString path;
    QString name;
    std::optional<Time> fixedStartUs;
    std::optional<Time> fixedEndUs;

    bool operator==(const Picture &other) const {
        return id == other.id && path == other.path && name == other.name
            && fixedStartUs == other.fixedStartUs && fixedEndUs == other.fixedEndUs;
    }
};

struct Interval {
    QString pictureId;
    Time startUs;
    Time endUs;
};

struct Zone {
    Time startUs;
    Time endUs;
    QList<Interval> pictures;
};

struct Derived {
    Time durationUs = 0;
    QList<Time> songSeams;
    QList<Zone> zones;
};

Derived deriveTimeline(const QList<Song> &songs, const QList<Picture> &pictures);

// The insertion slot is measured in the original order, before removing the Picture.
QList<Picture> previewMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot);
// Visual intervals are half-open. An empty or invalid Zone has no Picture.
const Interval *pictureAt(const Derived &timeline, Time positionUs);

struct SongPosition {
    qsizetype index;
    Time offsetUs;
};
std::optional<SongPosition> songAt(const QList<Song> &songs, Time positionUs);
}

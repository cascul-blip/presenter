#pragma once

#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace Timeline {
using Time = qint64; // Microseconds from the beginning of the presentation.

struct Song {
    QString path;
    QString name;
    Time durationUs = 0;

    bool operator==(const Song &other) const {
        return path == other.path && name == other.name && durationUs == other.durationUs;
    }
};

struct Picture {
    QString id;
    QString path;
    QString name;
    std::optional<Time> fixedStartUs;
    std::optional<Time> fixedEndUs;
    QString startZoneName;
    QString endZoneName;

    Picture() = default;
    Picture(QString id, QString path, QString name,
            std::optional<Time> fixedStartUs = std::nullopt,
            std::optional<Time> fixedEndUs = std::nullopt,
            QString startZoneName = {},
            QString endZoneName = {})
        : id(std::move(id)), path(std::move(path)), name(std::move(name)),
          fixedStartUs(fixedStartUs), fixedEndUs(fixedEndUs),
          startZoneName(std::move(startZoneName)), endZoneName(std::move(endZoneName)) {}

    bool operator==(const Picture &other) const {
        return id == other.id && path == other.path && name == other.name
            && fixedStartUs == other.fixedStartUs && fixedEndUs == other.fixedEndUs
            && startZoneName == other.startZoneName && endZoneName == other.endZoneName;
    }
};

struct Interval {
    QString pictureId;
    Time startUs;
    Time endUs;
};

enum class ZoneAnchorKind { TimelineStart, PictureStart, PictureEnd };

struct ZoneAnchor {
    ZoneAnchorKind kind = ZoneAnchorKind::TimelineStart;
    QString pictureId;

    bool operator==(const ZoneAnchor &other) const {
        return kind == other.kind && pictureId == other.pictureId;
    }
};

struct Zone {
    Time startUs;
    Time endUs;
    QList<Interval> pictures;
    ZoneAnchor opener;
    QString name;
};

enum class Boundary { Start, End };
enum class Conflict { StartOutOfRange, EndOutOfRange, NonPositiveSpan, Overlap };

struct Derived {
    Time durationUs = 0;
    QList<Time> songSeams;
    QList<Zone> zones;
    QHash<QString, QList<Conflict>> conflicts;
};

QString normalizeZoneName(QString name);
Derived deriveTimeline(const QList<Song> &songs, const QList<Picture> &pictures,
                       const QString &initialZoneName = {});

// The insertion slot is measured in the original order, before removing the Picture(s).
QList<Picture> previewMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot);
QList<Picture> previewMove(const QList<Picture> &base, const QStringList &pictureIds, qsizetype slot);
QList<Picture> previewMoveWithFixedStart(const QList<Picture> &base, const QString &pictureId,
                                         qsizetype slot, Time fixedStartUs);
QList<Picture> previewBulkMoveToTime(const QList<Picture> &base, const QStringList &pictureIds,
                                     qsizetype slot, Time fixedStartUs);
QList<Picture> previewEmptyZoneDrop(const QList<Picture> &base, const QString &baseInitialZoneName,
                                    const Derived &timeline, const QStringList &pictureIds,
                                    qsizetype slot, Time fixedStartUs, QString &outInitialZoneName);
QList<Picture> previewFixedStartTransfer(const QList<Picture> &base, const QString &pictureId,
                                         qsizetype targetSlot);
QList<Picture> previewFixedStartTransfer(const QList<Picture> &base, const QStringList &pictureIds,
                                         qsizetype targetSlot);
QList<Picture> editFixedTime(const QList<Picture> &base, qsizetype index, Boundary boundary, Time time);
QList<Picture> previewFixedStartMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot,
                                    Time time, const QList<Time> &seams, Time snapTolerance);

// Visual intervals are half-open. An empty or invalid Zone has no Picture.
const Interval *pictureAt(const Derived &timeline, Time positionUs);

struct SongPosition {
    qsizetype index;
    Time offsetUs;
};
std::optional<SongPosition> songAt(const QList<Song> &songs, Time positionUs);
}

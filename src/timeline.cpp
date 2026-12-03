#include "timeline.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace Timeline {

Derived deriveTimeline(const QList<Song> &songs, const QList<Picture> &pictures) {
    Derived result;
    for (const Song &song : songs) {
        if (song.durationUs <= 0)
            continue;
        if (result.durationUs > 0)
            result.songSeams.append(result.durationUs);
        result.durationUs += std::min(song.durationUs, std::numeric_limits<Time>::max() - result.durationUs);
        if (result.durationUs == std::numeric_limits<Time>::max())
            break;
    }
    if (result.durationUs == 0)
        return result;

    struct Boundary {
        qsizetype slot;
        Time time;
    };
    QList<Boundary> boundaries{{0, 0}};
    for (qsizetype index = 0; index < pictures.size(); ++index) {
        const Picture &picture = pictures.at(index);
        if (picture.fixedStartUs)
            boundaries.append({index, *picture.fixedStartUs});
        if (picture.fixedEndUs)
            boundaries.append({index + 1, *picture.fixedEndUs});
    }
    boundaries.append({pictures.size(), result.durationUs});

    for (qsizetype index = 1; index < boundaries.size(); ++index) {
        const auto [first, start] = boundaries.at(index - 1);
        const auto [last, end] = boundaries.at(index);
        if (start < 0 || end < start || end > result.durationUs) {
            result.zones.clear();
            return result;
        }
        const qsizetype count = last - first;
        if (count == 0 && start == end)
            continue;

        Zone zone{start, end, {}};
        if (count > 0) {
            const Time quotient = (end - start) / count;
            const Time remainder = (end - start) % count;
            Time position = start;
            for (qsizetype offset = 0; offset < count; ++offset) {
                const Time next = position + quotient + (offset < remainder ? 1 : 0);
                zone.pictures.append({pictures.at(first + offset).id, position, next});
                position = next;
            }
        }
        result.zones.append(std::move(zone));
    }
    return result;
}

QList<Picture> previewMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot) {
    if (slot < 0 || slot > base.size())
        return base;
    const auto picture = std::find_if(base.cbegin(), base.cend(), [&](const Picture &entry) {
        return entry.id == pictureId;
    });
    if (picture == base.cend())
        return base;

    const qsizetype from = picture - base.cbegin();
    const qsizetype to = slot > from ? slot - 1 : slot;
    auto candidate = base;
    if (from != to)
        candidate.move(from, to);
    return candidate;
}

const Interval *pictureAt(const Derived &timeline, Time positionUs) {
    const auto zone = std::upper_bound(timeline.zones.cbegin(), timeline.zones.cend(), positionUs,
        [](Time position, const Zone &entry) { return position < entry.endUs; });
    if (zone == timeline.zones.cend() || positionUs < zone->startUs)
        return nullptr;
    const auto picture = std::upper_bound(zone->pictures.cbegin(), zone->pictures.cend(), positionUs,
        [](Time position, const Interval &entry) { return position < entry.endUs; });
    return picture == zone->pictures.cend() ? nullptr : &*picture;
}

std::optional<SongPosition> songAt(const QList<Song> &songs, Time positionUs) {
    if (positionUs < 0)
        return std::nullopt;
    for (qsizetype index = 0; index < songs.size(); ++index) {
        const auto duration = songs.at(index).durationUs;
        if (duration <= 0)
            continue;
        if (positionUs < duration)
            return SongPosition{index, positionUs};
        positionUs -= duration;
    }
    return std::nullopt;
}

}

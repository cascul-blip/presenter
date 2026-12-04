#include "timeline.h"

#include <QtNumeric>
#include <algorithm>
#include <limits>
#include <utility>

namespace Timeline {

QString normalizeZoneName(QString name) {
    name.replace('\r', ' ');
    name.replace('\n', ' ');
    return name.trimmed();
}

Derived deriveTimeline(const QList<Song> &songs, const QList<Picture> &pictures,
                       const QString &initialZoneName) {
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
    struct Anchor {
        qsizetype slot;
        Time time;
        ZoneAnchor opener;
        QString name;
    };
    QList<Anchor> boundaries{{0, 0, {ZoneAnchorKind::TimelineStart, {}}, normalizeZoneName(initialZoneName)}};
    auto outsideSoundtrack = [&](const std::optional<Time> &value) {
        return result.durationUs > 0 && value && (*value < 0 || *value > result.durationUs);
    };
    auto flagOverlap = [&](const Picture &picture) {
        auto &conflicts = result.conflicts[picture.id];
        if (!conflicts.contains(Conflict::Overlap))
            conflicts.append(Conflict::Overlap);
    };
    std::optional<Time> previousMaximum;
    for (qsizetype index = 0; index < pictures.size(); ++index) {
        const Picture &picture = pictures.at(index);
        if (outsideSoundtrack(picture.fixedStartUs))
            result.conflicts[picture.id].append(Conflict::StartOutOfRange);
        if (outsideSoundtrack(picture.fixedEndUs))
            result.conflicts[picture.id].append(Conflict::EndOutOfRange);
        if (picture.fixedStartUs && picture.fixedEndUs && *picture.fixedEndUs <= *picture.fixedStartUs)
            result.conflicts[picture.id].append(Conflict::NonPositiveSpan);

        const auto &start = picture.fixedStartUs;
        const auto &end = picture.fixedEndUs;
        if (start) {
            boundaries.append({index, *picture.fixedStartUs,
                               {ZoneAnchorKind::PictureStart, picture.id},
                               normalizeZoneName(picture.startZoneName)});
        }
        if (end) {
            boundaries.append({index + 1, *picture.fixedEndUs,
                               {ZoneAnchorKind::PictureEnd, picture.id},
                               normalizeZoneName(picture.endZoneName)});
        }
        for (const auto &time : {start, end}) {
            if (time && previousMaximum && *time < *previousMaximum)
                flagOverlap(picture);
        }
        previousMaximum = std::max({previousMaximum, start, end});
    }
    std::optional<Time> nextMinimum;
    for (auto it = pictures.crbegin(); it != pictures.crend(); ++it) {
        for (const auto &time : {it->fixedStartUs, it->fixedEndUs}) {
            if (!time)
                continue;
            if (nextMinimum && *time > *nextMinimum)
                flagOverlap(*it);
        }
        for (const auto &time : {it->fixedStartUs, it->fixedEndUs}) {
            if (time && (!nextMinimum || *time < *nextMinimum))
                nextMinimum = time;
        }
    }
    if (result.durationUs == 0 || !result.conflicts.isEmpty())
        return result;
    boundaries.append({pictures.size(), result.durationUs, {}, {}});

    for (qsizetype index = 1; index < boundaries.size(); ++index) {
        const auto &opening = boundaries.at(index - 1);
        const auto &closing = boundaries.at(index);
        const qsizetype first = opening.slot;
        const Time start = opening.time;
        const qsizetype last = closing.slot;
        const Time end = closing.time;
        const qsizetype count = last - first;
        if (count == 0 && start == end)
            continue;

        Zone zone{start, end, {}, opening.opener, opening.name};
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

namespace {
Picture *findPictureById(QList<Picture> &pictures, const QString &pictureId) {
    const auto found = std::find_if(pictures.begin(), pictures.end(), [&](const Picture &entry) {
        return entry.id == pictureId;
    });
    return found == pictures.end() ? nullptr : &*found;
}

std::optional<qsizetype> findFlexiblePicture(const QList<Picture> &pictures, const QString &pictureId) {
    const auto found = std::find_if(pictures.cbegin(), pictures.cend(), [&](const Picture &entry) {
        return entry.id == pictureId;
    });
    if (found == pictures.cend() || found->fixedStartUs || found->fixedEndUs)
        return std::nullopt;
    return found - pictures.cbegin();
}

void moveFromSlot(QList<Picture> &pictures, qsizetype from, qsizetype slot) {
    const qsizetype to = slot > from ? slot - 1 : slot;
    if (from != to)
        pictures.move(from, to);
}

QList<qsizetype> selectedIndicesInOrder(const QList<Picture> &pictures, const QStringList &pictureIds) {
    QList<qsizetype> indices;
    if (pictureIds.isEmpty())
        return indices;
    for (qsizetype i = 0; i < pictures.size(); ++i) {
        if (pictureIds.contains(pictures.at(i).id))
            indices.append(i);
    }
    return indices;
}

void moveGroupToSlot(QList<Picture> &pictures, const QList<qsizetype> &indices, qsizetype slot) {
    if (indices.size() == 1) {
        moveFromSlot(pictures, indices.first(), slot);
        return;
    }
    qsizetype removedBefore = 0;
    QList<Picture> selected;
    selected.reserve(indices.size());
    QList<Picture> remaining;
    remaining.reserve(pictures.size() - indices.size());
    qsizetype cursor = 0;
    for (qsizetype i = 0; i < pictures.size(); ++i) {
        if (cursor < indices.size() && indices.at(cursor) == i) {
            selected.append(pictures.at(i));
            if (i < slot)
                ++removedBefore;
            ++cursor;
        } else {
            remaining.append(pictures.at(i));
        }
    }
    const qsizetype insertAt = slot - removedBefore;
    QList<Picture> result;
    result.reserve(pictures.size());
    for (qsizetype i = 0; i < insertAt; ++i)
        result.append(remaining.at(i));
    result.append(selected);
    for (qsizetype i = insertAt; i < remaining.size(); ++i)
        result.append(remaining.at(i));
    pictures = std::move(result);
}
} // namespace

QList<Picture> previewMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot) {
    return previewMove(base, QStringList{pictureId}, slot);
}

QList<Picture> previewMove(const QList<Picture> &base, const QStringList &pictureIds, qsizetype slot) {
    if (slot < 0 || slot > base.size())
        return base;
    const auto indices = selectedIndicesInOrder(base, pictureIds);
    if (indices.isEmpty())
        return base;

    auto candidate = base;
    moveGroupToSlot(candidate, indices, slot);
    return candidate;
}

QList<Picture> previewMoveWithFixedStart(const QList<Picture> &base, const QString &pictureId,
                                         qsizetype slot, Time fixedStartUs) {
    if (!findFlexiblePicture(base, pictureId))
        return base;
    return previewBulkMoveToTime(base, QStringList{pictureId}, slot, fixedStartUs);
}

QList<Picture> previewBulkMoveToTime(const QList<Picture> &base, const QStringList &pictureIds,
                                     qsizetype slot, Time fixedStartUs) {
    if (slot < 0 || slot > base.size())
        return base;
    const auto indices = selectedIndicesInOrder(base, pictureIds);
    if (indices.isEmpty())
        return base;

    auto candidate = base;
    Picture &leading = candidate[indices.first()];
    if (!leading.fixedStartUs && !leading.fixedEndUs) {
        leading.fixedStartUs = fixedStartUs;
    } else if (leading.fixedStartUs) {
        if (leading.fixedEndUs) {
            Time delta = 0;
            Time end = 0;
            if (qSubOverflow(fixedStartUs, *leading.fixedStartUs, &delta)
                || qAddOverflow(*leading.fixedEndUs, delta, &end))
                return base;
            leading.fixedEndUs = end;
        }
        leading.fixedStartUs = fixedStartUs;
    }
    moveGroupToSlot(candidate, indices, slot);
    return candidate;
}

QList<Picture> previewEmptyZoneDrop(const QList<Picture> &base, const QString &baseInitialZoneName,
                                    const Derived &timeline, const QStringList &pictureIds,
                                    qsizetype slot, Time fixedStartUs, QString &outInitialZoneName) {
    outInitialZoneName = baseInitialZoneName;
    if (slot < 0 || slot > base.size())
        return base;
    const auto indices = selectedIndicesInOrder(base, pictureIds);
    if (indices.isEmpty())
        return base;

    auto candidate = pictureIds.size() == 1
        ? previewMoveWithFixedStart(base, pictureIds.first(), slot, fixedStartUs)
        : previewBulkMoveToTime(base, pictureIds, slot, fixedStartUs);

    const Picture &baseLeading = base.at(indices.first());
    if (baseLeading.fixedStartUs || baseLeading.fixedEndUs)
        return candidate;

    qsizetype zoneSlot = 0;
    for (const auto &zone : timeline.zones) {
        if (zone.pictures.isEmpty() && zone.startUs == fixedStartUs && zoneSlot == slot) {
            if (Picture *candLeading = findPictureById(candidate, baseLeading.id)) {
                if (zone.opener.kind == ZoneAnchorKind::TimelineStart) {
                    candLeading->startZoneName = std::exchange(outInitialZoneName, QString());
                } else if (zone.opener.kind == ZoneAnchorKind::PictureEnd
                           && !pictureIds.contains(zone.opener.pictureId)) {
                    if (Picture *opener = findPictureById(candidate, zone.opener.pictureId))
                        candLeading->startZoneName = std::exchange(opener->endZoneName, QString());
                }
            }
            break;
        }
        zoneSlot += zone.pictures.size();
    }
    return candidate;
}

QList<Picture> previewFixedStartTransfer(const QList<Picture> &base, const QString &pictureId,
                                         qsizetype targetSlot) {
    return previewFixedStartTransfer(base, QStringList{pictureId}, targetSlot);
}

QList<Picture> previewFixedStartTransfer(const QList<Picture> &base, const QStringList &pictureIds,
                                         qsizetype targetSlot) {
    if (targetSlot < 0 || targetSlot >= base.size())
        return base;
    const auto indices = selectedIndicesInOrder(base, pictureIds);
    if (indices.isEmpty() || indices.contains(targetSlot))
        return base;
    const qsizetype leading = indices.first();
    if (base.at(leading).fixedStartUs || base.at(leading).fixedEndUs || !base.at(targetSlot).fixedStartUs)
        return base;

    auto candidate = base;
    candidate[leading].fixedStartUs = *candidate.at(targetSlot).fixedStartUs;
    candidate[leading].startZoneName = candidate.at(targetSlot).startZoneName;
    candidate[targetSlot].fixedStartUs.reset();
    candidate[targetSlot].startZoneName.clear();
    moveGroupToSlot(candidate, indices, targetSlot);
    return candidate;
}

QList<Picture> editFixedTime(const QList<Picture> &base, qsizetype index, Boundary boundary, Time time) {
    auto candidate = base;
    Picture &picture = candidate[index];
    if (boundary == Boundary::Start) {
        picture.fixedStartUs = time;
        return candidate;
    }
    const auto oldEnd = picture.fixedEndUs;
    picture.fixedEndUs = time;
    if (picture.fixedStartUs || oldEnd == time)
        return candidate;

    qsizetype target = index;
    if (!oldEnd || time > *oldEnd) {
        for (qsizetype i = index + 1; i < base.size(); ++i) {
            if (base.at(i).fixedStartUs && time > *base.at(i).fixedStartUs)
                target = i;
        }
    }
    if ((!oldEnd && target == index) || (oldEnd && time < *oldEnd)) {
        for (qsizetype i = index; i > 0; --i) {
            if (base.at(i - 1).fixedStartUs && time <= *base.at(i - 1).fixedStartUs)
                target = i - 1;
        }
    }
    if (target != index)
        candidate.move(index, target);
    return candidate;
}

QList<Picture> previewFixedStartMove(const QList<Picture> &base, const QString &pictureId, qsizetype slot,
                                    Time time, const QList<Time> &seams, Time snapTolerance) {
    const auto found = std::find_if(base.cbegin(), base.cend(), [&](const Picture &picture) {
        return picture.id == pictureId;
    });
    if (found == base.cend() || !found->fixedStartUs || slot < 0 || slot > base.size())
        return base;
    const qsizetype index = found - base.cbegin();
    std::optional<Time> duration;
    Time proposedEnd = 0;
    bool hasEnd = false;
    if (found->fixedEndUs) {
        Time span = 0;
        if (qSubOverflow(*found->fixedEndUs, *found->fixedStartUs, &span))
            return base;
        duration = span;
        hasEnd = !qAddOverflow(time, span, &proposedEnd);
    }
    auto distanceBetween = [](Time a, Time b) {
        // Unsigned subtraction gives the distance between ordered signed endpoints.
        return quint64(std::max(a, b)) - quint64(std::min(a, b));
    };
    std::optional<Time> snap;
    quint64 nearest = quint64(std::max<Time>(0, snapTolerance));
    for (Time seam : seams) {
        const quint64 startDistance = distanceBetween(seam, time);
        if (startDistance <= nearest && (!snap || startDistance < nearest)) {
            nearest = startDistance;
            snap = seam;
        }
        Time shiftedStart = 0;
        if (hasEnd && !qSubOverflow(seam, *duration, &shiftedStart)) {
            const quint64 endDistance = distanceBetween(seam, proposedEnd);
            if (endDistance <= nearest && (!snap || endDistance < nearest)) {
                nearest = endDistance;
                snap = shiftedStart;
            }
        }
    }
    const Time start = snap.value_or(time);
    auto candidate = base;
    auto &picture = candidate[index];
    if (picture.fixedEndUs) {
        Time delta, end;
        if (qSubOverflow(start, *picture.fixedStartUs, &delta) || qAddOverflow(*picture.fixedEndUs, delta, &end))
            return base;
        picture.fixedEndUs = end;
    }
    picture.fixedStartUs = start;

    // Keep the pointer slot among flexible Pictures, constrained by Fixed Starts.
    // Equal starts keep the original relative order.
    qsizetype firstSlot = 0;
    qsizetype lastSlot = base.size();
    for (qsizetype i = 0; i < base.size(); ++i) {
        const auto anchor = base.at(i).fixedStartUs;
        if (i == index || !anchor)
            continue;
        if (*anchor < start || (*anchor == start && i < index))
            firstSlot = i + 1;
        else
            lastSlot = std::min(lastSlot, i);
    }
    if (firstSlot <= lastSlot)
        slot = std::clamp(slot, firstSlot, lastSlot);

    const qsizetype target = slot > index ? slot - 1 : slot;
    if (index != target)
        candidate.move(index, target);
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

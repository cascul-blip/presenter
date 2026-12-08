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
    Time soundtrackDurationUs = 0;
    QList<Time> rawSongSeams;
    for (const Song &song : songs) {
        if (song.durationUs <= 0)
            continue;
        if (soundtrackDurationUs > 0)
            rawSongSeams.append(soundtrackDurationUs);
        soundtrackDurationUs += std::min(song.durationUs, std::numeric_limits<Time>::max() - soundtrackDurationUs);
        if (soundtrackDurationUs == std::numeric_limits<Time>::max())
            break;
    }
    result.durationUs = soundtrackDurationUs;
    if (soundtrackDurationUs > 0) {
        for (const Picture &picture : pictures) {
            if (picture.isVideo() && picture.durationUs > 0) {
                result.durationUs += std::min(picture.durationUs, std::numeric_limits<Time>::max() - result.durationUs);
                if (result.durationUs == std::numeric_limits<Time>::max())
                    break;
            }
        }
    }
    result.songSeams = rawSongSeams;

    auto effectiveEnd = [](const Picture &picture) -> std::optional<Time> {
        if (picture.isVideo()) {
            if (!picture.fixedStartUs)
                return std::nullopt;
            Time end = 0;
            if (qAddOverflow(*picture.fixedStartUs, picture.durationUs, &end))
                return std::numeric_limits<Time>::max();
            return end;
        }
        return picture.fixedEndUs;
    };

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
        const auto start = picture.fixedStartUs;
        const auto end = effectiveEnd(picture);
        if (outsideSoundtrack(start))
            result.conflicts[picture.id].append(Conflict::StartOutOfRange);
        if (outsideSoundtrack(end))
            result.conflicts[picture.id].append(Conflict::EndOutOfRange);
        if (start && end && *end <= *start)
            result.conflicts[picture.id].append(Conflict::NonPositiveSpan);

        if (start) {
            boundaries.append({index, *start,
                               {ZoneAnchorKind::PictureStart, picture.id},
                               normalizeZoneName(picture.startZoneName)});
        }
        if (end) {
            boundaries.append({index + 1, *end,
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
        const auto start = it->fixedStartUs;
        const auto end = effectiveEnd(*it);
        for (const auto &time : {start, end}) {
            if (!time)
                continue;
            if (nextMinimum && *time > *nextMinimum)
                flagOverlap(*it);
        }
        for (const auto &time : {start, end}) {
            if (time && (!nextMinimum || *time < *nextMinimum))
                nextMinimum = time;
        }
    }
    if (result.durationUs == 0 || !result.conflicts.isEmpty())
        return result;
    boundaries.append({pictures.size(), result.durationUs, {}, {}});

    QList<std::pair<Time, Time>> clipIntervals;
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
            Time totalClipDuration = 0;
            qsizetype pictureCount = 0;
            for (qsizetype offset = 0; offset < count; ++offset) {
                const Picture &item = pictures.at(first + offset);
                if (item.isVideo())
                    totalClipDuration += item.durationUs;
                else
                    ++pictureCount;
            }
            const Time zoneDuration = end - start;
            if (totalClipDuration > zoneDuration) {
                for (qsizetype offset = 0; offset < count; ++offset) {
                    const Picture &item = pictures.at(first + offset);
                    if (item.isVideo())
                        flagOverlap(item);
                }
                continue;
            }
            const Time remainingTime = zoneDuration - totalClipDuration;
            const Time quotient = pictureCount > 0 ? remainingTime / pictureCount : 0;
            const Time remainder = pictureCount > 0 ? remainingTime % pictureCount : 0;
            Time position = start;
            qsizetype pictureIndex = 0;
            for (qsizetype offset = 0; offset < count; ++offset) {
                const Picture &item = pictures.at(first + offset);
                Time next = position;
                if (item.isVideo()) {
                    next = position + item.durationUs;
                    clipIntervals.append({position, next});
                } else {
                    next = position + quotient + (pictureIndex < remainder ? 1 : 0);
                    ++pictureIndex;
                }
                zone.pictures.append({item.id, position, next});
                position = next;
            }
        }
        result.zones.append(std::move(zone));
    }
    if (!result.conflicts.isEmpty()) {
        result.zones.clear();
        return result;
    }

    if (!clipIntervals.isEmpty() && !rawSongSeams.isEmpty()) {
        result.songSeams.clear();
        result.songSeams.reserve(rawSongSeams.size());
        for (Time rawSeam : rawSongSeams) {
            Time shifted = rawSeam;
            for (const auto &[clipStart, clipEnd] : clipIntervals) {
                if (clipStart < shifted)
                    shifted += (clipEnd - clipStart);
            }
            result.songSeams.append(shifted);
        }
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
void shiftFixedTime(Picture &picture, Time deltaUs) {
    if (deltaUs == 0)
        return;
    if (picture.fixedStartUs) {
        Time shifted = 0;
        if (!qAddOverflow(*picture.fixedStartUs, deltaUs, &shifted))
            picture.fixedStartUs = shifted;
    }
    if (picture.fixedEndUs && !picture.isVideo()) {
        Time shifted = 0;
        if (!qAddOverflow(*picture.fixedEndUs, deltaUs, &shifted))
            picture.fixedEndUs = shifted;
    }
}

void shiftCrossedFixedTimes(const QList<Picture> &before, QList<Picture> &after,
                            const QStringList &pinnedIds = {}) {
    QHash<QString, qsizetype> oldPos;
    oldPos.reserve(before.size());
    for (qsizetype i = 0; i < before.size(); ++i)
        oldPos.insert(before.at(i).id, i);

    QHash<QString, qsizetype> newPos;
    newPos.reserve(after.size());
    for (qsizetype i = 0; i < after.size(); ++i)
        newPos.insert(after.at(i).id, i);

    for (Picture &item : after) {
        if ((!item.fixedStartUs && !item.fixedEndUs) || pinnedIds.contains(item.id))
            continue;
        const qsizetype itemOld = oldPos.value(item.id, -1);
        const qsizetype itemNew = newPos.value(item.id, -1);
        if (itemOld < 0 || itemNew < 0)
            continue;
        Time delta = 0;
        for (const Picture &other : after) {
            if (!other.isVideo() || other.id == item.id || other.durationUs <= 0)
                continue;
            const qsizetype clipOld = oldPos.value(other.id, -1);
            const qsizetype clipNew = newPos.value(other.id, -1);
            if (clipOld < 0 || clipNew < 0)
                continue;
            const bool wasBefore = clipOld < itemOld;
            const bool isBefore = clipNew < itemNew;
            if (!wasBefore && isBefore)
                delta += other.durationUs;
            else if (wasBefore && !isBefore)
                delta -= other.durationUs;
        }
        shiftFixedTime(item, delta);
    }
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
    shiftCrossedFixedTimes(base, candidate);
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
    const QString leadingId = leading.id;
    if (!leading.fixedStartUs && !leading.fixedEndUs) {
        leading.fixedStartUs = fixedStartUs;
    } else if (leading.fixedStartUs) {
        if (leading.fixedEndUs && !leading.isVideo()) {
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
    shiftCrossedFixedTimes(base, candidate, {leadingId});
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
    const QString leadingId = candidate.at(leading).id;
    candidate[leading].fixedStartUs = *candidate.at(targetSlot).fixedStartUs;
    candidate[leading].startZoneName = candidate.at(targetSlot).startZoneName;
    candidate[targetSlot].fixedStartUs.reset();
    candidate[targetSlot].startZoneName.clear();
    moveGroupToSlot(candidate, indices, targetSlot);
    shiftCrossedFixedTimes(base, candidate, {leadingId});
    return candidate;
}

QList<Picture> editFixedTime(const QList<Picture> &base, qsizetype index, Boundary boundary, Time time) {
    auto candidate = base;
    Picture &picture = candidate[index];
    if (boundary == Boundary::Start) {
        picture.fixedStartUs = time;
        return candidate;
    }
    if (picture.isVideo())
        return base;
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
    if (found->isVideo()) {
        duration = found->durationUs;
        hasEnd = !qAddOverflow(time, found->durationUs, &proposedEnd);
    } else if (found->fixedEndUs) {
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
    shiftCrossedFixedTimes(base, candidate, {pictureId});
    return candidate;
}

QList<Picture> insertPictureWithShift(const QList<Picture> &base, qsizetype index, Picture picture) {
    const qsizetype clamped = std::clamp<qsizetype>(index, 0, base.size());
    auto candidate = base;
    const Time delta = picture.isVideo() ? picture.durationUs : 0;
    candidate.insert(clamped, std::move(picture));
    if (delta > 0) {
        for (qsizetype i = clamped + 1; i < candidate.size(); ++i)
            shiftFixedTime(candidate[i], delta);
    }
    return candidate;
}

QList<Picture> removePicturesWithShift(const QList<Picture> &base, const QStringList &pictureIds) {
    if (pictureIds.isEmpty())
        return base;
    QList<Picture> candidate;
    candidate.reserve(base.size());
    Time removedVideoDuration = 0;
    for (const Picture &picture : base) {
        if (pictureIds.contains(picture.id)) {
            if (picture.isVideo() && picture.durationUs > 0)
                removedVideoDuration += picture.durationUs;
        } else {
            Picture kept = picture;
            if (removedVideoDuration > 0)
                shiftFixedTime(kept, -removedVideoDuration);
            candidate.append(std::move(kept));
        }
    }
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

QList<SoundtrackSegment> deriveSoundtrackSegments(const Derived &timeline, const QList<Picture> &pictures,
                                                  Time soundtrackDurationUs) {
    QList<SoundtrackSegment> segments;
    if (soundtrackDurationUs <= 0 || timeline.durationUs <= 0)
        return segments;

    QHash<QString, bool> isVideoById;
    isVideoById.reserve(pictures.size());
    for (const Picture &picture : pictures)
        isVideoById.insert(picture.id, picture.isVideo());

    QList<std::pair<Time, Time>> clipRanges;
    for (const Zone &zone : timeline.zones) {
        for (const Interval &interval : zone.pictures) {
            if (!isVideoById.value(interval.pictureId, false) || interval.endUs <= interval.startUs)
                continue;
            if (!clipRanges.isEmpty() && interval.startUs <= clipRanges.last().second)
                clipRanges.last().second = std::max(clipRanges.last().second, interval.endUs);
            else
                clipRanges.append({interval.startUs, interval.endUs});
        }
    }

    Time presCursor = 0;
    Time audioCursor = 0;
    for (const auto &[clipStart, clipEnd] : clipRanges) {
        if (clipStart > presCursor && audioCursor < soundtrackDurationUs) {
            const Time len = std::min(clipStart - presCursor, soundtrackDurationUs - audioCursor);
            if (len > 0) {
                SoundtrackSegment seg;
                seg.presStartUs = presCursor;
                seg.presEndUs = presCursor + len;
                seg.soundtrackStartUs = audioCursor;
                seg.soundtrackEndUs = audioCursor + len;
                seg.fadeInUs = audioCursor > 0 ? videoFadeUs : 0;
                seg.fadeOutUs = videoFadeUs;
                if (seg.fadeInUs > 0 && seg.fadeOutUs > 0 && seg.fadeInUs + seg.fadeOutUs > len) {
                    seg.fadeInUs = len / 2;
                    seg.fadeOutUs = len - seg.fadeInUs;
                } else {
                    seg.fadeInUs = std::min(seg.fadeInUs, len);
                    seg.fadeOutUs = std::min(seg.fadeOutUs, len);
                }
                segments.append(seg);
                audioCursor += len;
            }
        }
        presCursor = std::max(presCursor, clipEnd);
    }

    if (presCursor < timeline.durationUs && audioCursor < soundtrackDurationUs) {
        const Time len = std::min(timeline.durationUs - presCursor, soundtrackDurationUs - audioCursor);
        if (len > 0) {
            SoundtrackSegment seg;
            seg.presStartUs = presCursor;
            seg.presEndUs = presCursor + len;
            seg.soundtrackStartUs = audioCursor;
            seg.soundtrackEndUs = audioCursor + len;
            seg.fadeInUs = audioCursor > 0 ? std::min(videoFadeUs, len) : 0;
            seg.fadeOutUs = 0;
            segments.append(seg);
        }
    }

    return segments;
}

SoundtrackState soundtrackStateAt(const QList<SoundtrackSegment> &segments, Time presPositionUs) {
    if (segments.isEmpty())
        return {false, 0, 0.0};

    Time lastSoundtrackPos = 0;
    for (const SoundtrackSegment &seg : segments) {
        if (presPositionUs < seg.presStartUs)
            return {false, lastSoundtrackPos, 0.0};
        if (presPositionUs < seg.presEndUs) {
            const Time offset = presPositionUs - seg.presStartUs;
            const Time remaining = seg.presEndUs - presPositionUs;
            double gain = 1.0;
            if (seg.fadeInUs > 0 && offset < seg.fadeInUs)
                gain = std::min(gain, double(offset) / double(seg.fadeInUs));
            if (seg.fadeOutUs > 0 && remaining < seg.fadeOutUs)
                gain = std::min(gain, double(remaining) / double(seg.fadeOutUs));
            return {true, seg.soundtrackStartUs + offset, std::clamp(gain, 0.0, 1.0)};
        }
        lastSoundtrackPos = seg.soundtrackEndUs;
    }
    return {false, lastSoundtrackPos, 0.0};
}

}

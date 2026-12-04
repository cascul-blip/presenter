#include "timeline.h"

#include <QTextStream>
#include <algorithm>
#include <cstdlib>

namespace {
using Timeline::Conflict;
using Timeline::Picture;
using Timeline::Time;

QString fixedTime(const std::optional<Time> &value) {
    return value ? QString::number(*value) : QStringLiteral("unset");
}

QString conflictNames(const QList<Conflict> &conflicts) {
    QStringList names;
    for (const auto conflict : conflicts) {
        switch (conflict) {
        case Conflict::StartOutOfRange: names.append("start out of range"); break;
        case Conflict::EndOutOfRange: names.append("end out of range"); break;
        case Conflict::NonPositiveSpan: names.append("non-positive span"); break;
        case Conflict::Overlap: names.append("overlap"); break;
        }
    }
    return names.isEmpty() ? QStringLiteral("none") : names.join(", ");
}

QList<Conflict> expectedConflicts(const QList<Picture> &pictures, qsizetype index, Time duration) {
    const auto &picture = pictures.at(index);
    QList<Conflict> expected;
    const auto outOfRange = [duration](const std::optional<Time> &time) {
        return time && (*time < 0 || *time > duration);
    };
    if (outOfRange(picture.fixedStartUs))
        expected.append(Conflict::StartOutOfRange);
    if (outOfRange(picture.fixedEndUs))
        expected.append(Conflict::EndOutOfRange);
    if (picture.fixedStartUs && picture.fixedEndUs && *picture.fixedStartUs >= *picture.fixedEndUs)
        expected.append(Conflict::NonPositiveSpan);

    for (qsizetype otherIndex = 0; otherIndex < pictures.size(); ++otherIndex) {
        if (otherIndex == index)
            continue;
        const auto &other = pictures.at(otherIndex);
        for (const auto &ownTime : {picture.fixedStartUs, picture.fixedEndUs}) {
            for (const auto &otherTime : {other.fixedStartUs, other.fixedEndUs}) {
                if (ownTime && otherTime &&
                    (index < otherIndex ? *ownTime > *otherTime : *ownTime < *otherTime)) {
                    expected.append(Conflict::Overlap);
                    return expected;
                }
            }
        }
    }
    return expected;
}

void printInput(const QList<Picture> &pictures, Time duration) {
    QTextStream err(stderr);
    err << "Soundtrack duration " << duration << " us\n";
    for (const auto &picture : pictures)
        err << "Picture " << picture.id << " start=" << fixedTime(picture.fixedStartUs)
            << ", end=" << fixedTime(picture.fixedEndUs) << " us\n";
}

bool check(const QList<Timeline::Song> &songs, const QList<Picture> &pictures) {
    const Time duration = songs.first().durationUs;
    const auto derived = Timeline::deriveTimeline(songs, pictures);
    qsizetype expectedEntries = 0;
    for (qsizetype index = 0; index < pictures.size(); ++index) {
        const auto &picture = pictures.at(index);
        const auto expected = expectedConflicts(pictures, index, duration);
        const auto actual = derived.conflicts.value(picture.id);
        if (!expected.isEmpty())
            ++expectedEntries;
        if (actual.size() != expected.size() || !std::all_of(expected.cbegin(), expected.cend(),
                [&actual](Conflict conflict) { return actual.contains(conflict); })) {
            printInput(pictures, duration);
            QTextStream(stderr) << "Picture " << picture.id << " expected " << conflictNames(expected)
                                << ", got " << conflictNames(actual) << '\n';
            return false;
        }
    }
    if (derived.conflicts.size() != expectedEntries || (expectedEntries > 0 && !derived.zones.isEmpty())) {
        printInput(pictures, duration);
        QTextStream(stderr) << "Expected " << expectedEntries << " conflicting Picture entries, got "
                            << derived.conflicts.size() << ". Derived Zones: " << derived.zones.size() << '\n';
        return false;
    }
    return true;
}

bool enumerate(const QList<Timeline::Song> &songs, const QList<std::optional<Time>> &times,
               QList<Picture> &pictures, qsizetype index, quint64 &checked) {
    if (index == pictures.size()) {
        ++checked;
        return check(songs, pictures);
    }
    for (const auto &start : times) {
        for (const auto &end : times) {
            pictures[index].fixedStartUs = start;
            pictures[index].fixedEndUs = end;
            if (!enumerate(songs, times, pictures, index + 1, checked))
                return false;
        }
    }
    return true;
}
}

int main() {
    quint64 checked = 0;
    for (Time duration = 1; duration <= 4; ++duration) {
        const QList<Timeline::Song> songs{{{}, {}, duration}};
        QList<std::optional<Time>> times{std::nullopt};
        for (Time time = -1; time <= duration + 1; ++time)
            times.append(time);

        QList<Picture> pictures;
        for (qsizetype count = 0; count <= 3; ++count) {
            if (!enumerate(songs, times, pictures, 0, checked))
                return EXIT_FAILURE;
            if (count < 3)
                pictures.append(Picture{QString::number(count + 1), {}, {}});
        }
    }
    QTextStream(stdout) << "PASS: Timing Conflict detection across " << checked << " layouts\n";
}

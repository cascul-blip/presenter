#include <QDir>
#include <QImage>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "test_helpers.h"

class TimelineTests : public QObject {
    Q_OBJECT

private slots:
    void pictureDragPreviewsTheFrozenOrderAndSavesOnlyOnDrop() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::red);
        const QString first = dir.filePath("First.jpg");
        const QString middle = dir.filePath("Middle.png");
        const QString last = dir.filePath("Last.png");
        QVERIFY(image.save(first, "JPEG"));
        QVERIFY(image.save(middle, "PNG"));
        QVERIFY(image.save(last, "PNG"));
        backend.importPictureUrls({QUrl::fromLocalFile(first), QUrl::fromLocalFile(middle), QUrl::fromLocalFile(last)});
        QCOMPARE(backend.project().pictures.size(), 3);

        const QString track = dir.filePath("Music.wav");
        QVERIFY(write(track, "sample"));
        backend.importSongUrls({QUrl::fromLocalFile(track)});
        runner.completeProbe(10'000'000);

        // A Project may already have Fixed Times when its Pictures are reordered.
        const QString manifest = QDir(picker.folder).filePath("presenter.json");
        QJsonObject data = readCatalog(manifest);
        QJsonArray pictures = data.value("pictures").toArray();
        QJsonObject pinned = pictures.at(1).toObject();
        pinned.insert("fixedStartUs", 4'000'000);
        pinned.insert("fixedEndUs", 6'000'000);
        pictures.replace(1, pinned);
        data.insert("pictures", pictures);
        QVERIFY(write(manifest, QJsonDocument(data).toJson()));

        backend.openRecentProject(picker.folder);
        const QByteArray before = read(manifest);
        const auto order = backend.pictures();
        const QString firstId = order.at(0).toMap().value("id").toString();
        const QString pinnedId = order.at(1).toMap().value("id").toString();
        const QString lastId = order.at(2).toMap().value("id").toString();
        QCOMPARE(order.at(0).toMap().value("endUs").toLongLong(), 4'000'000);
        QCOMPARE(order.at(2).toMap().value("startUs").toLongLong(), 6'000'000);

        auto startDuringDrag = [&](const QString &id) {
            return backend.pictureDragPreview().value(id).toMap().value("startUs").toLongLong();
        };
        QSignalSpy saves(&backend, &Backend::timelineChanged);
        QVERIFY(backend.beginPictureDrag(firstId));
        backend.previewPictureDrag(3);
        QCOMPARE(backend.pictureInsertionSlot(), 3);
        QCOMPARE(startDuringDrag(firstId), 8'000'000);
        QCOMPARE(startDuringDrag(lastId), 6'000'000);
        QCOMPARE(backend.pictures(), order);

        backend.previewPictureDrag(2);
        QCOMPARE(startDuringDrag(firstId), 6'000'000);
        QCOMPARE(startDuringDrag(lastId), 8'000'000);
        backend.cancelPictureDrag();
        QCOMPARE(backend.pictureInsertionSlot(), -1);
        QCOMPARE(saves.count(), 0);
        QCOMPARE(read(manifest), before);

        QVERIFY(backend.beginPictureDrag(firstId));
        backend.previewPictureDrag(3);
        backend.commitPictureDrag();
        QCOMPARE(saves.count(), 1);
        QCOMPARE(backend.project().pictures.at(0).id, pinnedId);
        QCOMPARE(backend.project().pictures.at(1).id, lastId);
        QCOMPARE(backend.project().pictures.at(2).id, firstId);

        backend.closeProject();
        backend.openRecentProject(picker.folder);
        QCOMPARE(backend.project().pictures.at(2).id, firstId);
        QCOMPARE(backend.pictures().at(2).toMap().value("startUs").toLongLong(), 8'000'000);
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 4'000'000);

        data = readCatalog(manifest);
        pictures = data.value("pictures").toArray();
        pinned = pictures.at(0).toObject();
        pinned.insert("fixedEndUs", 4'000'000);
        pictures.replace(0, pinned);
        data.insert("pictures", pictures);
        QVERIFY(write(manifest, QJsonDocument(data).toJson()));
        backend.openRecentProject(picker.folder);
        QVERIFY(backend.timeline().zones.isEmpty());
        QCOMPARE(backend.timeline().durationUs, 10'000'000);
    }


    void fixedEndsReorderResplitZonesAndPreserveConflictsAcrossSoundtrackChanges() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();
        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString picture = dir.filePath("Slide.png");
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        const QString a = backend.project().pictures.at(0).id;
        backend.reusePicture(a);
        const QString b = backend.project().pictures.at(1).id;
        backend.reusePicture(b);
        const QString c = backend.project().pictures.at(2).id;
        const QString first = dir.filePath("First.wav");
        const QString second = dir.filePath("Second.wav");
        QVERIFY(write(first, "one"));
        QVERIFY(write(second, "two"));
        backend.importSongUrls({QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)});
        runner.completeProbe(10'000'000);
        runner.completeProbe(10'000'000);

        const auto flexible = backend.pictures();
        backend.toggleFixedTime(a, false, true);
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 6'666'667);
        for (qsizetype i = 0; i < flexible.size(); ++i) {
            QCOMPARE(backend.pictures().at(i).toMap().value("startUs"), flexible.at(i).toMap().value("startUs"));
            QCOMPARE(backend.pictures().at(i).toMap().value("endUs"), flexible.at(i).toMap().value("endUs"));
        }
        backend.toggleFixedTime(a, false, false);
        QCOMPARE(backend.pictures(), flexible);
        backend.toggleFixedTime(a, false, true);
        backend.toggleFixedTime(b, true, true);
        backend.setFixedTime(b, true, 10'000'000);
        QVERIFY(backend.exportReady());

        backend.setFixedTime(a, false, 16'000'000);
        QCOMPARE(backend.project().pictures.at(0).id, b);
        QCOMPARE(backend.project().pictures.at(1).id, a);
        QCOMPARE(backend.project().pictures.at(2).id, c);
        QCOMPARE(backend.timeline().zones.first().endUs, 10'000'000);
        QVERIFY(backend.timeline().zones.first().pictures.isEmpty());
        QCOMPARE(backend.pictures().at(0).toMap().value("endUs").toLongLong(), 13'000'000);
        QCOMPARE(backend.pictures().at(1).toMap().value("startUs").toLongLong(), 13'000'000);
        QCOMPARE(backend.pictures().at(1).toMap().value("endUs").toLongLong(), 16'000'000);
        QCOMPARE(backend.pictures().at(2).toMap().value("startUs").toLongLong(), 16'000'000);

        backend.snapFixedTime(a, false, 10'000'000);
        QCOMPARE(backend.project().pictures.at(0).id, a);
        backend.setFixedTime(b, false, 18'000'000);
        backend.setFixedTime(a, false, 16'000'000);
        QCOMPARE(backend.project().pictures.at(0).id, b);
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 18'000'000);
        QCOMPARE(backend.project().pictures.at(1).fixedEndUs.value_or(-1), 16'000'000);
        QVERIFY(backend.timeline().conflicts.value(a).contains(Timeline::Conflict::Overlap));
        QVERIFY(backend.timeline().conflicts.value(b).contains(Timeline::Conflict::Overlap));
        QVERIFY(!backend.timeline().conflicts.contains(c));
        QVERIFY(!backend.exportReady());
        QVERIFY(backend.timeline().zones.isEmpty());
        QCOMPARE(backend.songSeams().size(), 1);
        backend.snapFixedTime(a, false, 10'000'000);
        QVERIFY(backend.exportReady());

        backend.removeSong(1);
        QVERIFY(backend.timeline().conflicts.value(b).contains(Timeline::Conflict::EndOutOfRange));
        QVERIFY(!backend.exportReady());
        backend.removeSong(0);
        QVERIFY(backend.timeline().conflicts.isEmpty());
        QVERIFY(backend.timeline().zones.isEmpty());
        backend.toggleFixedTime(b, false, false);
        backend.setFixedTime(b, false, 0);
        backend.closeProject();
        backend.openRecentProject(picker.folder);
        QCOMPARE(backend.project().pictures.at(1).fixedEndUs.value_or(-1), 18'000'000);
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 10'000'000);
        QVERIFY(!backend.exportReady());
        backend.importSongUrls({QUrl::fromLocalFile(second)});
        runner.completeProbe(20'000'000);
        QVERIFY(backend.exportReady());
        backend.setFixedTime(a, true, -1);
        QVERIFY(backend.timeline().conflicts.value(a).contains(Timeline::Conflict::StartOutOfRange));
        backend.toggleFixedTime(a, true, false);
        QVERIFY(backend.exportReady());
    }


    void fixedStartDragSnapsReordersAndShiftsBothBoundariesOnDrop() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"a", "media/a.png", "A", {}, {}},
            {"b", "media/b.png", "B", 4'000'000, 5'000'000},
            {"c", "media/c.png", "C", 9'000'000, {}},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 8'000'000},
            {"media/two.wav", "Two", 4'000'000},
            {"media/three.wav", "Three", 12'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);
        const QByteArray saved = read(QDir(folder).filePath("presenter.json"));

        QVERIFY(backend.beginPictureDrag("b"));
        backend.previewFixedPictureDrag(3, 9'000'000, 2'000'000);
        auto preview = backend.pictureDragPreview().value("b").toMap();
        QCOMPARE(preview.value("startUs").toLongLong(), 8'000'000);
        QCOMPARE(preview.value("endUs").toLongLong(), 9'000'000);
        backend.previewFixedPictureDrag(1, 13'000'000, 2'000'000);
        preview = backend.pictureDragPreview().value("b").toMap();
        QCOMPARE(preview.value("startUs").toLongLong(), 12'000'000);
        QCOMPARE(preview.value("endUs").toLongLong(), 13'000'000);
        QCOMPARE(backend.pictureInsertionSlot(), 3);
        QCOMPARE(read(QDir(folder).filePath("presenter.json")), saved);
        QVERIFY(backend.exportReady());
        QSignalSpy commits(&backend, &Backend::timelineChanged);
        backend.commitPictureDrag();
        QCOMPARE(commits.count(), 1);
        QCOMPARE(backend.project().pictures.at(2).id, QString("b"));
        QCOMPARE(backend.project().pictures.at(2).fixedStartUs.value_or(-1), 12'000'000);
        QCOMPARE(backend.project().pictures.at(2).fixedEndUs.value_or(-1), 13'000'000);
        QVERIFY(backend.timeline().zones.last().pictures.isEmpty());
        backend.moveSong(2, 1);
        QCOMPARE(backend.songSeams().at(1).toLongLong(), 20'000'000);
        QCOMPARE(backend.project().pictures.at(2).fixedStartUs.value_or(-1), 12'000'000);
    }


    void fixedStartDragSnapsEndBoundaryToSongSeam() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"a", "media/a.png", "A", {}, {}},
            {"b", "media/b.png", "B", 2'000'000, 4'000'000},
            {"c", "media/c.png", "C", {}, {}},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 8'000'000},
            {"media/two.wav", "Two", 4'000'000},
            {"media/three.wav", "Three", 8'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);

        QVERIFY(backend.beginPictureDrag("b"));
        // Start at 5.5s (2.5s from seam 8s) -> end at 7.5s (0.5s from seam 8s, within 1s tolerance).
        backend.previewFixedPictureDrag(2, 5'500'000, 1'000'000);
        auto preview = backend.pictureDragPreview().value("b").toMap();
        QCOMPARE(preview.value("startUs").toLongLong(), 6'000'000);
        QCOMPARE(preview.value("endUs").toLongLong(), 8'000'000);

        // Start at 9.5s (1.5s from seam 8s) -> end at 11.5s (0.5s from seam 12s): end wins as closest boundary.
        backend.previewFixedPictureDrag(2, 9'500'000, 2'000'000);
        preview = backend.pictureDragPreview().value("b").toMap();
        QCOMPARE(preview.value("startUs").toLongLong(), 10'000'000);
        QCOMPARE(preview.value("endUs").toLongLong(), 12'000'000);

        // Start at 8.4s (0.4s from seam 8s) -> end at 10.4s (1.6s from seam 12s): start wins as closest boundary.
        backend.previewFixedPictureDrag(2, 8'400'000, 2'000'000);
        preview = backend.pictureDragPreview().value("b").toMap();
        QCOMPARE(preview.value("startUs").toLongLong(), 8'000'000);
        QCOMPARE(preview.value("endUs").toLongLong(), 10'000'000);

        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 8'000'000);
        QCOMPARE(backend.project().pictures.at(1).fixedEndUs.value_or(-1), 10'000'000);
    }


    void timelineMoveWithFixedStartAndFixedStartTransferPreserveExpectedInvariants() {
        const QList<Timeline::Picture> base = {
            {"p1", "a.png", "P1", {}, {}},
            {"p2", "b.png", "P2", {}, {}},
            {"p3", "c.png", "P3", {}, {}},
            {"p4", "d.png", "P4", 10'000'000, 12'000'000},
            {"p5", "e.png", "P5", {}, 15'000'000},
            {"p6", "f.png", "P6", 16'000'000, {}},
        };

        // Moving a fully flexible picture with Fixed Start sets fixedStartUs and moves to the visual slot.
        const auto moveForward = Timeline::previewMoveWithFixedStart(base, "p1", 2, 5'000'000);
        QCOMPARE(moveForward.at(0).id, QString("p2"));
        QCOMPARE(moveForward.at(1).id, QString("p1"));
        QCOMPARE(moveForward.at(1).fixedStartUs.value_or(-1), 5'000'000);
        QVERIFY(!moveForward.at(1).fixedEndUs.has_value());

        const auto moveBackward = Timeline::previewMoveWithFixedStart(base, "p3", 0, 2'000'000);
        QCOMPARE(moveBackward.at(0).id, QString("p3"));
        QCOMPARE(moveBackward.at(0).fixedStartUs.value_or(-1), 2'000'000);

        // FixedEnd-only and FixedStart pictures are ignored by previewMoveWithFixedStart.
        QCOMPARE(Timeline::previewMoveWithFixedStart(base, "p5", 2, 5'000'000), base);
        QCOMPARE(Timeline::previewMoveWithFixedStart(base, "p4", 0, 5'000'000), base);
        QCOMPARE(Timeline::previewMoveWithFixedStart(base, "missing", 0, 5'000'000), base);
        QCOMPARE(Timeline::previewMoveWithFixedStart(base, "p1", -1, 5'000'000), base);
        QCOMPARE(Timeline::previewMoveWithFixedStart(base, "p1", 7, 5'000'000), base);

        // Transfer Fixed Start onto a picture with both Fixed Start and Fixed End:
        // p1 gets 10s fixed start, p4 loses fixed start while keeping 12s fixed end.
        const auto transferredWithEnd = Timeline::previewFixedStartTransfer(base, "p1", 3);
        QCOMPARE(transferredWithEnd.at(2).id, QString("p1"));
        QCOMPARE(transferredWithEnd.at(2).fixedStartUs.value_or(-1), 10'000'000);
        QVERIFY(!transferredWithEnd.at(2).fixedEndUs.has_value());
        QCOMPARE(transferredWithEnd.at(3).id, QString("p4"));
        QVERIFY(!transferredWithEnd.at(3).fixedStartUs.has_value());
        QCOMPARE(transferredWithEnd.at(3).fixedEndUs.value_or(-1), 12'000'000);

        // Transfer Fixed Start from a picture before target vs after target.
        const QList<Timeline::Picture> afterTargetBase = {
            {"a", "a.png", "A", 4'000'000, {}},
            {"b", "b.png", "B", {}, {}},
        };
        const auto transferredBackward = Timeline::previewFixedStartTransfer(afterTargetBase, "b", 0);
        QCOMPARE(transferredBackward.at(0).id, QString("b"));
        QCOMPARE(transferredBackward.at(0).fixedStartUs.value_or(-1), 4'000'000);
        QCOMPARE(transferredBackward.at(1).id, QString("a"));
        QVERIFY(!transferredBackward.at(1).fixedStartUs.has_value());

        // Guards: FixedEnd-only source, non-FixedStart target, self-target, invalid bounds.
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p5", 3), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p4", 5), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p1", 1), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p6", 5), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p1", -1), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, "p1", 6), base);
    }


    void timelineBulkMoveSongSeamEmptyZoneAndFixedStartTransferPreserveInvariants() {
        const QList<Timeline::Picture> base = {
            {"p1", "a.png", "P1", {}, {}},
            {"p2", "b.png", "P2", {}, {}},
            {"p3", "c.png", "P3", {}, {}},
            {"p4", "d.png", "P4", 10'000'000, 12'000'000},
            {"p5", "e.png", "P5", {}, 15'000'000},
            {"p6", "f.png", "P6", 16'000'000, {}},
        };

        // 1. Plain multi-Picture move: preserves relative timeline order regardless of input ID order,
        // and preserves all Fixed Times untouched.
        const auto moveForward = Timeline::previewMove(base, QStringList{"p3", "p1"}, 5);
        QCOMPARE(moveForward.size(), 6);
        QCOMPARE(moveForward.at(0).id, QString("p2"));
        QCOMPARE(moveForward.at(1).id, QString("p4"));
        QCOMPARE(moveForward.at(2).id, QString("p5"));
        QCOMPARE(moveForward.at(3).id, QString("p1"));
        QCOMPARE(moveForward.at(4).id, QString("p3"));
        QCOMPARE(moveForward.at(5).id, QString("p6"));

        const auto moveBackward = Timeline::previewMove(base, QStringList{"p5", "p3"}, 1);
        QCOMPARE(moveBackward.at(0).id, QString("p1"));
        QCOMPARE(moveBackward.at(1).id, QString("p3"));
        QCOMPARE(moveBackward.at(2).id, QString("p5"));
        QCOMPARE(moveBackward.at(2).fixedEndUs.value_or(-1), 15'000'000);
        QCOMPARE(moveBackward.at(3).id, QString("p2"));
        QCOMPARE(moveBackward.at(4).id, QString("p4"));
        QCOMPARE(moveBackward.at(5).id, QString("p6"));

        // Guards for previewMove with QStringList.
        QCOMPARE(Timeline::previewMove(base, QStringList{}, 2), base);
        QCOMPARE(Timeline::previewMove(base, QStringList{"missing"}, 2), base);
        QCOMPARE(Timeline::previewMove(base, QStringList{"p1", "p2"}, -1), base);
        QCOMPARE(Timeline::previewMove(base, QStringList{"p1", "p2"}, 7), base);

        // 2. previewBulkMoveToTime:
        // (a) All-flexible group sets Fixed Start on leading Picture and leaves trailing Pictures flexible.
        const auto seamFlexible = Timeline::previewBulkMoveToTime(base, QStringList{"p3", "p1"}, 3, 6'000'000);
        QCOMPARE(seamFlexible.at(0).id, QString("p2"));
        QCOMPARE(seamFlexible.at(1).id, QString("p1"));
        QCOMPARE(seamFlexible.at(1).fixedStartUs.value_or(-1), 6'000'000);
        QVERIFY(!seamFlexible.at(1).fixedEndUs.has_value());
        QCOMPARE(seamFlexible.at(2).id, QString("p3"));
        QVERIFY(!seamFlexible.at(2).fixedStartUs.has_value());
        QVERIFY(!seamFlexible.at(2).fixedEndUs.has_value());

        // (b) Leading Picture has Fixed Start + Fixed End: snaps Fixed Start and shifts Fixed End
        // to preserve duration, while preserving non-leading Pictures' Fixed Times or flexibility.
        const auto seamLeadingP4 = Timeline::previewBulkMoveToTime(base, QStringList{"p5", "p4", "p6"}, 0, 4'000'000);
        QCOMPARE(seamLeadingP4.at(0).id, QString("p4"));
        QCOMPARE(seamLeadingP4.at(0).fixedStartUs.value_or(-1), 4'000'000);
        QCOMPARE(seamLeadingP4.at(0).fixedEndUs.value_or(-1), 6'000'000);
        QCOMPARE(seamLeadingP4.at(1).id, QString("p5"));
        QVERIFY(!seamLeadingP4.at(1).fixedStartUs.has_value());
        QCOMPARE(seamLeadingP4.at(1).fixedEndUs.value_or(-1), 15'000'000);
        QCOMPARE(seamLeadingP4.at(2).id, QString("p6"));
        QCOMPARE(seamLeadingP4.at(2).fixedStartUs.value_or(-1), 16'000'000);

        // (c) Leading Picture has Fixed End only: plain slot reorder without setting Fixed Start.
        const auto seamFixedEndOnly = Timeline::previewBulkMoveToTime(base, QStringList{"p5", "p6"}, 0, 3'000'000);
        QCOMPARE(seamFixedEndOnly.at(0).id, QString("p5"));
        QVERIFY(!seamFixedEndOnly.at(0).fixedStartUs.has_value());
        QCOMPARE(seamFixedEndOnly.at(0).fixedEndUs.value_or(-1), 15'000'000);
        QCOMPARE(seamFixedEndOnly.at(1).id, QString("p6"));
        QCOMPARE(seamFixedEndOnly.at(1).fixedStartUs.value_or(-1), 16'000'000);

        // 3. previewFixedStartTransfer with QStringList:
        // Flexible leading Picture + target with Fixed Start transfers Fixed Start to leading Picture,
        // clears Fixed Start on target (preserving target's Fixed End), and inserts group before target.
        const auto transferred = Timeline::previewFixedStartTransfer(base, QStringList{"p2", "p1"}, 3);
        QCOMPARE(transferred.at(0).id, QString("p3"));
        QCOMPARE(transferred.at(1).id, QString("p1"));
        QCOMPARE(transferred.at(1).fixedStartUs.value_or(-1), 10'000'000);
        QVERIFY(!transferred.at(1).fixedEndUs.has_value());
        QCOMPARE(transferred.at(2).id, QString("p2"));
        QVERIFY(!transferred.at(2).fixedStartUs.has_value());
        QCOMPARE(transferred.at(3).id, QString("p4"));
        QVERIFY(!transferred.at(3).fixedStartUs.has_value());
        QCOMPARE(transferred.at(3).fixedEndUs.value_or(-1), 12'000'000);

        // Non-leading Picture's Fixed Time is preserved during Fixed Start transfer.
        const auto transferredWithNonLeadingFixed =
            Timeline::previewFixedStartTransfer(base, QStringList{"p1", "p5"}, 3);
        QCOMPARE(transferredWithNonLeadingFixed.at(2).id, QString("p1"));
        QCOMPARE(transferredWithNonLeadingFixed.at(2).fixedStartUs.value_or(-1), 10'000'000);
        QCOMPARE(transferredWithNonLeadingFixed.at(3).id, QString("p5"));
        QCOMPARE(transferredWithNonLeadingFixed.at(3).fixedEndUs.value_or(-1), 15'000'000);
        QCOMPARE(transferredWithNonLeadingFixed.at(4).id, QString("p4"));
        QVERIFY(!transferredWithNonLeadingFixed.at(4).fixedStartUs.has_value());

        // Guards: target inside selection, non-flexible leading Picture, non-FixedStart target, invalid bounds.
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p1", "p4"}, 3), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p4", "p5"}, 5), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p5", "p6"}, 3), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p1", "p2"}, 2), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p1", "p2"}, -1), base);
        QCOMPARE(Timeline::previewFixedStartTransfer(base, QStringList{"p1", "p2"}, 6), base);
    }


    void timelineZoneNamesAttachToOpeningBoundariesAndTransferOnFixedStartTransfer() {
        QCOMPARE(Timeline::normalizeZoneName("  Intro\nPart 1  "), QString("Intro Part 1"));
        QCOMPARE(Timeline::normalizeZoneName("  Intro\r\nPart 2  "), QString("Intro  Part 2"));
        QCOMPARE(Timeline::normalizeZoneName("   \n\t "), QString());

        const QList<Timeline::Song> songs{{"media/one.wav", "One", 30'000'000}};
        QList<Timeline::Picture> pictures{
            {"p1", "media/1.png", "1", {}, 10'000'000, QString(), "Gap"},
            {"p2", "media/2.png", "2", 15'000'000, {}, "Chorus", QString()},
            {"p3", "media/3.png", "3", {}, {}},
        };
        const auto derived = Timeline::deriveTimeline(songs, pictures, "Opening");
        QCOMPARE(derived.zones.size(), 3);

        QCOMPARE(derived.zones.at(0).name, QString("Opening"));
        QCOMPARE(derived.zones.at(0).opener.kind, Timeline::ZoneAnchorKind::TimelineStart);
        QVERIFY(derived.zones.at(0).opener.pictureId.isEmpty());

        QCOMPARE(derived.zones.at(1).name, QString("Gap"));
        QCOMPARE(derived.zones.at(1).opener.kind, Timeline::ZoneAnchorKind::PictureEnd);
        QCOMPARE(derived.zones.at(1).opener.pictureId, QString("p1"));
        QVERIFY(derived.zones.at(1).pictures.isEmpty());

        QCOMPARE(derived.zones.at(2).name, QString("Chorus"));
        QCOMPARE(derived.zones.at(2).opener.kind, Timeline::ZoneAnchorKind::PictureStart);
        QCOMPARE(derived.zones.at(2).opener.pictureId, QString("p2"));

        // Coincident boundaries: PictureStart at 0:00 shadows TimelineStart; PictureStart == prev PictureEnd shadows PictureEnd.
        QList<Timeline::Picture> shadowed{
            {"p1", "media/1.png", "1", 0, 10'000'000, "First", "ShadowedEnd"},
            {"p2", "media/2.png", "2", 10'000'000, {}, "Second", QString()},
        };
        const auto derivedShadowed = Timeline::deriveTimeline(songs, shadowed, "ShadowedInitial");
        QCOMPARE(derivedShadowed.zones.size(), 2);
        QCOMPARE(derivedShadowed.zones.at(0).name, QString("First"));
        QCOMPARE(derivedShadowed.zones.at(0).opener.kind, Timeline::ZoneAnchorKind::PictureStart);
        QCOMPARE(derivedShadowed.zones.at(0).opener.pictureId, QString("p1"));
        QCOMPARE(derivedShadowed.zones.at(1).name, QString("Second"));
        QCOMPARE(derivedShadowed.zones.at(1).opener.kind, Timeline::ZoneAnchorKind::PictureStart);
        QCOMPARE(derivedShadowed.zones.at(1).opener.pictureId, QString("p2"));

        // FixedStart transfer carries startZoneName from target to leading flexible Picture.
        const auto transferred = Timeline::previewFixedStartTransfer(pictures, "p3", 1);
        QCOMPARE(transferred.at(1).id, QString("p3"));
        QCOMPARE(transferred.at(1).fixedStartUs, std::optional<Timeline::Time>(15'000'000));
        QCOMPARE(transferred.at(1).startZoneName, QString("Chorus"));
        QCOMPARE(transferred.at(2).id, QString("p2"));
        QVERIFY(!transferred.at(2).fixedStartUs.has_value());
        QCOMPARE(transferred.at(2).startZoneName, QString());
    }


    void storyboardPlacesSongSeamsInsideContainingZonesBetweenBoundaryZonesAndAfterUnscheduledRows() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"a", "media/a.png", "A", {}, {}},
            {"b", "media/b.png", "B", {}, {}},
            {"c", "media/c.png", "C", {}, {}},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 6'000'000},
            {"media/two.wav", "Two", 6'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);

        // Seam strictly inside a flexible zone (6s inside 0..12s) sits inside that zone's segments
        // between [A (0..4s), B (4..8s)] and [C (8..12s)], with slot = 2.
        QVariantList rows = backend.storyboard();
        QCOMPARE(rows.size(), 1);
        const QVariantMap zone0 = rows.at(0).toMap();
        QCOMPARE(zone0.value("kind").toString(), QString("zone"));
        QCOMPARE(zone0.value("timed").toBool(), true);
        QCOMPARE(zone0.value("startUs").toLongLong(), 0);
        QCOMPARE(zone0.value("endUs").toLongLong(), 12'000'000);
        const QVariantList segments = zone0.value("segments").toList();
        QCOMPARE(segments.size(), 3);
        QCOMPARE(segments.at(0).toMap().value("kind").toString(), QString("pictures"));
        QCOMPARE(segments.at(0).toMap().value("pictures").toList().size(), 2);
        QCOMPARE(segments.at(1).toMap().value("kind").toString(), QString("seam"));
        QCOMPARE(segments.at(1).toMap().value("timeUs").toLongLong(), 6'000'000);
        QCOMPARE(segments.at(1).toMap().value("slot").toInt(), 2);
        QCOMPARE(segments.at(2).toMap().value("kind").toString(), QString("pictures"));
        QCOMPARE(segments.at(2).toMap().value("pictures").toList().size(), 1);
        QCOMPARE(segments.at(2).toMap().value("pictures").toList().at(0).toMap().value("id").toString(), QString("c"));

        // Seam on the boundary between two zones appears between Zone 1 and Zone 2.
        backend.setFixedTime("b", true, 6'000'000);
        rows = backend.storyboard();
        QCOMPARE(rows.size(), 3);
        QCOMPARE(rows.at(0).toMap().value("kind").toString(), QString("zone"));
        QCOMPARE(rows.at(0).toMap().value("index").toInt(), 0);
        QCOMPARE(rows.at(0).toMap().value("endUs").toLongLong(), 6'000'000);
        QCOMPARE(rows.at(1).toMap().value("kind").toString(), QString("seam"));
        QCOMPARE(rows.at(1).toMap().value("timeUs").toLongLong(), 6'000'000);
        QCOMPARE(rows.at(1).toMap().value("slot").toInt(), 1);
        QCOMPARE(rows.at(2).toMap().value("kind").toString(), QString("zone"));
        QCOMPARE(rows.at(2).toMap().value("index").toInt(), 1);
        QCOMPARE(rows.at(2).toMap().value("startUs").toLongLong(), 6'000'000);

        // Empty zones due to a timing conflict: unscheduled row appears before seam rows.
        backend.setFixedTime("a", true, 7'000'000);
        QVERIFY(backend.timeline().zones.isEmpty());
        rows = backend.storyboard();
        QCOMPARE(rows.size(), 2);
        QCOMPARE(rows.at(0).toMap().value("kind").toString(), QString("zone"));
        QCOMPARE(rows.at(0).toMap().value("timed").toBool(), false);
        QCOMPARE(rows.at(1).toMap().value("kind").toString(), QString("seam"));
        QCOMPARE(rows.at(1).toMap().value("timeUs").toLongLong(), 6'000'000);
    }


    void backendRenamesZonesWithNumberingUndoLifecycleAndPreservation() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"p1", "media/p1.png", "P1", {}, 4'000'000},
            {"p2", "media/p2.png", "P2", 8'000'000, {}},
            {"p3", "media/p3.png", "P3", {}, {}},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 12'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);

        // Zones initially: [0] P1 (0..4s, unnamed -> Zone 1), [1] Empty (4..8s, defaultNumber 0), [2] P2,P3 (8..12s, Zone 2).
        auto timedZones = [&]() {
            QList<QVariantMap> result;
            for (const auto &row : backend.storyboard()) {
                const auto map = row.toMap();
                if (map.value("kind") == "zone" && map.value("timed").toBool())
                    result.append(map);
            }
            return result;
        };
        auto zones = timedZones();
        QCOMPARE(zones.size(), 3);
        QCOMPARE(zones.at(0).value("defaultNumber").toInt(), 1);
        QCOMPARE(zones.at(1).value("defaultNumber").toInt(), 0);
        QCOMPARE(zones.at(2).value("defaultNumber").toInt(), 2);

        // Renaming Zone 0 (TimelineStart) updates its name, persists, is undoable, and renumbers Zone 2 down to Zone 1.
        backend.renameZone(0, "  Intro \n Act  ");
        QCOMPARE(backend.project().initialZoneName, QString("Intro   Act"));
        zones = timedZones();
        QCOMPARE(zones.at(0).value("name").toString(), QString("Intro   Act"));
        QCOMPARE(zones.at(0).value("defaultNumber").toInt(), 1);
        QCOMPARE(zones.at(2).value("defaultNumber").toInt(), 1);
        QVERIFY(backend.canUndo());

        // Renaming Empty Zone (PictureEnd of p1) and Zone 2 (PictureStart of p2).
        backend.renameZone(1, "Intermission");
        backend.renameZone(2, "Chorus");
        QCOMPARE(backend.project().pictures.at(0).endZoneName, QString("Intermission"));
        QCOMPARE(backend.project().pictures.at(1).startZoneName, QString("Chorus"));

        // Undo / Redo works for zone renames and clearing a name reverts to default numbering.
        backend.renameZone(0, "   ");
        QCOMPARE(backend.project().initialZoneName, QString());
        zones = timedZones();
        QCOMPARE(zones.at(0).value("defaultNumber").toInt(), 1);
        backend.undo();
        QCOMPARE(backend.project().initialZoneName, QString("Intro   Act"));
        backend.redo();
        QCOMPARE(backend.project().initialZoneName, QString());
        backend.undo(); // restore "Intro   Act"

        // Populating a named Empty Zone via drag carries its name onto the dropped flexible Picture's Fixed Start.
        QVERIFY(backend.beginPictureDrag("p3"));
        backend.previewPictureDragWithFixedStart(1, 4'000'000);
        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(1).id, QString("p3"));
        QCOMPARE(backend.project().pictures.at(1).startZoneName, QString("Intermission"));
        QCOMPARE(backend.project().pictures.at(0).endZoneName, QString());
        QCOMPARE(timedZones().at(1).value("name").toString(), QString("Intermission"));

        // Transferring Fixed Start from p3 to flexible p1 (or another flexible picture) preserves startZoneName.
        // Undo the Empty Zone drop first, make p1 flexible, and transfer p2's "Chorus" onto p1.
        backend.undo(); // back to [p1(-, 4s), p2(8s, -), p3(-, -)]
        QCOMPARE(timedZones().at(1).value("name").toString(), QString("Intermission"));

        // Turning off a Fixed Time clears its attached zone name and re-enabling does not resurrect it.
        backend.toggleFixedTime("p1", false, false);
        QCOMPARE(backend.project().pictures.at(0).endZoneName, QString());
        backend.toggleFixedTime("p1", false, true);
        QCOMPARE(backend.project().pictures.at(0).endZoneName, QString());

        // Fixed Start transfer drag carries "Chorus" from p2 to p3.
        QVERIFY(backend.beginPictureDrag("p3"));
        backend.previewFixedStartTransferDrag(1);
        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(1).id, QString("p3"));
        QCOMPARE(backend.project().pictures.at(1).startZoneName, QString("Chorus"));
        QCOMPARE(backend.project().pictures.at(2).id, QString("p2"));
        QCOMPARE(backend.project().pictures.at(2).startZoneName, QString());

        // Temporary Timing Conflict and Soundtrack removal preserve zone names until restored.
        backend.setFixedTime("p3", true, 99'000'000);
        QVERIFY(!backend.timeline().conflicts.isEmpty());
        QVERIFY(backend.timeline().zones.isEmpty());
        backend.undo();
        QCOMPARE(timedZones().at(0).value("name").toString(), QString("Intro   Act"));
        QCOMPARE(timedZones().at(1).value("name").toString(), QString("Chorus"));

        backend.removeSong(0);
        QCOMPARE(backend.soundtrackDurationUs(), 0);
        backend.undo();
        QCOMPARE(timedZones().at(0).value("name").toString(), QString("Intro   Act"));
        QCOMPARE(timedZones().at(1).value("name").toString(), QString("Chorus"));

        // Toggling Fixed Start ON at 0:00 on the first picture transfers initialZoneName onto p1.startZoneName.
        backend.toggleFixedTime("p1", true, true);
        QCOMPARE(backend.project().initialZoneName, QString());
        QCOMPARE(backend.project().pictures.at(0).startZoneName, QString("Intro   Act"));
        QCOMPARE(timedZones().at(0).value("name").toString(), QString("Intro   Act"));
        backend.toggleFixedTime("p1", true, false);
        QCOMPARE(backend.project().pictures.at(0).startZoneName, QString());

        // Setting Fixed Start directly (e.g. via Snap) onto a coincident Fixed End carries its zone name.
        backend.setFixedTime("p1", false, 4'000'000);
        backend.renameZone(1, "SecondHalf");
        backend.toggleFixedTime("p3", true, false); // p3 is flexible in [4s..12s]
        backend.setFixedTime("p3", true, 4'000'000);
        QCOMPARE(backend.project().pictures.at(0).endZoneName, QString());
        QCOMPARE(backend.project().pictures.at(1).startZoneName, QString("SecondHalf"));
        QCOMPARE(timedZones().at(1).value("name").toString(), QString("SecondHalf"));
    }


    void backendDragWithFixedStartAndFixedStartTransferSupportPreviewCancelCommitAndUndo() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"p1", "media/p1.png", "P1", {}, {}},
            {"p2", "media/p2.png", "P2", {}, {}},
            {"p3", "media/p3.png", "P3", {}, {}},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 6'000'000},
            {"media/two.wav", "Two", 6'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);

        // Dragging flexible P1 onto Song Seam (slot 2, 6s) live-previews P2: 0..6s, P1: 6..9s, P3: 9..12s.
        QVERIFY(backend.beginPictureDrag("p1"));
        backend.previewPictureDragWithFixedStart(2, 6'000'000);
        QCOMPARE(backend.pictureInsertionSlot(), 2);
        QCOMPARE(backend.pictureDragPreview().value("p2").toMap().value("startUs").toLongLong(), 0);
        QCOMPARE(backend.pictureDragPreview().value("p2").toMap().value("endUs").toLongLong(), 6'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("startUs").toLongLong(), 6'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("endUs").toLongLong(), 9'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p3").toMap().value("startUs").toLongLong(), 9'000'000);

        // Cancel restores pre-drag state without modifying project.
        backend.cancelPictureDrag();
        QCOMPARE(backend.pictureInsertionSlot(), -1);
        QVERIFY(!backend.project().pictures.at(0).fixedStartUs.has_value());

        // Commit saves [P2, P1(6s), P3] and supports undo/redo.
        QVERIFY(backend.beginPictureDrag("p1"));
        backend.previewPictureDragWithFixedStart(2, 6'000'000);
        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(0).id, QString("p2"));
        QCOMPARE(backend.project().pictures.at(1).id, QString("p1"));
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 6'000'000);
        QCOMPARE(backend.project().pictures.at(2).id, QString("p3"));

        // Transfer Fixed Start from P1 (slot 1) to P2 (slot 0) via left-half drop.
        backend.setFixedTime("p1", false, 10'000'000);
        QVERIFY(backend.beginPictureDrag("p2"));
        backend.previewFixedStartTransferDrag(1);
        QCOMPARE(backend.pictureDragPreview().value("p2").toMap().value("startUs").toLongLong(), 6'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p2").toMap().value("endUs").toLongLong(), 8'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("startUs").toLongLong(), 8'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("endUs").toLongLong(), 10'000'000);
        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(0).id, QString("p2"));
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 6'000'000);
        QCOMPARE(backend.project().pictures.at(1).id, QString("p1"));
        QVERIFY(!backend.project().pictures.at(1).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(1).fixedEndUs.value_or(-1), 10'000'000);

        backend.undo();
        QCOMPARE(backend.project().pictures.at(0).id, QString("p2"));
        QVERIFY(!backend.project().pictures.at(0).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 6'000'000);
        backend.redo();
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 6'000'000);
    }


    void backendBulkDragAndBulkRemoveCommitAsSingleUndoableEdits() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        project.pictures = {
            {"p1", "media/p1.png", "P1", {}, {}},
            {"p2", "media/p2.png", "P2", {}, {}},
            {"p3", "media/p3.png", "P3", {}, {}},
            {"p4", "media/p4.png", "P4", 8'000'000, 10'000'000},
        };
        project.soundtrack = {
            {"media/one.wav", "One", 6'000'000},
            {"media/two.wav", "Two", 6'000'000},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        backend.openRecentProject(folder);

        // beginPictureDrag(QStringList) normalizes to timeline order and deduplicates.
        QVERIFY(!backend.beginPictureDrag(QStringList{}));
        QVERIFY(!backend.beginPictureDrag(QStringList{"missing"}));
        QVERIFY(backend.beginPictureDrag(QStringList{"p3", "p1", "p3", "missing"}));
        QCOMPARE(backend.draggedPictureIds(), QStringList({"p1", "p3"}));
        QCOMPARE(backend.draggedPictureId(), QString("p1"));
        QVERIFY(!backend.beginPictureDrag(QStringList{"p2"}));

        // Plain move of [p1, p3] to slot 4 live-previews p1: 10..11s, p3: 11..12s.
        backend.previewPictureDrag(4);
        QCOMPARE(backend.pictureInsertionSlot(), 4);
        QCOMPARE(backend.pictureDragPreview().value("p4").toMap().value("startUs").toLongLong(), 8'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("startUs").toLongLong(), 10'000'000);
        QCOMPARE(backend.pictureDragPreview().value("p3").toMap().value("startUs").toLongLong(), 11'000'000);

        // Cancel restores pre-drag state.
        backend.cancelPictureDrag();
        QVERIFY(backend.draggedPictureIds().isEmpty());
        QCOMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(0).id, QString("p1"));

        // Bulk FixedStart transfer of [p1, p2] onto left half of p4 (slot 3).
        QVERIFY(backend.beginPictureDrag(QStringList{"p2", "p1"}));
        backend.previewFixedStartTransferDrag(3);
        QCOMPARE(backend.pictureDragPreview().value("p1").toMap().value("startUs").toLongLong(), 8'000'000);
        backend.commitPictureDrag();
        QVERIFY(backend.draggedPictureIds().isEmpty());
        QCOMPARE(backend.project().pictures.at(0).id, QString("p3"));
        QCOMPARE(backend.project().pictures.at(1).id, QString("p1"));
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 8'000'000);
        QCOMPARE(backend.project().pictures.at(2).id, QString("p2"));
        QCOMPARE(backend.project().pictures.at(3).id, QString("p4"));
        QVERIFY(!backend.project().pictures.at(3).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(3).fixedEndUs.value_or(-1), 10'000'000);

        // Single undo restores all Pictures and Fixed Times; redo reapplies.
        backend.undo();
        QCOMPARE(backend.project().pictures.at(0).id, QString("p1"));
        QVERIFY(!backend.project().pictures.at(0).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(3).fixedStartUs.value_or(-1), 8'000'000);
        backend.redo();
        QCOMPARE(backend.project().pictures.at(1).id, QString("p1"));
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 8'000'000);

        // Seam drop when leading Picture already has Fixed Start: snaps leading Picture's Fixed Start to 6s.
        QVERIFY(backend.beginPictureDrag(QStringList{"p1", "p2"}));
        backend.previewPictureDragWithFixedStart(4, 6'000'000);
        backend.commitPictureDrag();
        QCOMPARE(backend.project().pictures.at(0).id, QString("p3"));
        QCOMPARE(backend.project().pictures.at(1).id, QString("p4"));
        QCOMPARE(backend.project().pictures.at(2).id, QString("p1"));
        QCOMPARE(backend.project().pictures.at(2).fixedStartUs.value_or(-1), 6'000'000);
        QCOMPARE(backend.project().pictures.at(3).id, QString("p2"));

        // Bulk remove commits as a single undoable edit; missing/empty IDs are a no-op.
        const auto beforeRemoveCount = backend.project().pictures.size();
        backend.removePictures(QStringList{});
        backend.removePictures(QStringList{"missing"});
        QCOMPARE(backend.project().pictures.size(), beforeRemoveCount);

        backend.removePictures(QStringList{"p4", "p1"});
        QCOMPARE(backend.project().pictures.size(), 2);
        QCOMPARE(backend.project().pictures.at(0).id, QString("p3"));
        QCOMPARE(backend.project().pictures.at(1).id, QString("p2"));

        backend.undo();
        QCOMPARE(backend.project().pictures.size(), 4);
        QCOMPARE(backend.project().pictures.at(1).id, QString("p4"));
        QCOMPARE(backend.project().pictures.at(2).id, QString("p1"));
        backend.redo();
        QCOMPARE(backend.project().pictures.size(), 2);
    }

    void videoClipZoneTimingAndSongSeams() {
        const QList<Timeline::Song> songs{
            {"media/s1.mp3", "s1.mp3", 10'000'000},
            {"media/s2.mp3", "s2.mp3", 10'000'000},
        };
        const QList<Timeline::Picture> items{
            {"v1", "media/v1.mp4", "v1.mp4", {}, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
            {"p1", "media/p1.png", "p1.png"},
            {"p2", "media/p2.png", "p2.png"},
        };
        const auto derived = Timeline::deriveTimeline(songs, items);
        QVERIFY(derived.conflicts.isEmpty());
        QCOMPARE(derived.durationUs, 25'000'000);
        QCOMPARE(derived.songSeams, QList<Timeline::Time>{15'000'000});
        QCOMPARE(derived.zones.size(), 1);
        const auto &pics = derived.zones.first().pictures;
        QCOMPARE(pics.size(), 3);
        QCOMPARE(pics.at(0).startUs, 0);
        QCOMPARE(pics.at(0).endUs, 5'000'000);
        QCOMPARE(pics.at(1).startUs, 5'000'000);
        QCOMPARE(pics.at(1).endUs, 15'000'000);
        QCOMPARE(pics.at(2).startUs, 15'000'000);
        QCOMPARE(pics.at(2).endUs, 25'000'000);
    }

    void videoClipFixedStartAndAutoShift() {
        const QList<Timeline::Song> songs{{"media/s1.mp3", "s1.mp3", 20'000'000}};
        QList<Timeline::Picture> items{
            {"p1", "media/p1.png", "p1.png"},
            {"p2", "media/p2.png", "p2.png", 10'000'000},
        };
        Timeline::Picture clip{"v1", "media/v1.mp4", "v1.mp4", {}, {}, {}, {},
                               Timeline::MediaKind::VideoClip, 5'000'000, {}};
        items = Timeline::insertPictureWithShift(items, 1, clip);
        QCOMPARE(items.at(2).fixedStartUs.value_or(-1), 15'000'000);

        const auto movedAfter = Timeline::previewMove(items, QString("v1"), 3);
        QCOMPARE(movedAfter.at(1).id, QString("p2"));
        QCOMPARE(movedAfter.at(1).fixedStartUs.value_or(-1), 10'000'000);

        const auto removed = Timeline::removePicturesWithShift(items, QStringList{"v1"});
        QCOMPARE(removed.size(), 2);
        QCOMPARE(removed.at(1).fixedStartUs.value_or(-1), 10'000'000);

        items[1].fixedStartUs = 22'000'000;
        const auto conflictDerived = Timeline::deriveTimeline(songs, items);
        QVERIFY(conflictDerived.conflicts.contains("v1"));
    }

    void soundtrackSegmentsAndFadeEdgeCases() {
        const QList<Timeline::Song> songs{{"media/s1.mp3", "s1.mp3", 20'000'000}};

        {
            const QList<Timeline::Picture> items{
                {"p1", "p1.png", "p1.png"},
                {"v1", "v1.mp4", "v1.mp4", 10'000'000, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
                {"p2", "p2.png", "p2.png"},
            };
            const auto d = Timeline::deriveTimeline(songs, items);
            const auto segs = Timeline::deriveSoundtrackSegments(d, items, 20'000'000);
            QCOMPARE(segs.size(), 2);
            QCOMPARE(segs.at(0).presStartUs, 0);
            QCOMPARE(segs.at(0).presEndUs, 10'000'000);
            QCOMPARE(segs.at(0).fadeInUs, 0);
            QCOMPARE(segs.at(0).fadeOutUs, 1'000'000);
            QCOMPARE(segs.at(1).presStartUs, 15'000'000);
            QCOMPARE(segs.at(1).presEndUs, 25'000'000);
            QCOMPARE(segs.at(1).soundtrackStartUs, 10'000'000);
            QCOMPARE(segs.at(1).fadeInUs, 1'000'000);
            QCOMPARE(segs.at(1).fadeOutUs, 0);

            const auto midFadeOut = Timeline::soundtrackStateAt(segs, 9'500'000);
            QVERIFY(midFadeOut.playing);
            QCOMPARE(midFadeOut.soundtrackPositionUs, 9'500'000);
            QVERIFY(qAbs(midFadeOut.gain - 0.5) < 0.01);

            const auto inClip = Timeline::soundtrackStateAt(segs, 12'000'000);
            QVERIFY(!inClip.playing);
            QCOMPARE(inClip.soundtrackPositionUs, 10'000'000);
            QCOMPARE(inClip.gain, 0.0);

            const auto midFadeIn = Timeline::soundtrackStateAt(segs, 15'500'000);
            QVERIFY(midFadeIn.playing);
            QCOMPARE(midFadeIn.soundtrackPositionUs, 10'500'000);
            QVERIFY(qAbs(midFadeIn.gain - 0.5) < 0.01);
        }

        {
            const QList<Timeline::Picture> items{
                {"p1", "p1.png", "p1.png"},
                {"v1", "v1.mp4", "v1.mp4", 10'000'000, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
                {"v2", "v2.mp4", "v2.mp4", 15'000'000, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
                {"p2", "p2.png", "p2.png"},
            };
            const auto d = Timeline::deriveTimeline(songs, items);
            const auto segs = Timeline::deriveSoundtrackSegments(d, items, 20'000'000);
            QCOMPARE(segs.size(), 2);
            QCOMPARE(segs.at(0).presEndUs, 10'000'000);
            QCOMPARE(segs.at(1).presStartUs, 20'000'000);
            QVERIFY(!Timeline::soundtrackStateAt(segs, 15'000'000).playing);
        }

        {
            const QList<Timeline::Picture> items{
                {"p1", "p1.png", "p1.png"},
                {"v1", "v1.mp4", "v1.mp4", 5'000'000, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
                {"p2", "p2.png", "p2.png"},
                {"v2", "v2.mp4", "v2.mp4", 11'200'000, {}, {}, {}, Timeline::MediaKind::VideoClip, 5'000'000, {}},
                {"p3", "p3.png", "p3.png"},
            };
            const auto d = Timeline::deriveTimeline(songs, items);
            const auto segs = Timeline::deriveSoundtrackSegments(d, items, 20'000'000);
            QCOMPARE(segs.size(), 3);
            QCOMPARE(segs.at(1).presEndUs - segs.at(1).presStartUs, 1'200'000);
            QCOMPARE(segs.at(1).fadeInUs, 600'000);
            QCOMPARE(segs.at(1).fadeOutUs, 600'000);
        }
    }

};

QTEST_MAIN(TimelineTests)
#include "timeline_tests.moc"

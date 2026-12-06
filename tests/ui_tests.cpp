#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFont>
#include <QImage>
#include <QMimeData>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "test_helpers.h"
#include "theme.h"
#include "translator.h"

class UiTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }


    void windowShowsAndCancelsExportAfterClosingProject() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *exportButton = item(window->contentItem(), "exportButton");
        auto *progress = item(window->contentItem(), "exportProgressBar");
        auto *status = item(window->contentItem(), "exportStatusText");
        auto *cancel = item(window->contentItem(), "cancelExportButton");
        QVERIFY(exportButton && progress && status && cancel);
        QVERIFY(!exportButton->isEnabled());

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString picture = dir.filePath("Slide.png");
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        const QString song = dir.filePath("Song.wav");
        QVERIFY(write(song, "audio"));
        backend.importSongUrls({QUrl::fromLocalFile(song)});
        runner.completeProbe(1'000'000);
        QTRY_VERIFY(exportButton->isEnabled());
        const QString pictureId = backend.project().pictures.first().id;
        backend.setFixedTime(pictureId, true, 2'000'000);
        QTRY_VERIFY(!exportButton->isEnabled());
        backend.toggleFixedTime(pictureId, true, false);
        QTRY_VERIFY(exportButton->isEnabled());

        auto click = [&](QQuickItem *button) {
            QSignalSpy frames(window, &QQuickWindow::frameSwapped);
            window->update();
            QTRY_VERIFY(!frames.isEmpty());
            const QPoint center = button->mapToScene({button->width() / 2, button->height() / 2}).toPoint();
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center);
        };
        picker.folder = dir.filePath("Slides.mp4");
        click(exportButton);
        QTRY_VERIFY(!exportButton->isEnabled());
        QTRY_VERIFY(progress->isVisible() && cancel->isVisible());
        runner.exportProgress(0.51);
        QTRY_COMPARE(progress->property("value").toDouble(), 0.51);
        backend.closeProject();
        QTRY_VERIFY(cancel->isVisible() && cancel->isEnabled());
        click(cancel);
        QTRY_VERIFY(!cancel->isEnabled());
        QVERIFY(runner.exportCancelled);
        runner.exportCompletion({{}, true});
        QTRY_VERIFY(!progress->isVisible() && !cancel->isVisible());
        QTRY_COMPARE(status->property("text").toString(), QString("Export canceled."));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }


    void windowScrubsThePreviewAndEnablesControlsWhenOnlyPictureTimingIsInvalid() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkdir("media"));
        QImage portrait(16, 32, QImage::Format_RGB32);
        portrait.fill(Qt::red);
        QVERIFY(portrait.save(dir.filePath("media/Portrait.png")));
        QVERIFY(writeTestTrack(dir.filePath("media/Repeated.wav")));
        const QString manifest = dir.filePath("presenter.json");
        QVERIFY(write(manifest, R"({
            "version": 1,
            "soundtrack": [],
            "pictures": [{"id": "one", "path": "media/Portrait.png", "name": "Portrait.png",
                          "fixedStartUs": 1200000, "fixedEndUs": 2600000}]
        })"));
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QStringList warnings;
        QQmlApplicationEngine engine;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        backend.openRecentProject(dir.path());

        auto *scrubber = item(window->contentItem(), "previewScrubber");
        auto *play = item(window->contentItem(), "previewPlayButton");
        auto *monitor = item(window->contentItem(), "previewMonitor");
        auto *preview = item(window->contentItem(), "previewPicture");
        QVERIFY(scrubber && play && monitor && preview);
        QVERIFY(!scrubber->isEnabled());
        QVERIFY(!play->isEnabled());
        QVERIFY(preview->property("source").toUrl().isEmpty());

        auto project = readCatalog(manifest);
        const QJsonObject song{{"path", "media/Repeated.wav"}, {"name", "Repeated.wav"}, {"durationUs", 2'000'000}};
        project.insert("soundtrack", QJsonArray{song, song});
        QVERIFY(write(manifest, QJsonDocument(project).toJson()));
        backend.openRecentProject(dir.path());
        QTRY_VERIFY(scrubber->isEnabled() && play->isEnabled());
        QTRY_VERIFY(item(window->contentItem(), "previewSongSeam0"));
        QTRY_VERIFY(monitor->width() > 0 && scrubber->width() > 0);
        QVERIFY(waitForFrame(window));
        QVERIFY(qAbs(monitor->width() * 9 / 16 - monitor->height()) < 1);

        const auto scrubPoint = [&](qreal fraction) {
            const qreal left = scrubber->property("leftPadding").toReal();
            const qreal right = scrubber->property("rightPadding").toReal();
            auto *handle = qobject_cast<QQuickItem *>(scrubber->property("handle").value<QObject *>());
            const qreal halfHandle = handle ? handle->width() / 2.0 : 0.0;
            const qreal startX = left + halfHandle;
            const qreal trackWidth = qMax(1.0, scrubber->width() - left - right - halfHandle * 2.0);
            return scrubber->mapToScene(QPointF(startX + trackWidth * fraction, scrubber->height() / 2.0)).toPoint();
        };
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, scrubPoint(0.50));
        QTRY_COMPARE(preview->property("source").toUrl(), QUrl::fromLocalFile(dir.filePath("media/Portrait.png")));
        QTRY_VERIFY(qAbs(preview->property("paintedHeight").toReal() - monitor->height()) < 1);
        QVERIFY(qAbs(preview->property("paintedWidth").toReal() - monitor->height() / 2) < 1);

        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, scrubPoint(0.50));
        QTest::mouseMove(window, scrubPoint(0.85));
        QTRY_VERIFY(preview->property("source").toUrl().isEmpty());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, scrubPoint(0.85));

        backend.seekPreview(1'500'000);
        QTRY_COMPARE(scrubber->property("value").toDouble(), 1'500'000.0);
        QTRY_COMPARE(preview->property("source").toUrl(), QUrl::fromLocalFile(dir.filePath("media/Portrait.png")));

        backend.removeSong(1);
        QTRY_VERIFY(scrubber->isEnabled() && play->isEnabled());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, scrubPoint(0.70));
        QTRY_VERIFY(backend.previewPositionUs() > 1'200'000 && backend.previewPositionUs() < 2'000'000);
        QVERIFY(preview->property("source").toUrl().isEmpty());

        backend.removeSong(0);
        QTRY_VERIFY(!scrubber->isEnabled() && !play->isEnabled());
        QCOMPARE(backend.previewPositionUs(), 0);

        const qreal normalWidth = monitor->width();
        window->resize(760, 540);
        QTRY_VERIFY(monitor->width() < normalWidth);
        QVERIFY(qAbs(monitor->width() * 9 / 16 - monitor->height()) < 1);
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }


    void storyboardThumbnailPresetsResizeAndReflowPictures() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        QImage picture(16, 9, QImage::Format_RGB32);
        picture.fill(Qt::blue);
        QList<QUrl> files;
        for (int index = 0; index < 4; ++index) {
            const QString path = dir.filePath(QString("Picture%1.png").arg(index));
            QVERIFY(picture.save(path));
            files.append(QUrl::fromLocalFile(path));
        }
        backend.importPictureUrls(files);

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace);
        auto *small = item(workspace, "storyboardThumbnailSmall");
        auto *medium = item(workspace, "storyboardThumbnailMedium");
        auto *large = item(workspace, "storyboardThumbnailLarge");
        auto *first = item(workspace, "pictureCard0");
        auto *last = item(workspace, "pictureCard3");
        QVERIFY(small && medium && large && first && last);
        QVERIFY(medium->property("checked").toBool());
        const qreal mediumWidth = first->width();
        clickItem(window, workspace, "pictureDragHandle0");
        QTRY_VERIFY(first->property("selected").toBool());

        clickItem(window, workspace, small->objectName());
        QTRY_VERIFY(first->width() < mediumWidth);
        QVERIFY(small->property("checked").toBool());
        QVERIFY(!medium->property("checked").toBool());
        QTRY_COMPARE(last->y(), first->y());

        clickItem(window, workspace, large->objectName());
        QTRY_VERIFY(first->width() > mediumWidth);
        QTRY_VERIFY(last->y() > first->y());
        QVERIFY(first->property("selected").toBool());

        window->resize(window->minimumWidth(), window->minimumHeight());
        clickItem(window, workspace, medium->objectName());
        QTRY_VERIFY(first->width() > small->width() && first->width() < mediumWidth);
        QTRY_VERIFY(last->y() > first->y());
        clickItem(window, workspace, "rightPaneToggle");
        QTRY_VERIFY(!item(workspace, "rightPane")->isVisible());
        clickItem(window, workspace, small->objectName());
        QTRY_VERIFY(first->width() < mediumWidth);
        QVERIFY(first->property("selected").toBool());
    }


    void rightPaneResizesAndSoundtrackFitsItsSongsByDefault() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QStringList songs{"First.wav", "Second.wav", "Third.wav"};
        for (const QString &song : songs)
            QVERIFY(write(dir.filePath(song), "audio"));

        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        QQmlApplicationEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1080, 860);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace);
        auto *pane = item(workspace, "rightPane");
        auto *storyboard = item(workspace, "storyboard");
        auto *soundtrack = item(workspace, "soundtrackSection");
        auto *list = item(workspace, "songList");
        auto *total = item(workspace, "soundtrackSectionSummary");
        QVERIFY(pane && storyboard && soundtrack && list && total);

        auto importSong = [&](int index) {
            backend.importSongUrls({QUrl::fromLocalFile(dir.filePath(songs.at(index)))});
            QTRY_VERIFY(!runner.probes.isEmpty());
            runner.completeProbe(15'000'000);
        };
        importSong(0);
        importSong(1);
        QTRY_COMPARE(list->property("count").toInt(), 2);
        QTRY_COMPARE(list->height(), list->property("contentHeight").toReal());
        const qreal twoSongsHeight = soundtrack->height();

        importSong(2);
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QTRY_VERIFY(soundtrack->height() > twoSongsHeight);
        QTRY_COMPARE(list->height(), list->property("contentHeight").toReal());
        QCOMPARE(total->property("text").toString(), QString("00:45 total"));

        backend.removeSong(2);
        QTRY_COMPARE(soundtrack->height(), twoSongsHeight);
        QTRY_COMPARE(list->height(), list->property("contentHeight").toReal());
        clickItem(window, workspace, "soundtrackSectionToggle");
        QTRY_VERIFY(!list->isVisible() && total->isVisible());
        QTRY_VERIFY(soundtrack->height() < twoSongsHeight);
        QCOMPARE(total->property("text").toString(), QString("00:30 total"));

        const qreal openStoryboardWidth = storyboard->width();
        clickItem(window, workspace, "rightPaneToggle");
        QTRY_VERIFY(!pane->isVisible() && storyboard->width() > openStoryboardWidth);
        clickItem(window, workspace, "rightPaneToggle");
        QTRY_VERIFY(pane->isVisible() && total->isVisible() && !list->isVisible());
        clickItem(window, workspace, "soundtrackSectionToggle");
        QTRY_VERIFY(list->isVisible());
        QTRY_COMPARE(soundtrack->height(), twoSongsHeight);

        QImage pictureImage(16, 9, QImage::Format_RGB32);
        pictureImage.fill(Qt::blue);
        const QString picture = dir.filePath("Preview.png");
        QVERIFY(pictureImage.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        QTRY_VERIFY(item(workspace, "pictureDragHandle0"));
        clickItem(window, workspace, "pictureDragHandle0");

        auto *monitor = item(workspace, "previewMonitor");
        auto *details = item(workspace, "pictureInspectorDetails");
        QVERIFY(monitor && details);
        QTRY_VERIFY(details->isVisible());
        window->resize(1080, 720);
        QTRY_VERIFY(monitor->width() > 240 && details->height() > 152);

        auto fitsInPane = [pane](QQuickItem *view) {
            const qreal top = view->mapToItem(pane, QPointF(0, 0)).y();
            return top >= 0 && top + view->height() <= pane->height();
        };
        QTRY_VERIFY(fitsInPane(monitor) && fitsInPane(details));

        const qreal normalMonitorHeight = monitor->height();
        window->resize(760, 540);
        QTRY_VERIFY(monitor->height() < normalMonitorHeight);
        QTRY_VERIFY(fitsInPane(monitor) && fitsInPane(details));
        QTRY_VERIFY(fitsInPane(total));
        const qreal shortMonitorHeight = monitor->height();
        const qreal shortInspectorHeight = details->height();
        QVERIFY(shortMonitorHeight > 0 && shortInspectorHeight > 0);
        importSong(2);
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QTRY_COMPARE(monitor->height(), shortMonitorHeight);
        QTRY_COMPARE(details->height(), shortInspectorHeight);
        QTRY_VERIFY(fitsInPane(monitor) && fitsInPane(details));

        for (int index = 3; index < 12; ++index) {
            const QString path = dir.filePath(QString("Song%1.wav").arg(index));
            QVERIFY(write(path, "audio"));
            backend.importSongUrls({QUrl::fromLocalFile(path)});
            QTRY_VERIFY(!runner.probes.isEmpty());
            runner.completeProbe(15'000'000);
        }
        QTRY_COMPARE(list->property("count").toInt(), 12);
        QTRY_VERIFY(list->property("contentHeight").toReal() > list->height());
        QTRY_COMPARE(monitor->height(), shortMonitorHeight);
        QTRY_COMPARE(details->height(), shortInspectorHeight);
        list->setProperty("contentY", list->property("contentHeight").toReal() - list->height());
        QTRY_VERIFY(item(workspace, "removeSong11"));
        clickItem(window, workspace, "removeSong11");
        QTRY_COMPARE(list->property("count").toInt(), 11);
        while (backend.soundtrack().size() > 2)
            backend.removeSong(backend.soundtrack().size() - 1);

        window->resize(1080, 860);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!details->isVisible());
        QTRY_COMPARE(soundtrack->height(), twoSongsHeight);

        const QStringList sections{"previewSection", "inspectorSection", "soundtrackSection"};
        for (const QString &name : sections) {
            auto *section = item(workspace, name);
            auto *handle = item(workspace, name + "ResizeHandle");
            QVERIFY(section && handle && handle->isVisible());
            const qreal expandedHeight = section->height();
            const QPoint origin = handle->mapToScene({handle->width() / 2, handle->height() / 2}).toPoint();
            const QPoint target = origin + QPoint(0, 32);
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, origin);
            QTest::mouseMove(window, target);
            QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, target);
            QTRY_VERIFY(section->height() > expandedHeight);
            const qreal resizedHeight = section->height();
            clickItem(window, workspace, name + "Toggle");
            QTRY_VERIFY(!handle->isVisible() && section->height() < expandedHeight);
            clickItem(window, workspace, name + "Toggle");
            QTRY_VERIFY(handle->isVisible());
            QTRY_COMPARE(section->height(), resizedHeight);
        }
    }


    void windowOpensTheWorkspaceAndEditsTheSoundtrack() {
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *startView = item(window->contentItem(), "startView");
        auto *newProject = item(window->contentItem(), "newProjectButton");
        auto *openProject = item(window->contentItem(), "openProjectButton");
        auto *recentProjects = item(window->contentItem(), "recentProjectsHeading");
        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(startView && newProject && openProject && recentProjects && workspace);
        QVERIFY(startView->isVisible());
        QCOMPARE(newProject->property("text").toString(), QString("New Project"));
        QCOMPARE(openProject->property("text").toString(), QString("Open Project"));
        QCOMPARE(recentProjects->property("text").toString(), QString("Recent Projects"));
        QVERIFY(!workspace->isVisible());

        const QPoint buttonCenter = newProject->mapToScene(
            QPointF(newProject->width() / 2, newProject->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, buttonCenter);
        QTRY_VERIFY(workspace->isVisible());
        QVERIFY(!startView->isVisible());
        QVERIFY(item(workspace, "storyboard")->isVisible());
        QVERIFY(item(workspace, "inspector")->isVisible());
        auto *undoButton = item(workspace, "undoButton");
        auto *redoButton = item(workspace, "redoButton");
        QVERIFY(undoButton && redoButton);
        QVERIFY(!undoButton->isEnabled());
        QVERIFY(!redoButton->isEnabled());
        QCOMPARE(backend.projectFolder(), QFileInfo(picker.folder).canonicalFilePath());

        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(startView->isVisible());
        auto *recent = item(startView, "recentProjectButton");
        QVERIFY(recent);
        const QPoint recentCenter = recent->mapToScene(
            QPointF(recent->width() / 2, recent->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, recentCenter);
        QTRY_VERIFY(workspace->isVisible());

        auto click = [&](const QString &name) { clickItem(window, workspace, name); };
        QImage opening(16, 9, QImage::Format_RGB32);
        opening.fill(Qt::blue);
        const QString picture = dir.filePath("Opening.PNG");
        QVERIFY(opening.save(picture, "PNG"));
        picker.files = {QUrl::fromLocalFile(picture)};
        click("importPicturesButton");
        QTRY_VERIFY(item(workspace, "pictureCard0"));
        QCOMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("Opening.PNG"));
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::OpenFiles);
        QVERIFY(picker.lastRequest.multiple);
        click("reusePicture0");
        QTRY_VERIFY(item(workspace, "pictureCard1"));
        const QVariantMap original = backend.pictures().at(0).toMap();
        const QVariantMap reuse = backend.pictures().at(1).toMap();
        QVERIFY(original.value("id") != reuse.value("id"));
        QCOMPARE(original.value("path"), reuse.value("path"));
        click("removePicture0");
        QTRY_VERIFY(!item(workspace, "pictureCard1"));
        QCOMPARE(backend.pictures().first().toMap().value("id"), reuse.value("id"));

        QTRY_VERIFY(undoButton->isEnabled());
        click("undoButton");
        QTRY_VERIFY(item(workspace, "pictureCard1"));
        QCOMPARE(backend.pictures().first().toMap().value("id"), original.value("id"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(!item(workspace, "pictureCard1"));
        QCOMPARE(backend.pictures().first().toMap().value("id"), original.value("id"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(item(workspace, "pictureCard1"));
        QTRY_VERIFY(redoButton->isEnabled());
        click("redoButton");
        QTRY_VERIFY(!item(workspace, "pictureCard1"));
        QCOMPARE(backend.pictures().first().toMap().value("id"), reuse.value("id"));
        click("undoButton");
        QTRY_VERIFY(item(workspace, "pictureCard1"));
        click("reusePicture1");
        QTRY_COMPARE(backend.pictures().size(), 3);
        QTRY_VERIFY(!redoButton->isEnabled());
        click("removePicture2");
        click("removePicture0");
        QTRY_COMPARE(backend.pictures().size(), 1);

        const QString first = dir.filePath("First.wav");
        const QString second = dir.filePath("Second.m4a");
        QVERIFY(write(first, "one"));
        QVERIFY(write(second, "two"));
        QVERIFY(!item(workspace, "songOpening"));
        picker.files = {QUrl::fromLocalFile(first)};
        click("importSongsButton");
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(1'250'000);
        QTRY_VERIFY(item(workspace, "songTitle0") && item(workspace, "songOpening"));
        auto *openingSong = item(workspace, "songOpening");
        auto *firstZoneLabel = item(workspace, "zoneName0");
        auto *firstPicture = item(workspace, "pictureCard0");
        QVERIFY(firstZoneLabel && firstPicture);
        QCOMPARE(openingSong->property("text").toString(), QString("First.wav · 00:00"));
        QTRY_VERIFY(firstZoneLabel->mapToScene({0, firstZoneLabel->height()}).y()
                    <= openingSong->mapToScene({0, 0}).y());
        QTRY_VERIFY(openingSong->mapToScene({0, openingSong->height()}).y()
                    <= firstPicture->mapToScene({0, 0}).y());

        auto dropFiles = [&](const QList<QUrl> &urls) {
            QMimeData dragData;
            dragData.setUrls(urls);
            const QPoint position = item(workspace, "storyboard")->mapToScene(QPointF(20, 20)).toPoint();
            const auto actions = Qt::CopyAction | Qt::MoveAction;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
            QDragEnterEvent enter(QPointF(position), actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
#else
            QDragEnterEvent enter(position, actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
#endif
            QCoreApplication::sendEvent(window, &enter);
            QVERIFY(enter.isAccepted());
            QDropEvent drop(position, actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
            QCoreApplication::sendEvent(window, &drop);
            QVERIFY(drop.isAccepted());
            QCOMPARE(drop.dropAction(), Qt::CopyAction);
        };

        const QString secondPicture = dir.filePath("Ending.jpg");
        QVERIFY(opening.save(secondPicture, "JPEG"));
        dropFiles({QUrl::fromLocalFile(secondPicture)});
        QTRY_VERIFY(item(workspace, "pictureCard1"));
        QTRY_COMPARE(item(workspace, "pictureTime0")->property("text").toString(), QString("00:00 – 00:01"));
        QTRY_COMPARE(item(workspace, "pictureTime1")->property("text").toString(), QString("00:01 – 00:01"));

        QPointer<QQuickItem> firstCard(item(workspace, "pictureCard0"));
        auto *dragHandle = item(workspace, "pictureDragHandle0");
        QTRY_VERIFY(dragHandle && dragHandle->height() > 80);
        auto *secondCard = item(workspace, "pictureCard1");
        QTRY_VERIFY(secondCard->x() > firstCard->x());
        const QPoint origin = dragHandle->mapToScene({20, 20}).toPoint();
        const QPoint destination = secondCard->mapToScene({secondCard->width() - 14, 25}).toPoint();

        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, origin);
        QTest::mouseMove(window, destination);
        QTRY_COMPARE(backend.pictureInsertionSlot(), 2);
        QVERIFY(item(workspace, "pictureInsertion1")->isVisible());
        QCOMPARE(item(workspace, "pictureCard0"), firstCard.data());
        QCOMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("Opening.PNG"));
        QCOMPARE(item(workspace, "pictureTime0")->property("text").toString(), QString("00:01 – 00:01"));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, destination);
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("Ending.jpg"));
        QCOMPARE(backend.pictureInsertionSlot(), -1);
        click("undoButton");
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("Opening.PNG"));
        click("redoButton");
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("Ending.jpg"));

        dropFiles({QUrl::fromLocalFile(second)});
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(2'500'000);
        QTRY_VERIFY(item(workspace, "songTitle1") && item(workspace, "songSeam0"));
        QCOMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Second.m4a · 00:01"));

        click("moveSongUp1");
        QTRY_COMPARE(item(workspace, "songTitle0")->property("text").toString(), QString("Second.m4a"));
        QTRY_COMPARE(item(workspace, "songOpening")->property("text").toString(), QString("Second.m4a · 00:00"));
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("First.wav · 00:03"));
        const QString copy = backend.soundtrack().first().toMap().value("path").toString();
        click("removeSong0");
        QTRY_VERIFY(!item(workspace, "songSeam0"));
        QTRY_COMPARE(item(workspace, "songOpening")->property("text").toString(), QString("First.wav · 00:00"));
        QCOMPARE(read(QDir(picker.folder).filePath(copy)), QByteArray("two"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(item(workspace, "songSeam0"));
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("First.wav · 00:03"));
        click("undoButton");
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Second.m4a · 00:01"));
        click("redoButton");
        QTRY_COMPARE(item(workspace, "songTitle0")->property("text").toString(), QString("Second.m4a"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_VERIFY(!item(workspace, "songSeam0"));

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        click("pictureDragHandle0");
        QTRY_COMPARE(item(workspace, "inspectedPictureName")->property("text").toString(), QString("Ending.jpg"));
        QTRY_VERIFY(!item(workspace, "inspectedPictureImage")->property("source").toUrl().isEmpty());
        QTRY_VERIFY(!item(workspace, "fixedEndCheck")->property("checked").toBool());
        QCOMPARE(item(workspace, "fixedEndTime")->property("text").toString(), QString("00:00.6"));
        QVERIFY(!item(workspace, "fixedEndTime")->isEnabled());
        QVERIFY(!item(workspace, "snapFixedEnd")->isEnabled());

        click("fixedEndCheck");
        QTRY_VERIFY(item(workspace, "fixedEndCheck")->property("checked").toBool());
        QVERIFY(item(workspace, "fixedEndTime")->isEnabled());
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 625'000);
        click("fixedEndTime");
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        typeText(window, "00:02");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 2'000'000);
        QTRY_VERIFY(item(workspace, "pictureCard0")->property("hasTimingConflict").toBool());
        QTRY_COMPARE(item(workspace, "pictureTimingConflict")->property("text").toString(),
                     QString("Fixed End is outside the Soundtrack."));
        QVERIFY(!backend.exportReady());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE_WITH_TIMEOUT(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 625'000, 1000);
        QTRY_VERIFY_WITH_TIMEOUT(!item(workspace, "pictureCard0")->property("hasTimingConflict").toBool(), 1000);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE_WITH_TIMEOUT(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 2'000'000, 1000);

        backend.importSongUrls({QUrl::fromLocalFile(second)});
        runner.completeProbe(2'500'000);
        QTRY_VERIFY(item(workspace, "snapFixedEnd")->isEnabled());
        QTRY_VERIFY(!item(workspace, "pictureCard0")->property("hasTimingConflict").toBool());
        auto *snapButton = item(workspace, "snapFixedEnd");
        snapButton->forceActiveFocus(Qt::TabFocusReason);
        QVERIFY(snapButton->hasActiveFocus());
        QSignalSpy snapClicks(snapButton, SIGNAL(clicked()));
        QTest::keyClick(window, Qt::Key_Space);
        QCOMPARE(snapClicks.size(), 1);
        auto *snapMenu = window->findChild<QObject *>("snapFixedEndMenu");
        QVERIFY(snapMenu);
        QTRY_VERIFY(snapMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 1'250'000);
        click("fixedStartCheck");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 0);

        QSignalSpy dragFrames(window, &QQuickWindow::frameSwapped);
        window->update();
        QTRY_VERIFY(!dragFrames.isEmpty());
        auto *fixedDrag = item(workspace, "pictureDragHandle0");
        QVERIFY(fixedDrag);
        const QPoint fixedOrigin = fixedDrag->mapToScene({1, 20}).toPoint();
        const QPoint fixedDestination = fixedDrag->mapToScene({fixedDrag->width() + 8, 20}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, fixedOrigin);
        QTest::mouseMove(window, fixedDestination);
        const QString fixedId = backend.project().pictures.at(0).id;
        QTRY_COMPARE_WITH_TIMEOUT(backend.draggedPictureId(), fixedId, 1000);
        QVERIFY(backend.pictureDragPreview().contains(fixedId));
        QTRY_COMPARE(backend.pictureDragPreview().value(fixedId).toMap().value("startUs").toLongLong(), 1'250'000);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, fixedDestination);
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 2'500'000);
        QTRY_VERIFY(item(workspace, "blackZone0")->isVisible());
        QCOMPARE(item(workspace, "blackZone0")->property("color").value<QColor>(), QColor("black"));

        backend.removeSong(1);
        backend.removeSong(0);
        QTRY_VERIFY(!item(workspace, "fixedEndCheck")->isEnabled());
        QVERIFY(!item(workspace, "fixedEndTime")->isEnabled());
        QVERIFY(!item(workspace, "snapFixedEnd")->isEnabled());
        QVERIFY(item(workspace, "fixedEndCheck")->property("checked").toBool());
        QCOMPARE(item(workspace, "fixedEndTime")->property("text").toString(), QString("00:02.5"));
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void storyboardAllowsDraggingAcrossSongSeamsIntoEmptyZonesAndTransferringFixedStarts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::red);
        const QString p1File = dir.filePath("P1.png");
        const QString p2File = dir.filePath("P2.png");
        const QString p3File = dir.filePath("P3.png");
        QVERIFY(image.save(p1File, "PNG"));
        image.fill(Qt::green);
        QVERIFY(image.save(p2File, "PNG"));
        image.fill(Qt::blue);
        QVERIFY(image.save(p3File, "PNG"));

        const QString songOne = dir.filePath("One.wav");
        const QString songTwo = dir.filePath("Two.wav");
        QVERIFY(write(songOne, "one"));
        QVERIFY(write(songTwo, "two"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);

        picker.folder = folder;
        backend.newProject();
        backend.importPictureUrls({QUrl::fromLocalFile(p1File), QUrl::fromLocalFile(p2File), QUrl::fromLocalFile(p3File)});
        backend.importSongUrls({QUrl::fromLocalFile(songOne), QUrl::fromLocalFile(songTwo)});
        QTRY_COMPARE(runner.probes.size(), 1);
        runner.completeProbe(60'000'000);
        QTRY_COMPARE(runner.probes.size(), 1);
        runner.completeProbe(60'000'000);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1024, 1400);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace && workspace->isVisible());

        auto *zone0 = item(workspace, "storyboardZone0");
        auto *seamDrop0 = item(workspace, "songSeamDrop0");
        auto *card0 = item(workspace, "pictureCard0");
        auto *card1 = item(workspace, "pictureCard1");
        auto *card2 = item(workspace, "pictureCard2");
        QVERIFY(zone0 && seamDrop0 && card0 && card1 && card2);
        QTRY_VERIFY(zone0->height() > 0 && seamDrop0->height() > 0 && card0->height() > 0 && card2->height() > 0);
        QVERIFY(seamDrop0->mapToItem(zone0, QPointF(0, 0)).y() >= 0);
        QVERIFY(seamDrop0->mapToItem(zone0, QPointF(0, seamDrop0->height())).y() <= zone0->height());
        QVERIFY(card0->mapToScene(QPointF(0, card0->height())).y() <= seamDrop0->mapToScene(QPointF(0, 0)).y() + 1);
        QVERIFY(card1->mapToScene(QPointF(0, card1->height())).y() <= seamDrop0->mapToScene(QPointF(0, 0)).y() + 1);
        QVERIFY(card2->mapToScene(QPointF(0, 0)).y() >= seamDrop0->mapToScene(QPointF(0, seamDrop0->height())).y() - 1);

        window->resize(1440, 1400);
        const auto sceneOrigin = [](QQuickItem *entry) { return entry->mapToScene({0, 0}); };
        QTRY_VERIFY(qAbs(sceneOrigin(card1).y() - sceneOrigin(seamDrop0).y()) <= 1);
        QVERIFY(qAbs(sceneOrigin(card2).y() - sceneOrigin(seamDrop0).y()) <= 1);
        QVERIFY(sceneOrigin(card1).x() < sceneOrigin(seamDrop0).x());
        QVERIFY(sceneOrigin(seamDrop0).x() < sceneOrigin(card2).x());
        clickItem(window, workspace, "songSeamDrop0");
        QTRY_COMPARE(backend.previewPositionUs(), 60'000'000);
        clickItem(window, workspace, "pictureDragHandle1");
        QTRY_COMPARE(backend.previewPositionUs(), 40'000'000);
        window->resize(1024, 1400);
        QTRY_VERIFY(sceneOrigin(card1).y() < sceneOrigin(seamDrop0).y());

        auto dragItemTo = [&](QQuickItem *handle, const QPoint &destination) {
            const QPoint origin = handle->mapToScene(QPointF(handle->width() / 2.0, 20.0)).toPoint();
            QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, origin);
            QTest::mouseMove(window, destination);
        };

        // 2. Drag fully flexible P1 onto songSeamDrop0 -> highlights seam, hides card insertion bars,
        // previews timing, commits [P2, P1(1:00), P3], and supports undo/redo.
        const QString p1Id = backend.project().pictures.at(0).id;
        const QString p2Id = backend.project().pictures.at(1).id;
        const QString p3Id = backend.project().pictures.at(2).id;
        const QPoint seamCenter = seamDrop0->mapToScene(QPointF(seamDrop0->width() / 2.0, seamDrop0->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), seamCenter);
        QTRY_COMPARE(backend.draggedPictureId(), p1Id);
        QTRY_VERIFY(seamDrop0->property("dropHighlighted").toBool());
        QVERIFY(!item(workspace, "pictureInsertion0")->isVisible());
        QVERIFY(!item(workspace, "pictureInsertion1")->isVisible());
        QVERIFY(!item(workspace, "pictureInsertion2")->isVisible());
        QCOMPARE(backend.pictureDragPreview().value(p2Id).toMap().value("endUs").toLongLong(), 60'000'000);
        QCOMPARE(backend.pictureDragPreview().value(p1Id).toMap().value("startUs").toLongLong(), 60'000'000);
        QCOMPARE(backend.pictureDragPreview().value(p1Id).toMap().value("endUs").toLongLong(), 90'000'000);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, seamCenter);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(0).id, p2Id);
        QCOMPARE(backend.project().pictures.at(1).id, p1Id);
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 60'000'000);
        QCOMPARE(backend.project().pictures.at(2).id, p3Id);
        QVERIFY(item(workspace, "songSeamDrop0"));
        QVERIFY(!item(workspace, "songSeamDrop0")->property("dropHighlighted").toBool());

        backend.undo();
        QTRY_COMPARE(backend.project().pictures.at(0).id, p1Id);
        QVERIFY(!backend.project().pictures.at(0).fixedStartUs.has_value());
        backend.redo();
        QTRY_COMPARE(backend.project().pictures.at(1).id, p1Id);

        // 3. Drag Fixed Start + Fixed End Picture (0:00..0:10) onto songSeamDrop0 -> moves to 1:00..1:10.
        backend.setFixedTime(p1Id, true, 80'000'000);
        backend.setFixedTime(p2Id, true, 0);
        backend.setFixedTime(p2Id, false, 10'000'000);
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("P2.png"));
        QTRY_COMPARE(item(workspace, "pictureTime0")->property("text").toString(), QString("00:00 – 00:10"));
        QTRY_VERIFY(item(workspace, "storyboardZone2") && item(workspace, "songSeamDrop0"));
        QTRY_VERIFY(item(workspace, "storyboardZone1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "storyboardZone0")->mapToScene(QPointF(0, item(workspace, "storyboardZone0")->height())).y());
        QTRY_VERIFY(item(workspace, "storyboardZone2")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "storyboardZone1")->mapToScene(QPointF(0, item(workspace, "storyboardZone1")->height())).y());
        auto *seamForPinned = item(workspace, "songSeamDrop0");
        QTRY_VERIFY(seamForPinned->height() > 0 && seamForPinned->width() > 0);
        const QPoint seamForPinnedCenter = seamForPinned->mapToScene(
            QPointF(seamForPinned->width() / 2.0, seamForPinned->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), seamForPinnedCenter);
        QTRY_COMPARE(backend.draggedPictureId(), p2Id);
        QTRY_VERIFY(seamForPinned->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, seamForPinnedCenter);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(0).id, p2Id);
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 60'000'000);
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 70'000'000);

        QTRY_VERIFY(item(workspace, "blackZone0") && item(workspace, "blackZone0")->isVisible());
        QTRY_COMPARE(item(workspace, "pictureName2")->property("text").toString(), QString("P3.png"));
        QVERIFY(waitForFrame(window));
        QTRY_VERIFY(item(workspace, "pictureCard2")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "blackZone0")->mapToScene(QPointF(0, item(workspace, "blackZone0")->height())).y());
        auto *emptyZone0 = item(workspace, "storyboardZone0");
        auto *blackZone0 = item(workspace, "blackZone0");
        const QPoint blackCenter = blackZone0->mapToScene(
            QPointF(blackZone0->width() / 2.0, blackZone0->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle2"), blackCenter);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QTRY_VERIFY(emptyZone0->property("dropHighlighted").toBool());
        QVERIFY(!item(workspace, "pictureInsertion0")->isVisible());
        QVERIFY(!item(workspace, "pictureInsertion1")->isVisible());
        QVERIFY(!item(workspace, "pictureInsertion2")->isVisible());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, blackCenter);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(0).id, p3Id);
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 0);

        // 5. Drag flexible P3 (clear its Fixed Start first) onto left half of P2 (60s..70s):
        // transfers Fixed Start = 60s to P3 and clears Fixed Start on P2, preserving P2's Fixed End = 70s.
        backend.toggleFixedTime(p3Id, true, false);
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("P3.png"));
        QTRY_COMPARE(item(workspace, "pictureName1")->property("text").toString(), QString("P2.png"));
        QTRY_COMPARE(item(workspace, "pictureTime1")->property("text").toString(), QString("01:00 – 01:10"));
        QTRY_VERIFY(item(workspace, "pictureCard1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard0")->mapToScene(QPointF(0, item(workspace, "pictureCard0")->height())).y());
        auto *p2Card = item(workspace, "pictureCard1");
        const QPoint p2LeftHalf = p2Card->mapToScene(QPointF(10.0, p2Card->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), p2LeftHalf);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QTRY_COMPARE(backend.pictureDragPreview().value(p3Id).toMap().value("startUs").toLongLong(), 60'000'000);
        QCOMPARE(backend.pictureDragPreview().value(p3Id).toMap().value("endUs").toLongLong(), 65'000'000);
        QCOMPARE(backend.pictureDragPreview().value(p2Id).toMap().value("startUs").toLongLong(), 65'000'000);
        QCOMPARE(backend.pictureDragPreview().value(p2Id).toMap().value("endUs").toLongLong(), 70'000'000);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, p2LeftHalf);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(0).id, p3Id);
        QCOMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 60'000'000);
        QCOMPARE(backend.project().pictures.at(1).id, p2Id);
        QVERIFY(!backend.project().pictures.at(1).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(1).fixedEndUs.value_or(-1), 70'000'000);

        // Also test transfer onto Fixed Start target without Fixed End (P1 at slot 2, Fixed Start = 80s).
        backend.toggleFixedTime(p2Id, false, false);
        QTRY_COMPARE(item(workspace, "pictureName2")->property("text").toString(), QString("P1.png"));
        QTRY_COMPARE(item(workspace, "pictureTime2")->property("text").toString(), QString("01:20 – 02:00"));
        QTRY_VERIFY(item(workspace, "pictureCard2")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard1")->mapToScene(QPointF(0, item(workspace, "pictureCard1")->height())).y());
        auto *p1Card = item(workspace, "pictureCard2");
        const QPoint p1LeftHalf = p1Card->mapToScene(QPointF(10.0, p1Card->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle1"), p1LeftHalf);
        QTRY_COMPARE(backend.draggedPictureId(), p2Id);
        QTRY_COMPARE(backend.pictureDragPreview().value(p2Id).toMap().value("startUs").toLongLong(), 80'000'000);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, p1LeftHalf);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(1).id, p2Id);
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 80'000'000);
        QCOMPARE(backend.project().pictures.at(2).id, p1Id);
        QVERIFY(!backend.project().pictures.at(2).fixedStartUs.has_value());

        // 6. FixedEnd-only Picture does NOT auto-set or transfer Fixed Start on Song Seam, Empty Zone, or left-half drop.
        auto pictureById = [&](const QString &id) -> ProjectStore::Picture {
            for (const auto &pic : backend.project().pictures) {
                if (pic.id == id)
                    return pic;
            }
            return {};
        };
        backend.toggleFixedTime(p3Id, true, false);
        backend.setFixedTime(p3Id, false, 40'000'000); // P3 is FixedEnd-only (0..40s), Empty Zone 1 is 40s..80s.
        QTRY_COMPARE(item(workspace, "pictureTime0")->property("text").toString(), QString("00:00 – 00:40"));
        QTRY_VERIFY(item(workspace, "songSeamDrop0") && item(workspace, "songSeamDrop0")->height() > 0);
        QTRY_VERIFY(item(workspace, "songSeamDrop0")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard0")->mapToScene(QPointF(0, item(workspace, "pictureCard0")->height())).y());
        auto *seamDropFixedEnd = item(workspace, "songSeamDrop0");
        const QPoint seamFixedEndPt = seamDropFixedEnd->mapToScene(
            QPointF(seamDropFixedEnd->width() / 2.0, seamDropFixedEnd->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), seamFixedEndPt);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QVERIFY(!seamDropFixedEnd->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, seamFixedEndPt);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QVERIFY(!pictureById(p3Id).fixedStartUs.has_value());
        if (backend.project().pictures.at(0).id != p3Id)
            backend.undo();

        QTRY_VERIFY(item(workspace, "blackZone1") && item(workspace, "blackZone1")->isVisible());
        QTRY_VERIFY(item(workspace, "blackZone1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard0")->mapToScene(QPointF(0, item(workspace, "pictureCard0")->height())).y());
        auto *emptyZone1 = item(workspace, "storyboardZone1");
        auto *blackZone1 = item(workspace, "blackZone1");
        const QPoint black1Pt = blackZone1->mapToScene(
            QPointF(blackZone1->width() / 2.0, blackZone1->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), black1Pt);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QVERIFY(!emptyZone1->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, black1Pt);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QVERIFY(!pictureById(p3Id).fixedStartUs.has_value());
        if (backend.project().pictures.at(0).id != p3Id)
            backend.undo();

        QTRY_COMPARE(item(workspace, "pictureName1")->property("text").toString(), QString("P2.png"));
        QTRY_VERIFY(item(workspace, "pictureCard1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard0")->mapToScene(QPointF(0, item(workspace, "pictureCard0")->height())).y());
        auto *p2CardAfter = item(workspace, "pictureCard1");
        const QPoint p2LeftPt = p2CardAfter->mapToScene(QPointF(10.0, p2CardAfter->height() / 2.0)).toPoint();
        dragItemTo(item(workspace, "pictureDragHandle0"), p2LeftPt);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, p2LeftPt);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QVERIFY(!pictureById(p3Id).fixedStartUs.has_value());
        QCOMPARE(pictureById(p2Id).fixedStartUs.value_or(-1), 80'000'000);
        if (backend.project().pictures.at(0).id != p3Id)
            backend.undo();

        // 7. Hovering empty area below the last Song Seam highlights it and sets Fixed Start to the seam.
        backend.toggleFixedTime(p3Id, false, false);
        backend.removePicture(p1Id);
        backend.setFixedTime(p2Id, true, 50'000'000);
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("P3.png"));
        QTRY_COMPARE(item(workspace, "pictureTime1")->property("text").toString(), QString("00:50 – 02:00"));
        QTRY_VERIFY(item(workspace, "pictureCard1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard0")->mapToScene(QPointF(0, item(workspace, "pictureCard0")->height())).y());
        QTRY_VERIFY(item(workspace, "songSeamDrop0") && item(workspace, "songSeamDrop0")->height() > 0);
        QTRY_VERIFY(item(workspace, "songSeamDrop0")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "pictureCard1")->mapToScene(QPointF(0, item(workspace, "pictureCard1")->height())).y());
        auto *bottomSeam = item(workspace, "songSeamDrop0");
        auto *storyboardItem = item(workspace, "storyboard");
        const QPoint belowSeam = QPoint(
            bottomSeam->mapToScene(QPointF(bottomSeam->width() / 2.0, 0)).toPoint().x(),
            storyboardItem->mapToScene(QPointF(0, storyboardItem->height() - 25.0)).toPoint().y());
        QVERIFY(belowSeam.y() > bottomSeam->mapToScene(QPointF(0, bottomSeam->height())).y() + 5);
        dragItemTo(item(workspace, "pictureDragHandle0"), belowSeam);
        QTRY_COMPARE(backend.draggedPictureId(), p3Id);
        QTRY_VERIFY(bottomSeam->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, belowSeam);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(1).id, p3Id);
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 60'000'000);

        // 8. Hovering below a trailing Empty Zone that contains the last Song Seam also targets that seam.
        backend.toggleFixedTime(p2Id, true, false);
        backend.toggleFixedTime(p3Id, true, false);
        backend.setFixedTime(p3Id, false, 30'000'000); // [P2(flex), P3(-, 30s)] -> Zone 0 (0..30s), Empty Zone 1 (30..120s with seam 60s).
        QTRY_COMPARE(item(workspace, "pictureName0")->property("text").toString(), QString("P2.png"));
        QTRY_VERIFY(item(workspace, "storyboardZone1") && item(workspace, "songSeamDrop0"));
        QTRY_VERIFY(item(workspace, "storyboardZone1")->mapToScene(QPointF(0, 0)).y()
                    > item(workspace, "storyboardZone0")->mapToScene(QPointF(0, item(workspace, "storyboardZone0")->height())).y());
        auto *trailingEmpty = item(workspace, "storyboardZone1");
        auto *seamInEmpty = item(workspace, "songSeamDrop0");
        const QPoint belowEmptyZone = QPoint(
            seamInEmpty->mapToScene(QPointF(seamInEmpty->width() / 2.0, 0)).toPoint().x(),
            trailingEmpty->mapToScene(QPointF(0, trailingEmpty->height())).toPoint().y() + 20);
        QVERIFY(belowEmptyZone.y() < storyboardItem->mapToScene(QPointF(0, storyboardItem->height())).y());
        dragItemTo(item(workspace, "pictureDragHandle0"), belowEmptyZone);
        QTRY_COMPARE(backend.draggedPictureId(), p2Id);
        QTRY_VERIFY(seamInEmpty->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, belowEmptyZone);
        QTRY_COMPARE(backend.draggedPictureId(), QString());
        QCOMPARE(backend.project().pictures.at(1).id, p2Id);
        QCOMPARE(backend.project().pictures.at(1).fixedStartUs.value_or(-1), 60'000'000);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void fixedTimesAndPreviewFormatAsMinutesAndSeconds() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkdir(dir.filePath("media")));

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(dir.filePath("media/One.png"), "PNG"));
        QVERIFY(write(dir.filePath("media/Song.wav"), "song"));
        QVERIFY(write(dir.filePath("presenter.json"), R"({
            "version": 1,
            "soundtrack": [{"path": "media/Song.wav", "name": "Song.wav", "durationUs": 1250000}],
            "pictures": [{"id": "one", "path": "media/One.png", "name": "One.png", "fixedEndUs": 625000}]
        })"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        backend.openRecentProject(dir.path());
        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace);
        QTRY_VERIFY(workspace->isVisible());

        auto format = [&](qint64 us, QVariant showTenths = QVariant()) {
            QVariant result;
            const bool ok = QMetaObject::invokeMethod(workspace, "formatTime", Q_RETURN_ARG(QVariant, result),
                                                      Q_ARG(QVariant, QVariant::fromValue(us)),
                                                      Q_ARG(QVariant, showTenths));
            Q_ASSERT(ok);
            return result.toString();
        };

        QCOMPARE(format(0), QString("00:00"));
        QCOMPARE(format(500'000), QString("00:01"));
        QCOMPARE(format(59'600'000), QString("01:00"));
        QCOMPARE(format(3'900'000'000), QString("65:00"));
        QCOMPARE(format(-5'000'000), QString("−00:05"));
        QCOMPARE(format(-200'000), QString("00:00"));

        QCOMPARE(format(0, true), QString("00:00.0"));
        QCOMPARE(format(625'000, true), QString("00:00.6"));
        QCOMPARE(format(1'250'000, true), QString("00:01.3"));
        QCOMPARE(format(59'960'000, true), QString("01:00.0"));
        QCOMPARE(format(3'900'000'000, true), QString("65:00.0"));
        QCOMPARE(format(-1'500'000, true), QString("−00:01.5"));
        QCOMPARE(format(-40'000, true), QString("00:00.0"));

        auto *previewTime = item(workspace, "previewTime");
        QVERIFY(previewTime);
        QCOMPARE(previewTime->property("text").toString(), QString("00:00.0 / 00:01.3"));
        backend.seekPreview(625'000);
        QTRY_COMPARE(previewTime->property("text").toString(), QString("00:00.6 / 00:01.3"));

        auto click = [&](const QString &name) { clickItem(window, workspace, name); };

        click("pictureDragHandle0");
        QTRY_VERIFY(item(workspace, "fixedEndTime"));
        auto *fixedEndTime = item(workspace, "fixedEndTime");
        QCOMPARE(fixedEndTime->property("text").toString(), QString("00:00.6"));
        const QFont fieldFont = fixedEndTime->property("font").value<QFont>();
        QFont widerFont = fieldFont;
        widerFont.setLetterSpacing(QFont::AbsoluteSpacing, 4);
        QVERIFY(fixedEndTime->setProperty("font", widerFont));
        QTRY_VERIFY(fixedEndTime->property("contentWidth").toReal() <= fixedEndTime->width()
            - fixedEndTime->property("leftPadding").toReal() - fixedEndTime->property("rightPadding").toReal());
        QVERIFY(fixedEndTime->setProperty("font", fieldFont));

        // Focusing and committing without editing preserves exact sub-tenth microseconds.
        click("fixedEndTime");
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 625'000);

        auto enterFixedEnd = [&](const QString &input) {
            click("fixedEndTime");
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            typeText(window, input);
            QTest::keyClick(window, Qt::Key_Return);
        };

        enterFixedEnd("00:02");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 2'000'000);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("00:02.0"));

        enterFixedEnd("00:02.5");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 2'500'000);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("00:02.5"));

        enterFixedEnd("65:01.4");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 3'901'400'000);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("65:01.4"));

        enterFixedEnd("-00:01.5");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), -1'500'000);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("−00:01.5"));

        enterFixedEnd("00:02.");
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), -1'500'000);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("−00:01.5"));

        enterFixedEnd("00:60");
        QCOMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), -1'500'000);
        QTest::keyClick(window, Qt::Key_Tab);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("−00:01.5"));

        backend.setFixedTime("one", false, 1'100'000);
        QTRY_COMPARE(fixedEndTime->property("text").toString(), QString("00:01.1"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void storyboardMultiSelectBulkDragAutoScrollAndConfirmedBulkRemove() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));

        QImage image(16, 9, QImage::Format_RGB32);
        QList<QUrl> pictureUrls;
        for (int i = 0; i < 16; ++i) {
            image.fill(QColor::fromHsv((i * 22) % 360, 200, 220));
            const QString path = dir.filePath(QString("P%1.png").arg(i + 1, 2, 10, QChar('0')));
            QVERIFY(image.save(path, "PNG"));
            pictureUrls.append(QUrl::fromLocalFile(path));
        }

        const QString songOne = dir.filePath("One.wav");
        const QString songTwo = dir.filePath("Two.wav");
        QVERIFY(write(songOne, "one"));
        QVERIFY(write(songTwo, "two"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);

        picker.folder = folder;
        backend.newProject();
        backend.importPictureUrls(pictureUrls);
        backend.importSongUrls({QUrl::fromLocalFile(songOne), QUrl::fromLocalFile(songTwo)});
        QTRY_COMPARE(runner.probes.size(), 1);
        runner.completeProbe(60'000'000);
        QTRY_COMPARE(runner.probes.size(), 1);
        runner.completeProbe(60'000'000);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1024, 1200);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace && workspace->isVisible());
        auto *scroll = item(workspace, "storyboardScroll");
        QVERIFY(scroll);
        QTRY_VERIFY(scroll->height() > 900);

        auto selectedIds = [&] { return workspace->property("selectedPictureIds").toStringList(); };
        auto idAt = [&](int slot) { return backend.project().pictures.at(slot).id; };

        const QString id0 = idAt(0);
        const QString id1 = idAt(1);
        const QString id2 = idAt(2);
        const QString id3 = idAt(3);
        const QString id4 = idAt(4);
        const QString id9 = idAt(9);

        // 1. Multi-selection gestures: click, Ctrl+click, Shift+click, Ctrl+A, Escape,
        // collapse on release of an already-selected card, and empty background click.
        clickItem(window, workspace, "pictureDragHandle0");
        QCOMPARE(selectedIds(), QStringList({id0}));
        QVERIFY(item(workspace, "pictureCard0")->property("selected").toBool());

        clickItem(window, workspace, "pictureDragHandle2", Qt::ControlModifier);
        QCOMPARE(selectedIds(), QStringList({id0, id2}));

        clickItem(window, workspace, "pictureDragHandle4", Qt::ShiftModifier);
        QCOMPARE(selectedIds(), QStringList({id2, id3, id4}));

        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(selectedIds().size(), 16);

        QTest::keyClick(window, Qt::Key_Escape);
        QVERIFY(selectedIds().isEmpty());

        clickItem(window, workspace, "pictureDragHandle0");
        clickItem(window, workspace, "pictureDragHandle2", Qt::ControlModifier);
        QCOMPARE(selectedIds(), QStringList({id0, id2}));
        clickItem(window, workspace, "pictureDragHandle2");
        QCOMPARE(selectedIds(), QStringList({id2}));

        auto *zone0 = item(workspace, "storyboardZone0");
        QVERIFY(zone0);
        const QPoint emptyZonePoint = zone0->mapToScene(QPointF(6.0, 6.0)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, emptyZonePoint);
        QVERIFY(selectedIds().isEmpty());

        // 2. Picture Inspector multi-selection summary.
        clickItem(window, workspace, "pictureDragHandle0");
        clickItem(window, workspace, "pictureDragHandle2", Qt::ShiftModifier);
        QCOMPARE(selectedIds(), QStringList({id0, id1, id2}));
        QVERIFY(!item(workspace, "pictureInspectorDetails")->isVisible());
        QVERIFY(item(workspace, "multiSelectionSummary")->isVisible());
        QCOMPARE(item(workspace, "multiSelectionCount")->property("text").toString(),
                 QString("3 Pictures selected"));
        QCOMPARE(item(workspace, "bulkRemoveButton")->property("text").toString(),
                 QString("Remove 3 Pictures"));

        // 3. Bulk drag [P1, P2, P3] onto Song Seam 0 (60s): dimmed cards, count badge,
        // live preview, single-edit undo/redo, and selection persistence.
        auto *seamDrop0 = item(workspace, "songSeamDrop0");
        QVERIFY(seamDrop0);
        auto *handle0 = item(workspace, "pictureDragHandle0");
        QVERIFY(handle0);
        const QPoint dragOrigin = handle0->mapToScene(QPointF(handle0->width() / 2, 20)).toPoint();
        const QPoint seamCenter = seamDrop0->mapToScene(QPointF(seamDrop0->width() / 2, seamDrop0->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, dragOrigin);
        QTest::mouseMove(window, seamCenter);
        QTRY_COMPARE(backend.draggedPictureIds(), QStringList({id0, id1, id2}));
        QVERIFY(item(workspace, "pictureCard0")->property("dragged").toBool());
        QVERIFY(item(workspace, "pictureCard1")->property("dragged").toBool());
        QVERIFY(item(workspace, "pictureCard2")->property("dragged").toBool());
        auto *badge = item(workspace, "multiDragBadge");
        QVERIFY(badge && badge->isVisible());
        QCOMPARE(item(workspace, "multiDragBadgeLabel")->property("text").toString(), QString("3 Pictures"));
        QTRY_VERIFY(seamDrop0->property("dropHighlighted").toBool());

        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, seamCenter);
        QTRY_VERIFY(backend.draggedPictureIds().isEmpty());
        QCOMPARE(idAt(5), id0);
        QCOMPARE(backend.project().pictures.at(5).fixedStartUs.value_or(-1), 60'000'000);
        QCOMPARE(idAt(6), id1);
        QVERIFY(!backend.project().pictures.at(6).fixedStartUs.has_value());
        QCOMPARE(idAt(7), id2);
        QVERIFY(!backend.project().pictures.at(7).fixedStartUs.has_value());
        QCOMPARE(selectedIds(), QStringList({id0, id1, id2}));

        clickItem(window, workspace, "undoButton");
        QTRY_COMPARE(idAt(0), id0);
        QVERIFY(!backend.project().pictures.at(0).fixedStartUs.has_value());
        QCOMPARE(selectedIds(), QStringList({id0, id1, id2}));

        clickItem(window, workspace, "redoButton");
        QTRY_COMPARE(idAt(5), id0);
        QCOMPARE(backend.project().pictures.at(5).fixedStartUs.value_or(-1), 60'000'000);

        clickItem(window, workspace, "undoButton");
        QTRY_COMPARE(idAt(0), id0);

        // 4. Dragging an unselected Picture (P10) replaces selection and drags only that Picture.
        auto *handle9 = item(workspace, "pictureDragHandle9");
        auto *seamNow = item(workspace, "songSeamDrop0");
        QVERIFY(handle9 && seamNow);
        const QPoint origin9 = handle9->mapToScene(QPointF(handle9->width() / 2, 20)).toPoint();
        const QPoint seamTarget = seamNow->mapToScene(
            QPointF(seamNow->width() / 2, seamNow->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, origin9);
        QTest::mouseMove(window, seamTarget);
        QTRY_COMPARE(backend.draggedPictureIds(), QStringList({id9}));
        QCOMPARE(selectedIds(), QStringList({id9}));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, seamTarget);
        QTRY_VERIFY(backend.draggedPictureIds().isEmpty());
        const int fixedSlot = backend.project().pictures.indexOf(
            *std::find_if(backend.project().pictures.cbegin(), backend.project().pictures.cend(),
                          [&](const auto &p) { return p.id == id9; }));
        QVERIFY(fixedSlot >= 2);
        QCOMPARE(backend.project().pictures.at(fixedSlot).fixedStartUs.value_or(-1), 60'000'000);

        // 5. Bulk drag [P1, P2] onto left half of unselected Fixed Start Picture (id9):
        // transfers Fixed Start to leading P1 and inserts [P1, P2] before id9.
        clickItem(window, workspace, "pictureDragHandle0");
        clickItem(window, workspace, "pictureDragHandle1", Qt::ShiftModifier);
        QCOMPARE(selectedIds(), QStringList({id0, id1}));
        auto *targetFixedCard = item(workspace, QString("pictureCard%1").arg(fixedSlot));
        QVERIFY(targetFixedCard);
        const QPoint drag0Origin = item(workspace, "pictureDragHandle0")->mapToScene(QPointF(20, 20)).toPoint();
        const QPoint leftHalfTarget = targetFixedCard->mapToScene(QPointF(10, 20)).toPoint();
        QVERIFY(scroll->contains(scroll->mapFromScene(leftHalfTarget)));
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, drag0Origin);
        QTest::mouseMove(window, leftHalfTarget);
        QTRY_COMPARE(backend.draggedPictureIds(), QStringList({id0, id1}));
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, leftHalfTarget);
        QTRY_VERIFY(backend.draggedPictureIds().isEmpty());
        const int p1NewSlot = fixedSlot - 2;
        QCOMPARE(idAt(p1NewSlot), id0);
        QCOMPARE(backend.project().pictures.at(p1NewSlot).fixedStartUs.value_or(-1), 60'000'000);
        QCOMPARE(idAt(p1NewSlot + 1), id1);
        QCOMPARE(idAt(p1NewSlot + 2), id9);
        QVERIFY(!backend.project().pictures.at(p1NewSlot + 2).fixedStartUs.has_value());

        // 5b. Bulk drag with Fixed-End-only leading Picture onto Song Seam highlights seam
        // and performs plain slot reorder without setting Fixed Start.
        const QString fixedEndLeadId = idAt(0);
        backend.setFixedTime(fixedEndLeadId, false, 20'000'000);
        clickItem(window, workspace, "pictureDragHandle0");
        clickItem(window, workspace, "pictureDragHandle1", Qt::ShiftModifier);
        auto *seamForFixedEnd = item(workspace, "songSeamDrop0");
        auto *handleFixedEnd = item(workspace, "pictureDragHandle0");
        QVERIFY(seamForFixedEnd && handleFixedEnd);
        const QPoint fixedEndOrigin = handleFixedEnd->mapToScene(QPointF(20, 20)).toPoint();
        const QPoint fixedEndSeamCenter = seamForFixedEnd->mapToScene(
            QPointF(seamForFixedEnd->width() / 2, seamForFixedEnd->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, fixedEndOrigin);
        QTest::mouseMove(window, fixedEndSeamCenter);
        QTRY_VERIFY(seamForFixedEnd->property("dropHighlighted").toBool());
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, fixedEndSeamCenter);
        QTRY_VERIFY(backend.draggedPictureIds().isEmpty());
        const int movedFixedEndSlot = backend.project().pictures.indexOf(
            *std::find_if(backend.project().pictures.cbegin(), backend.project().pictures.cend(),
                          [&](const auto &p) { return p.id == fixedEndLeadId; }));
        QVERIFY(movedFixedEndSlot > 0);
        QVERIFY(!backend.project().pictures.at(movedFixedEndSlot).fixedStartUs.has_value());
        QCOMPARE(backend.project().pictures.at(movedFixedEndSlot).fixedEndUs.value_or(-1), 20'000'000);
        backend.undo();
        backend.undo();

        // 6. Edge auto-scroll when dragging near the bottom edge of storyboardScroll.
        window->resize(1024, 480);
        QTRY_VERIFY(scroll->height() < 400 && scroll->property("contentHeight").toReal() > scroll->height() + 40);
        scroll->setProperty("contentY", 0.0);
        auto *scrollHandle0 = item(workspace, "pictureDragHandle0");
        const QPoint scrollDragOrigin = scrollHandle0->mapToScene(QPointF(20, 20)).toPoint();
        const QPoint bottomEdge = scroll->mapToScene(QPointF(scroll->width() / 2, scroll->height() - 10)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, scrollDragOrigin);
        QTest::mouseMove(window, bottomEdge);
        QTRY_VERIFY_WITH_TIMEOUT(scroll->property("contentY").toReal() > 10.0, 2000);
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, bottomEdge);
        QTRY_VERIFY(backend.draggedPictureIds().isEmpty());

        window->resize(1024, 1200);
        QTRY_VERIFY(scroll->height() > 900);

        // 7. Confirmed bulk Remove (2+ selected) vs immediate single-Picture Remove.
        clickItem(window, workspace, "pictureDragHandle0");
        clickItem(window, workspace, "pictureDragHandle2", Qt::ShiftModifier);
        const int countBeforeRemove = backend.project().pictures.size();
        QTest::keyClick(window, Qt::Key_Delete);
        auto *bulkDialog = window->findChild<QObject *>("bulkRemoveDialog");
        QVERIFY(bulkDialog);
        QTRY_VERIFY(bulkDialog->property("opened").toBool());
        QCOMPARE(item(workspace->window()->contentItem(), "bulkRemoveMessage")->property("text").toString(),
                 QString("You are about to remove 3 Pictures."));
        clickItem(window, window->contentItem(), "cancelBulkRemove");
        QTRY_VERIFY(!bulkDialog->property("visible").toBool());
        QCOMPARE(backend.project().pictures.size(), countBeforeRemove);

        clickItem(window, workspace, "bulkRemoveButton");
        QTRY_VERIFY(bulkDialog->property("opened").toBool());
        clickItem(window, window->contentItem(), "confirmBulkRemove");
        QTRY_VERIFY(!bulkDialog->property("visible").toBool());
        QCOMPARE(backend.project().pictures.size(), countBeforeRemove - 3);
        QVERIFY(selectedIds().isEmpty());

        clickItem(window, workspace, "undoButton");
        QTRY_COMPARE(backend.project().pictures.size(), countBeforeRemove);

        clickItem(window, workspace, "pictureDragHandle0");
        QTest::keyClick(window, Qt::Key_Delete);
        QVERIFY(!bulkDialog->property("opened").toBool());
        QCOMPARE(backend.project().pictures.size(), countBeforeRemove - 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void pictureCardShowsFixedIndicatorForFixedTimesConflictsAndDragPreview() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir().mkdir(dir.filePath("media")));

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        for (const QString &name : QStringList{"Flex.png", "Start.png", "End.png", "Conflict.png"})
            QVERIFY(image.save(dir.filePath("media/" + name), "PNG"));
        QVERIFY(write(dir.filePath("media/Song1.wav"), "song1"));
        QVERIFY(write(dir.filePath("media/Song2.wav"), "song2"));
        QVERIFY(write(dir.filePath("presenter.json"), R"({
            "version": 1,
            "soundtrack": [
                {"path": "media/Song1.wav", "name": "Song1.wav", "durationUs": 60000000},
                {"path": "media/Song2.wav", "name": "Song2.wav", "durationUs": 60000000}
            ],
            "pictures": [
                {"id": "flex", "path": "media/Flex.png", "name": "Flex.png"},
                {"id": "start", "path": "media/Start.png", "name": "Start.png", "fixedStartUs": 20000000},
                {"id": "end", "path": "media/End.png", "name": "End.png", "fixedEndUs": 80000000},
                {"id": "conflict", "path": "media/Conflict.png", "name": "Conflict.png", "fixedStartUs": 130000000}
            ]
        })"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.openRecentProject(dir.path());

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1024, 1400);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace && workspace->isVisible());

        auto *fixed0 = item(workspace, "pictureFixed0");
        auto *fixed1 = item(workspace, "pictureFixed1");
        auto *fixed2 = item(workspace, "pictureFixed2");
        auto *fixed3 = item(workspace, "pictureFixed3");
        QVERIFY(fixed0 && fixed1 && fixed2 && fixed3);

        QVERIFY(!fixed0->isVisible());
        QVERIFY(fixed1->isVisible());
        QVERIFY(fixed2->isVisible());
        QVERIFY(fixed3->isVisible());
        QCOMPARE(fixed1->property("text").toString(), QString("◆"));
        QCOMPARE(fixed2->property("text").toString(), QString("◆"));
        QCOMPARE(fixed3->property("text").toString(), QString("◆"));

        QVERIFY(!theme.light());
        const QColor darkGreen("#4ade80");
        QCOMPARE(fixed1->property("color").value<QColor>(), darkGreen);
        auto *card3 = item(workspace, "pictureCard3");
        QVERIFY(card3 && card3->property("hasTimingConflict").toBool());
        QCOMPARE(fixed3->property("color").value<QColor>(), darkGreen);

        auto *thumbnail = item(workspace, "pictureThumbnail1");
        QVERIFY(thumbnail);
        QTRY_VERIFY(fixed1->width() > 0);
        const QPointF badge = fixed1->mapToItem(thumbnail, QPointF(0, 0));
        QVERIFY(badge.x() >= thumbnail->width() / 2);
        QVERIFY(badge.y() >= 0 && badge.y() + fixed1->height() <= thumbnail->height() / 2);

        auto *handle0 = item(workspace, "pictureDragHandle0");
        auto *seamDrop0 = item(workspace, "songSeamDrop0");
        QVERIFY(handle0 && seamDrop0);
        QTRY_VERIFY(handle0->width() > 0 && handle0->height() > 0 && seamDrop0->width() > 0 && seamDrop0->height() > 0);
        const QPoint origin = handle0->mapToScene(QPointF(handle0->width() / 2.0, 20.0)).toPoint();
        const QPoint seamCenter = seamDrop0->mapToScene(QPointF(seamDrop0->width() / 2.0, seamDrop0->height() / 2.0)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, Qt::NoModifier, origin);
        QTest::mouseMove(window, seamCenter);
        QTRY_COMPARE(backend.draggedPictureId(), QString("flex"));
        QTRY_VERIFY(seamDrop0->property("dropHighlighted").toBool());
        QTRY_VERIFY(fixed0->isVisible());
        backend.cancelPictureDrag();
        QTest::mouseRelease(window, Qt::LeftButton, Qt::NoModifier, origin);
        QTRY_VERIFY(!fixed0->isVisible());

        // Switching to a light theme updates the indicator to the light-mode green.
        QVERIFY(QDir().mkpath(dir.filePath("theme")));
        QVERIFY(write(dir.filePath("theme/colors.toml"), "background = \"#fafafa\"\nforeground = \"#202020\"\n"));
        QTRY_VERIFY(theme.light());
        QCOMPARE(fixed1->property("color").value<QColor>(), QColor("#15803d"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void storyboardRenamesZonesInlineWithEnterBlurEscapeAndClear() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString p1Path = dir.filePath("One.png");
        const QString p2Path = dir.filePath("Two.png");
        QVERIFY(image.save(p1Path, "PNG"));
        QVERIFY(image.save(p2Path, "PNG"));
        const QString songPath = dir.filePath("Song.wav");
        QVERIFY(write(songPath, "audio"));

        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);

        picker.folder = folder;
        backend.newProject();
        backend.importPictureUrls({QUrl::fromLocalFile(p1Path), QUrl::fromLocalFile(p2Path)});
        backend.importSongUrls({QUrl::fromLocalFile(songPath)});
        QTRY_COMPARE(runner.probes.size(), 1);
        runner.completeProbe(12'000'000);
        const QString p1Id = backend.project().pictures.at(0).id;
        const QString p2Id = backend.project().pictures.at(1).id;
        backend.setFixedTime(p1Id, false, 4'000'000);
        backend.setFixedTime(p2Id, true, 8'000'000);

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->resize(1024, 900);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace && workspace->isVisible());

        QTRY_COMPARE(item(workspace, "zoneName0")->property("text").toString(), QString("Zone 1"));
        QCOMPARE(item(workspace, "zoneTime0")->property("text").toString(), QString("00:00 – 00:04"));
        QCOMPARE(item(workspace, "zoneName1")->property("text").toString(), QString("Empty Zone"));
        QCOMPARE(item(workspace, "zoneName2")->property("text").toString(), QString("Zone 2"));

        // Click Zone 1, verify empty text field with placeholder, type "Intro", commit with Enter.
        clickItem(window, workspace, "zoneNameButton0");
        auto *field0 = item(workspace, "zoneNameField0");
        QVERIFY(field0 && field0->isVisible());
        QTRY_VERIFY(field0->property("activeFocus").toBool());
        QCOMPARE(field0->property("text").toString(), QString());
        QCOMPARE(field0->property("placeholderText").toString(), QString("Zone 1"));
        typeText(window, "Intro");
        QTest::keyClick(window, Qt::Key_Return);

        QTRY_COMPARE(item(workspace, "zoneName0")->property("text").toString(), QString("Intro"));
        QCOMPARE(item(workspace, "zoneTime0")->property("text").toString(), QString("00:00 – 00:04"));
        QCOMPARE(item(workspace, "zoneName2")->property("text").toString(), QString("Zone 1"));

        // Click Empty Zone, type "Gap", click away on a card to commit on focus loss.
        clickItem(window, workspace, "zoneNameButton1");
        auto *field1 = item(workspace, "zoneNameField1");
        QVERIFY(field1 && field1->isVisible());
        QTRY_VERIFY(field1->property("activeFocus").toBool());
        QCOMPARE(field1->property("placeholderText").toString(), QString("Empty Zone"));
        typeText(window, "Gap");
        clickItem(window, workspace, "pictureDragHandle0");
        QTRY_COMPARE(item(workspace, "zoneName1")->property("text").toString(), QString("Gap"));

        // Reopen named Zone 0: pre-filled & selected, and fallback placeholder stays "Zone 1" (not "Zone 0");
        // Escape cancels without saving.
        clickItem(window, workspace, "zoneNameButton0");
        field0 = item(workspace, "zoneNameField0");
        QVERIFY(field0 && field0->isVisible());
        QTRY_VERIFY(field0->property("activeFocus").toBool());
        QCOMPARE(field0->property("text").toString(), QString("Intro"));
        QCOMPARE(field0->property("selectedText").toString(), QString("Intro"));
        QCOMPARE(field0->property("placeholderText").toString(), QString("Zone 1"));
        typeText(window, "Cancelled");
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(item(workspace, "zoneName0")->isVisible());
        QCOMPARE(item(workspace, "zoneName0")->property("text").toString(), QString("Intro"));

        // Submitting blank text clears the name and restores Zone 1 / Zone 2 numbering.
        clickItem(window, workspace, "zoneNameButton0");
        field0 = item(workspace, "zoneNameField0");
        QVERIFY(field0 && field0->isVisible());
        QTRY_VERIFY(field0->property("activeFocus").toBool());
        typeText(window, "   ");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(item(workspace, "zoneName0")->property("text").toString(), QString("Zone 1"));
        QCOMPARE(item(workspace, "zoneName2")->property("text").toString(), QString("Zone 2"));

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }


    void doubleClickingAPictureOpensAPopupClosedByEscapeOrOutsideClick() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        Translator translator(dir.filePath("language"));
        Theme theme(dir.path());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        QImage image(32, 18, QImage::Format_RGB32);
        image.fill(Qt::green);
        const QString picture = dir.filePath("Slide.png");
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));

        auto *workspace = item(window->contentItem(), "workspace");
        QVERIFY(workspace);
        auto *popup = workspace->findChild<QObject *>("picturePopup");
        QVERIFY(popup);
        QVERIFY(!popup->property("opened").toBool());

        auto *handle = item(workspace, "pictureDragHandle0");
        QVERIFY(handle);
        const QPoint center = handle->mapToScene({handle->width() / 2, handle->height() / 2}).toPoint();

        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY(popup->property("opened").toBool());
        QCOMPARE(qRound(popup->property("width").toDouble()), qRound(window->width() * 2.0 / 3.0));
        QCOMPARE(qRound(popup->property("height").toDouble()), qRound(window->height() * 2.0 / 3.0));

        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QCOMPARE(workspace->property("selectedPictureIds").toStringList().size(), 1);

        QTest::mouseDClick(window, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, QPoint(8, 8));
        QTRY_VERIFY(!popup->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }
};

QTEST_MAIN(UiTests)
#include "ui_tests.moc"

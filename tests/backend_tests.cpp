#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "test_helpers.h"
#include "theme.h"
#include "translator.h"

namespace {

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

class BackendTests : public QObject {
    Q_OBJECT

private slots:
    void projectCanBeCreatedAndReopenedAcrossRestarts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("My Project");
        QVERIFY(QDir().mkdir(folder));
        FakeFilePicker picker;
        picker.folder = folder;
        {
            QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
            Backend backend(picker, settings);
            backend.newProject();
            QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);
            QCOMPARE(backend.projectFolder(), QFileInfo(folder).canonicalFilePath());
            QCOMPARE(backend.projectName(), QString("My Project"));
            const QJsonObject initial = readCatalog(QDir(folder).filePath("presenter.json"));
            QCOMPARE(initial.value("version").toInt(), 1);
            QVERIFY(initial.value("pictures").isArray());
            QVERIFY(initial.value("soundtrack").isArray());
        }
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        QVERIFY(backend.projectFolder().isEmpty());
        QCOMPARE(backend.recentProjects(), QStringList{QFileInfo(folder).canonicalFilePath()});
        backend.openRecentProject(folder);
        QCOMPARE(backend.projectFolder(), QFileInfo(folder).canonicalFilePath());
        backend.closeProject();
        backend.openProject();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);
        QCOMPARE(backend.projectFolder(), QFileInfo(folder).canonicalFilePath());
    }


    void projectStorePersistsZoneNamesWithBackwardsCompatibilityAndValidation() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString folder = dir.filePath("Zones");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());

        project.initialZoneName = "  Opening \n Title ";
        project.pictures = {
            {"p1", "media/1.png", "1.png", {}, 5'000'000, "IgnoredWithoutFixedStart", "  Gap  "},
            {"p2", "media/2.png", "2.png", 10'000'000, {}, "Chorus", "IgnoredWithoutFixedEnd"},
        };
        QVERIFY(ProjectStore::save(project).isEmpty());

        ProjectStore::Project reopened;
        QCOMPARE(ProjectStore::open(folder, reopened), QString{});
        QCOMPARE(reopened.initialZoneName, QString("Opening   Title"));
        QCOMPARE(reopened.pictures.at(0).startZoneName, QString());
        QCOMPARE(reopened.pictures.at(0).endZoneName, QString("Gap"));
        QCOMPARE(reopened.pictures.at(1).startZoneName, QString("Chorus"));
        QCOMPARE(reopened.pictures.at(1).endZoneName, QString());

        // Clearing names removes them from presenter.json.
        reopened.initialZoneName.clear();
        reopened.pictures[0].endZoneName.clear();
        reopened.pictures[1].startZoneName.clear();
        QVERIFY(ProjectStore::save(reopened).isEmpty());
        const QJsonObject rawCleared = readCatalog(QDir(folder).filePath("presenter.json"));
        QVERIFY(!rawCleared.contains("initialZoneName"));
        const QJsonArray rawPictures = rawCleared.value("pictures").toArray();
        QVERIFY(!rawPictures.at(0).toObject().contains("endZoneName"));
        QVERIFY(!rawPictures.at(1).toObject().contains("startZoneName"));

        // Existing v1 manifests without zone name keys open cleanly.
        ProjectStore::Project reopenedCleared;
        QCOMPARE(ProjectStore::open(folder, reopenedCleared), QString{});
        QCOMPARE(reopenedCleared.initialZoneName, QString());

        // Non-string zone names are rejected as invalid manifests.
        QJsonObject badRoot = rawCleared;
        badRoot.insert("initialZoneName", 123);
        QVERIFY(write(QDir(folder).filePath("presenter.json"), QJsonDocument(badRoot).toJson()));
        ProjectStore::Project invalid;
        QVERIFY(!ProjectStore::open(folder, invalid).isEmpty());

        QJsonObject badPicRoot = rawCleared;
        QJsonArray badPics = badPicRoot.value("pictures").toArray();
        QJsonObject badPic = badPics.at(0).toObject();
        badPic.insert("endZoneName", 42);
        badPics[0] = badPic;
        badPicRoot.insert("pictures", badPics);
        QVERIFY(write(QDir(folder).filePath("presenter.json"), QJsonDocument(badPicRoot).toJson()));
        QVERIFY(!ProjectStore::open(folder, invalid).isEmpty());
    }


    void undoAndRedoRestoreCommittedProjectEditsAndBranch() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();
        QVERIFY(!backend.canUndo());
        QVERIFY(!backend.canRedo());

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString picturePath = dir.filePath("Picture.png");
        const QString songPath = dir.filePath("Song.wav");
        QVERIFY(image.save(picturePath));
        QVERIFY(write(songPath, "audio"));
        backend.importPictureUrls({QUrl::fromLocalFile(picturePath)});
        const auto picture = backend.project().pictures.first();
        backend.reusePicture(picture.id);
        const auto reused = backend.project().pictures.last();
        backend.importSongUrls({QUrl::fromLocalFile(songPath)});
        runner.completeProbe(2'000'000);
        const auto song = backend.project().soundtrack.first();
        backend.toggleFixedTime(picture.id, false, true);
        QCOMPARE(backend.project().pictures.first().fixedEndUs, std::optional<qint64>{1'000'000});
        backend.setFixedTime(picture.id, false, 3'000'000);
        QVERIFY(backend.timeline().conflicts.contains(picture.id));
        backend.removePicture(picture.id);
        backend.removeSong(0);
        QCOMPARE(backend.timeline().durationUs, 0);

        backend.undo();
        QCOMPARE(backend.timeline().durationUs, 2'000'000);
        QCOMPARE(backend.project().soundtrack.first().path, song.path);
        backend.undo();
        QCOMPARE(backend.project().pictures.first().id, picture.id);
        QCOMPARE(backend.project().pictures.last().id, reused.id);
        QVERIFY(backend.timeline().conflicts.contains(picture.id));
        QCOMPARE(read(QDir(picker.folder).filePath(song.path)), QByteArray("audio"));
        QVERIFY(QFileInfo::exists(QDir(picker.folder).filePath(picture.path)));

        ProjectStore::Project saved;
        QCOMPARE(ProjectStore::open(picker.folder, saved), QString{});
        QCOMPARE(saved.pictures, backend.project().pictures);
        QCOMPARE(saved.soundtrack.first().path, song.path);
        backend.undo();
        QVERIFY(backend.timeline().conflicts.isEmpty());
        QCOMPARE(backend.timeline().zones.first().endUs, 1'000'000);
        backend.redo();
        QVERIFY(backend.timeline().conflicts.contains(picture.id));
        backend.redo();
        QCOMPARE(backend.project().pictures.first().id, reused.id);
        backend.redo();
        QCOMPARE(backend.timeline().durationUs, 0);
        QVERIFY(!backend.canRedo());
        backend.undo();
        backend.undo();
        backend.undo();
        backend.setFixedTime(picture.id, false, 1'000'000); // This no-op preserves Redo.
        QVERIFY(backend.canRedo());
        backend.removePicture(reused.id);
        QVERIFY(!backend.canRedo());
        QCOMPARE(backend.project().pictures.first().id, picture.id);

        backend.closeProject();
        QVERIFY(!backend.canUndo());
        QVERIFY(!backend.canRedo());
        backend.openRecentProject(picker.folder);
        QVERIFY(!backend.canUndo());
        QVERIFY(!backend.canRedo());
        QCOMPARE(backend.project().pictures.first().id, picture.id);
    }


    void failedHistoryAutosaveLeavesTheCurrentEditAndRedoBranchIntact() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        Backend backend(picker, settings);
        picker.folder = dir.filePath("Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString path = dir.filePath("Picture.png");
        QVERIFY(image.save(path));
        backend.importPictureUrls({QUrl::fromLocalFile(path)});
        const auto picture = backend.project().pictures.first();
        backend.reusePicture(picture.id);
        const auto reused = backend.project().pictures.last();
        backend.undo();
        QVERIFY(backend.canRedo());

        // A directory at the destination makes the atomic rename fail on any platform.
        const QString manifest = QDir(picker.folder).filePath("presenter.json");
        const QString backup = dir.filePath("saved.json");
        QVERIFY(QFile::rename(manifest, backup));
        QVERIFY(QDir().mkdir(manifest));
        backend.undo();
        backend.redo();
        backend.removePicture(picture.id);
        QVERIFY(!backend.errorMessage().isEmpty());
        QVERIFY(backend.canUndo());
        QVERIFY(backend.canRedo());
        QCOMPARE(backend.project().pictures, QList<ProjectStore::Picture>{picture});

        QVERIFY(QDir().rmdir(manifest));
        QVERIFY(QFile::rename(backup, manifest));
        backend.redo();
        QCOMPARE(backend.project().pictures, (QList<ProjectStore::Picture>{picture, reused}));
        QVERIFY(backend.errorMessage().isEmpty());

        backend.undo();
        picker.folder = dir.filePath("Another Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();
        QVERIFY(!backend.canUndo());
        QVERIFY(!backend.canRedo());
        QVERIFY(backend.project().pictures.isEmpty());
    }


    void cancellationAndInvalidManifestPreserveTheCurrentProject() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        Backend backend(picker, settings);
        backend.newProject();
        QVERIFY(backend.projectFolder().isEmpty());
        QVERIFY(backend.errorMessage().isEmpty());
        QVERIFY(QDir(dir.path()).mkdir("Good"));
        QVERIFY(QDir(dir.path()).mkdir("Broken"));

        picker.folder = dir.filePath("Good");
        backend.newProject();
        backend.newProject();
        QVERIFY(!backend.errorMessage().isEmpty());
        QCOMPARE(backend.projectFolder(), QFileInfo(dir.filePath("Good")).canonicalFilePath());
        const QString broken = dir.filePath("Broken/presenter.json");
        QVERIFY(write(broken, "{ malformed JSON"));
        picker.folder = dir.filePath("Broken");
        backend.openProject();
        QVERIFY(!backend.errorMessage().isEmpty());
        QCOMPARE(backend.projectFolder(), QFileInfo(dir.filePath("Good")).canonicalFilePath());
        QCOMPARE(backend.recentProjects(), QStringList{QFileInfo(dir.filePath("Good")).canonicalFilePath()});
    }


    void songsImportedFromThePickerKeepTheirOrderAndPortableCopies() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Audio Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        const QString first = dir.filePath("Introduction.MP3");
        const QString second = dir.filePath("Main.wav");
        const QString third = dir.filePath("Credits.m4a");
        QVERIFY(write(first, "one"));
        QVERIFY(write(second, "two"));
        QVERIFY(write(third, "three"));
        picker.files = {QUrl::fromLocalFile(first), QUrl::fromLocalFile(second), QUrl::fromLocalFile(third)};
        backend.importSongs();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::OpenFiles);
        QVERIFY(picker.lastRequest.multiple);
        QVERIFY(backend.soundtrack().isEmpty());

        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(1'100'001);
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(1'200'002);
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(900'000);
        QTRY_COMPARE(backend.soundtrackDurationUs(), 3'200'003);
        QCOMPARE(backend.songSeams(), (QVariantList{1'100'001, 2'300'003}));
        const QVariantList soundtrack = backend.soundtrack();
        QCOMPARE(soundtrack.size(), 3);
        QCOMPARE(soundtrack[0].toMap().value("name").toString(), QString("Introduction.MP3"));
        QCOMPARE(soundtrack[1].toMap().value("name").toString(), QString("Main.wav"));
        QCOMPARE(soundtrack[2].toMap().value("name").toString(), QString("Credits.m4a"));
        const QString firstCopy = soundtrack[0].toMap().value("path").toString();
        QVERIFY(QDir::isRelativePath(firstCopy));
        QVERIFY(!firstCopy.contains('\\'));
        QCOMPARE(read(QDir(picker.folder).filePath(firstCopy)), QByteArray("one"));
        QCOMPARE(read(first), QByteArray("one"));

        backend.closeProject();
        backend.openRecentProject(picker.folder);
        QCOMPARE(backend.soundtrack(), soundtrack);
        QCOMPARE(backend.soundtrackDurationUs(), 3'200'003);
    }


    void soundtrackEditsAutosaveAndReloadFromAMovedProject() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Original");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        const QString first = dir.filePath("First.wav");
        const QString second = dir.filePath("Second.mp3");
        QVERIFY(write(first, "one"));
        QVERIFY(write(second, "two"));
        backend.importSongUrls({QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)});
        runner.completeProbe(3'400'000);
        runner.completeProbe(1'200'000);
        const QString firstCopy = backend.soundtrack().first().toMap().value("path").toString();

        backend.moveSong(1, 0);
        QCOMPARE(backend.songSeams(), QVariantList{1'200'000});
        backend.closeProject();
        backend.openRecentProject(picker.folder);
        QCOMPARE(backend.soundtrack().first().toMap().value("name").toString(), QString("Second.mp3"));
        QCOMPARE(backend.songSeams(), QVariantList{1'200'000});
        backend.removeSong(1);
        QCOMPARE(backend.soundtrackDurationUs(), 1'200'000);
        QVERIFY(backend.songSeams().isEmpty());
        QCOMPARE(read(QDir(picker.folder).filePath(firstCopy)), QByteArray("one"));

        backend.closeProject();
        const QString moved = dir.filePath("Moved");
        QVERIFY(QDir().rename(picker.folder, moved));
        const QString manifest = QDir(moved).filePath("presenter.json");
        QJsonObject data = readCatalog(manifest);
        QJsonObject song = data.value("soundtrack").toArray().first().toObject();
        const QString normalized = song.value("path").toString();
        song.insert("path", QString(normalized).replace('/', '\\'));
        data.insert("soundtrack", QJsonArray{song});
        QVERIFY(write(manifest, QJsonDocument(data).toJson()));
        backend.openRecentProject(moved);
        QCOMPARE(backend.soundtrack().size(), 1);
        QCOMPARE(backend.soundtrack().first().toMap().value("path").toString(), normalized);
        QCOMPARE(read(QDir(moved).filePath(normalized)), QByteArray("two"));
    }


    void closingAProjectCancelsItsPendingSongImports() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        FakeMediaProcessRunner runner;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings, runner);
        picker.folder = dir.filePath("Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        const QString song = dir.filePath("Song.wav");
        QVERIFY(write(song, "song"));
        backend.importSongUrls({QUrl::fromLocalFile(song), QUrl::fromLocalFile(song)});
        QVERIFY(backend.importingSongs());
        backend.closeProject();
        backend.openRecentProject(picker.folder);
        backend.importSongUrls({QUrl::fromLocalFile(song)});

        // A completion already in flight must not commit to a reopened Project.
        runner.completeProbe(400'000);
        QVERIFY(backend.soundtrack().isEmpty());
        QVERIFY(backend.importingSongs());
        runner.completeProbe(900'000);
        QCOMPARE(backend.soundtrackDurationUs(), 900'000);
        QCOMPARE(backend.soundtrack().size(), 1);
        QVERIFY(!backend.importingSongs());
    }


    void realProbeImportsASongAndSkipsUnreadableAudio() {
        if (QStandardPaths::findExecutable("ffprobe").isEmpty())
            QSKIP("ffprobe is unavailable");

        QTemporaryDir dir;
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        picker.folder = dir.filePath("Project");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        // 1,000 samples of 16-bit mono PCM at 8,000 Hz is 125 ms.
        QByteArray wave;
        QDataStream header(&wave, QIODevice::WriteOnly);
        header.setByteOrder(QDataStream::LittleEndian);
        header.writeRawData("RIFF", 4);
        header << quint32(2036);
        header.writeRawData("WAVEfmt ", 8);
        header << quint32(16) << quint16(1) << quint16(1) << quint32(8000) << quint32(16000)
               << quint16(2) << quint16(16);
        header.writeRawData("data", 4);
        header << quint32(2000);
        wave.append(QByteArray(2000, '\0'));

        const QString unreadable = dir.filePath("Broken.wav");
        const QString playable = dir.filePath("Entrée [opening].wav");
        QVERIFY(write(unreadable, "unreadable"));
        QVERIFY(write(playable, wave));
        backend.importSongUrls({QUrl::fromLocalFile(unreadable), QUrl::fromLocalFile(playable)});
        QVERIFY(backend.importingSongs());
        QVERIFY(backend.soundtrack().isEmpty());
        QTRY_VERIFY(!backend.importingSongs());
        QCOMPARE(backend.soundtrack().size(), 1);
        QCOMPARE(backend.soundtrack().first().toMap().value("name").toString(), QString("Entrée [opening].wav"));
        QCOMPARE(backend.soundtrackDurationUs(), 125'000);
        QVERIFY(backend.errorMessage().contains("Broken.wav"));
    }


    void pictureCopiesAndReuseSurviveMovingTheProject() {
        QTemporaryDir dir;
        FakeFilePicker picker;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        picker.folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(picker.folder));
        backend.newProject();

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString source = dir.filePath("Cover.png");
        QVERIFY(image.save(source, "PNG"));
        picker.files = {QUrl::fromLocalFile(source)};
        backend.importPictures();

        QCOMPARE(backend.project().pictures.size(), 1);
        const auto original = backend.project().pictures.first();
        QVERIFY(QDir::isRelativePath(original.path));
        QVERIFY(original.path.startsWith("media/"));
        QCOMPARE(read(QDir(picker.folder).filePath(original.path)), read(source));
        QVERIFY(!backend.pictures().first().toMap().value("timed").toBool());

        backend.reusePicture(original.id);
        QCOMPARE(backend.project().pictures.size(), 2);
        const auto reused = backend.project().pictures.last();
        QVERIFY(original.id != reused.id);
        QCOMPARE(reused.path, original.path);
        backend.closeProject();

        const QString moved = dir.filePath("Moved Slides");
        QVERIFY(QDir().rename(picker.folder, moved));
        const QString manifest = QDir(moved).filePath("presenter.json");
        QJsonObject data = readCatalog(manifest);
        QJsonArray pictures = data.value("pictures").toArray();
        QJsonObject first = pictures.first().toObject();
        first.insert("path", QString(original.path).replace('/', '\\'));
        pictures.replace(0, first);
        data.insert("pictures", pictures);
        QVERIFY(write(manifest, QJsonDocument(data).toJson()));

        backend.openRecentProject(moved);
        QCOMPARE(backend.project().pictures.size(), 2);
        QCOMPARE(backend.project().pictures.first().path, original.path);
        QCOMPARE(backend.project().pictures.last().id, reused.id);
        const QString copied = QDir(moved).filePath(original.path);
        QCOMPARE(backend.pictures().first().toMap().value("source").toUrl(), QUrl::fromLocalFile(copied));
        backend.removePicture(original.id);
        backend.removePicture(reused.id);
        backend.closeProject();
        backend.openRecentProject(moved);
        QVERIFY(backend.project().pictures.isEmpty());
        QCOMPARE(read(copied), read(source));

        backend.importPictureUrls({QUrl::fromLocalFile(copied)});
        QCOMPARE(backend.project().pictures.size(), 1);
        QCOMPARE(backend.project().pictures.first().path, original.path);
    }


    void exportRequiresPicturesSoundtrackAndNoTimingConflicts() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        FakeFilePicker picker;
        picker.folder = folder;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();
        picker.lastRequest = {};
        backend.startExport();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString picture = dir.filePath("Slide.png");
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        backend.startExport();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);

        const QString song = dir.filePath("Song.wav");
        QVERIFY(write(song, "audio"));
        backend.importSongUrls({QUrl::fromLocalFile(song)});
        runner.completeProbe(1'000'000);
        const QString pictureId = backend.project().pictures.first().id;
        backend.setFixedTime(pictureId, true, 1'500'000);
        backend.startExport();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);

        backend.removePicture(pictureId);
        backend.startExport();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::Folder);

        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        picker.folder.clear(); // Dismiss the save dialog.
        backend.startExport();
        QCOMPARE(picker.lastRequest.mode, FilePicker::Mode::SaveFile);
        QCOMPARE(picker.lastRequest.initialFolder, folder);
        QCOMPARE(picker.lastRequest.filters.first().patterns, QStringList{"*.mp4"});
    }


    void exportReportsProgressCancellationAndErrorsAcrossProjectChanges() {
        QTemporaryDir dir;
        const QString folder = dir.filePath("Slides");
        QVERIFY(QDir().mkdir(folder));
        FakeFilePicker picker;
        picker.folder = folder;
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::blue);
        const QString picture = dir.filePath("Slide.png");
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        const QString song = dir.filePath("Song.wav");
        QVERIFY(write(song, "audio"));
        backend.importSongUrls({QUrl::fromLocalFile(song)});
        runner.completeProbe(1'000'000);

        picker.folder = dir.filePath("Export.mp4");
        backend.startExport();
        QVERIFY(backend.exportInProgress());
        QCOMPARE(runner.exportRequest.destination, picker.folder);
        QCOMPARE(runner.exportRequest.project.folder, folder);
        runner.exportProgress(0.42);
        QCOMPARE(backend.exportProgress(), 0.42);

        backend.closeProject();
        QVERIFY(backend.exportInProgress());
        backend.cancelExport();
        QVERIFY(backend.exportCancelling());
        QVERIFY(runner.exportCancelled);
        runner.exportCompletion({{}, true});
        QVERIFY(!backend.exportInProgress());
        QCOMPARE(backend.exportMessage(), QString("Export canceled."));
        QVERIFY(!backend.exportError());

        backend.openRecentProject(folder);
        backend.startExport();
        runner.exportCompletion({"Disk is full", false});
        QVERIFY(!backend.exportInProgress());
        QVERIFY(backend.exportError());
        QVERIFY(backend.exportMessage().contains("Disk is full"));

        backend.startExport();
        runner.exportCompletion({});
        QVERIFY(!backend.exportInProgress());
        QVERIFY(!backend.exportError());
        QCOMPARE(backend.exportProgress(), 1.0);
        QVERIFY(backend.exportMessage().contains(QDir::toNativeSeparators(picker.folder)));
    }


    void previewSeeksToPicturesAndBlackZonesAtExactCuts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        Backend backend(picker, settings);
        QVERIFY(write(dir.filePath("presenter.json"), R"({
            "version": 1,
            "soundtrack": [{"path": "media/Track.wav", "name": "Track.wav", "durationUs": 10000000}],
            "pictures": [
                {"id": "one", "path": "media/One.png", "name": "One.png", "fixedStartUs": 2000000},
                {"id": "two", "path": "media/Two.png", "name": "Two.png"}
            ]
        })"));
        backend.openRecentProject(dir.path());
        QCOMPARE(backend.soundtrackDurationUs(), 10'000'000);
        QCOMPARE(backend.previewPositionUs(), 0);
        QVERIFY(backend.previewPictureUrl().isEmpty());

        backend.seekPreview(1'999'999);
        QVERIFY(backend.previewPictureUrl().isEmpty());
        backend.seekPreview(2'000'000);
        QCOMPARE(backend.previewPictureUrl(), QUrl::fromLocalFile(dir.filePath("media/One.png")));
        backend.seekPreview(5'999'999);
        QCOMPARE(backend.previewPictureUrl(), QUrl::fromLocalFile(dir.filePath("media/One.png")));
        backend.seekPreview(6'000'000);
        QCOMPARE(backend.previewPictureUrl(), QUrl::fromLocalFile(dir.filePath("media/Two.png")));
        backend.seekPreview(12'000'000);
        QCOMPARE(backend.previewPositionUs(), 10'000'000);
        QCOMPARE(backend.previewPictureUrl(), QUrl::fromLocalFile(dir.filePath("media/Two.png")));

        backend.removeSong(0);
        backend.seekPreview(6'000'000);
        QCOMPARE(backend.previewPositionUs(), 0);
        QVERIFY(backend.previewPictureUrl().isEmpty());
    }


    void previewPlaysAndSeeksAcrossSongSeamsWithTimingConflicts() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkdir("media"));
        QVERIFY(writeTestTrack(dir.filePath("media/Repeated.wav")));
        QVERIFY(write(dir.filePath("presenter.json"), R"({
            "version": 1,
            "soundtrack": [
                {"path": "media/Repeated.wav", "name": "First.wav", "durationUs": 2000000},
                {"path": "media/Repeated.wav", "name": "Second.wav", "durationUs": 2000000}
            ],
            "pictures": [
                {"id": "one", "path": "media/One.png", "name": "One.png", "fixedStartUs": 1000000, "fixedEndUs": 3000000},
                {"id": "two", "path": "media/Two.png", "name": "Two.png", "fixedStartUs": 1500000}
            ]
        })"));
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        Backend backend(picker, settings);
        backend.openRecentProject(dir.path());
        QCOMPARE(backend.soundtrackDurationUs(), 4'000'000);
        QVERIFY(backend.previewPictureUrl().isEmpty());

        backend.seekPreview(1'600'000);
        backend.togglePreviewPlayback();
        QVERIFY(backend.previewPlaying());
        QTRY_VERIFY_WITH_TIMEOUT(backend.previewPositionUs() > 2'050'000, 5000);
        QVERIFY(backend.previewPictureUrl().isEmpty());

        backend.seekPreview(500'000);
        backend.seekPreview(2'850'000);
        backend.seekPreview(1'000'000);
        QCOMPARE(backend.previewPositionUs(), 1'000'000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.previewPositionUs() > 1'050'000, 5000);
        QVERIFY(backend.previewPositionUs() < 2'000'000);

        backend.togglePreviewPlayback();
        QVERIFY(!backend.previewPlaying());
        const qint64 paused = backend.previewPositionUs();
        QTest::qWait(120);
        QCOMPARE(backend.previewPositionUs(), paused);
        backend.togglePreviewPlayback();
        backend.openRecentProject(dir.path());
        QVERIFY(!backend.previewPlaying());
        QCOMPARE(backend.previewPositionUs(), 0);
    }


    void previewKeepsTheLastPictureAtTheEndAndRestartsFromTheBeginning() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QDir(dir.path()).mkdir("media"));
        QVERIFY(writeTestTrack(dir.filePath("media/Track.wav")));
        QVERIFY(write(dir.filePath("presenter.json"), R"({
            "version": 1,
            "soundtrack": [{"path": "media/Track.wav", "name": "Track.wav", "durationUs": 2000000}],
            "pictures": [
                {"id": "one", "path": "media/One.png", "name": "One.png"},
                {"id": "two", "path": "media/Two.png", "name": "Two.png"}
            ]
        })"));
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        Backend backend(picker, settings);
        backend.openRecentProject(dir.path());
        backend.seekPreview(700'000);
        const auto opening = QUrl::fromLocalFile(dir.filePath("media/One.png"));
        const auto closing = QUrl::fromLocalFile(dir.filePath("media/Two.png"));
        QCOMPARE(backend.previewPictureUrl(), opening);
        backend.togglePreviewPlayback();
        QTRY_COMPARE_WITH_TIMEOUT(backend.previewPictureUrl(), closing, 5000);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.previewPlaying(), 5000);
        QCOMPARE(backend.previewPositionUs(), 2'000'000);
        QCOMPARE(backend.previewPictureUrl(), closing);

        backend.togglePreviewPlayback();
        QCOMPARE(backend.previewPositionUs(), 0);
        QCOMPARE(backend.previewPictureUrl(), opening);
        QTRY_VERIFY_WITH_TIMEOUT(backend.previewPositionUs() > 50'000, 5000);
    }


    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }


    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }


#ifdef Q_OS_LINUX
    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY2(events.listen(hypr.filePath("events.sock")), qPrintable(events.errorString()));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }


    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY2(events.listen(hypr.filePath("events.sock")), qPrintable(events.errorString()));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

#endif


    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }


    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }


    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }


    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }


    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QFile englishFile(sources + "/i18n/en.json");
        QVERIFY(englishFile.open(QIODevice::ReadOnly));
        static const QRegularExpression keyLine("^    (\"((?:[^\"\\\\]|\\\\.)+)\"):");
        QString previousKey;
        const QStringList lines = QString::fromUtf8(englishFile.readAll()).split('\n');
        for (const QString &line : lines) {
            const auto match = keyLine.match(line);
            if (!match.hasMatch())
                continue;
            const QString key = QJsonDocument::fromJson("[" + match.captured(1).toUtf8() + "]").array().first().toString();
            if (!previousKey.isEmpty() && !(previousKey < key))
                problems << "not in alphabetical order in en.json: " + key;
            previousKey = key;
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }


    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void videoClipsImportPersistAndUndo() {
        QTemporaryDir root;
        const QString projectDir = root.filePath("proj");
        QVERIFY(QDir().mkpath(projectDir));
        const QString clipSrc = root.filePath("sample.mp4");
        QVERIFY(write(clipSrc, "fake-mp4-data"));

        QSettings settings(root.filePath("s.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = projectDir;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        backend.importPictureUrls({QUrl::fromLocalFile(clipSrc)});
        QCOMPARE(runner.videoProbes.size(), 1);
        runner.completeVideoProbe(4'000'000);

        QCOMPARE(backend.project().pictures.size(), 1);
        const auto &clip = backend.project().pictures.first();
        QVERIFY(clip.isVideo());
        QCOMPARE(clip.durationUs, 4'000'000);
        QVERIFY(QFileInfo(QDir(projectDir).filePath(clip.path)).isFile());

        ProjectStore::Project reloaded;
        QCOMPARE(ProjectStore::open(projectDir, reloaded), QString());
        QCOMPARE(reloaded.pictures.size(), 1);
        QVERIFY(reloaded.pictures.first().isVideo());
        QCOMPARE(reloaded.pictures.first().durationUs, 4'000'000);

        backend.undo();
        QCOMPARE(backend.project().pictures.size(), 0);
        QVERIFY(QFileInfo(QDir(projectDir).filePath(clip.path)).isFile());
        backend.redo();
        QCOMPARE(backend.project().pictures.size(), 1);
    }

    void previewPictureChangedOnlyOnItemTransition() {
        QTemporaryDir root;
        const QString projectDir = root.filePath("proj");
        QVERIFY(QDir().mkpath(projectDir));
        const QString songSrc = root.filePath("song.wav");
        QVERIFY(writeTestTrack(songSrc));
        const QString picSrc = root.filePath("pic.png");
        QImage(16, 16, QImage::Format_RGB32).save(picSrc, "PNG");
        const QString clipSrc = root.filePath("clip.mp4");
        QVERIFY(write(clipSrc, "fake-mp4-data"));

        QSettings settings(root.filePath("s.ini"), QSettings::IniFormat);
        FakeFilePicker picker;
        picker.folder = projectDir;
        FakeMediaProcessRunner runner;
        Backend backend(picker, settings, runner);
        backend.newProject();

        backend.importSongUrls({QUrl::fromLocalFile(songSrc)});
        runner.completeProbe(10'000'000);
        backend.importPictureUrls({QUrl::fromLocalFile(picSrc), QUrl::fromLocalFile(clipSrc)});
        runner.completeVideoProbe(5'000'000);

        // Picture is [0, 10s), Video Clip is [10s, 15s).
        backend.seekPreview(0);
        QVERIFY(!backend.previewIsVideo());

        QSignalSpy pictureChanged(&backend, &Backend::previewPictureChanged);
        // Seeking within the same Picture must not emit previewPictureChanged.
        backend.seekPreview(3'000'000);
        backend.seekPreview(7'000'000);
        QCOMPARE(pictureChanged.count(), 0);

        // Crossing into the Video Clip emits previewPictureChanged once.
        backend.seekPreview(10'000'000);
        QCOMPARE(pictureChanged.count(), 1);
        QVERIFY(backend.previewIsVideo());
        QCOMPARE(backend.previewVideoOffsetMs(), 0);

        // Seeking within the same Video Clip must not emit previewPictureChanged.
        backend.seekPreview(11'500'000);
        backend.seekPreview(13'200'000);
        QCOMPARE(pictureChanged.count(), 1);
        QCOMPARE(backend.previewVideoOffsetMs(), 3200);

        // Crossing back to the Picture emits previewPictureChanged once.
        backend.seekPreview(5'000'000);
        QCOMPARE(pictureChanged.count(), 2);
        QVERIFY(!backend.previewIsVideo());
    }

};

QTEST_MAIN(BackendTests)
#include "backend_tests.moc"

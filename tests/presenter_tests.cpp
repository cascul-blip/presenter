#include <QDataStream>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QPointer>
#include <QSettings>
#include <QStandardPaths>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "filepicker.h"
#include "mediaprocessrunner.h"
#include "theme.h"
#include "translator.h"

namespace {

class FakeFilePicker : public FilePicker {
public:
    QString folder;
    Request lastRequest;
    QList<QUrl> files;

    void pick(const Request &request, Completion completion) override {
        lastRequest = request;
        completion({request.mode == Mode::OpenFiles ? files
                    : folder.isEmpty() ? QList<QUrl>{} : QList<QUrl>{QUrl::fromLocalFile(folder)}, {}});
    }
};

class FakeMediaProcessRunner : public MediaProcessRunner {
public:
    void probeAudio(const QString &, QObject *, ProbeCompletion completion) override {
        probes.append(std::move(completion));
    }

    void completeProbe(qint64 durationUs) {
        auto complete = probes.takeFirst();
        complete({durationUs, {}});
    }

    CancelExport renderVideo(ExportRequest request, QObject *, ExportProgress progress,
                             ExportCompletion completion) override {
        exportRequest = std::move(request);
        exportProgress = std::move(progress);
        exportCompletion = std::move(completion);
        exportCancelled = false;
        return [this] {
            exportCancelled = true;
            return true;
        };
    }

    QList<ProbeCompletion> probes;
    ExportRequest exportRequest;
    ExportProgress exportProgress;
    ExportCompletion exportCompletion;
    bool exportCancelled = false;
};

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Two seconds of PCM with the whole fixture generated locally.
bool writeTestTrack(const QString &path) {
    constexpr qint32 sampleRate = 8'000;
    const QByteArray silence(2 * sampleRate * 2, '\0');
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    QDataStream wave(&file);
    wave.setByteOrder(QDataStream::LittleEndian);
    wave.writeRawData("RIFF", 4);
    wave << quint32(36 + silence.size());
    wave.writeRawData("WAVEfmt ", 8);
    wave << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
         << quint32(2 * sampleRate) << quint16(2) << quint16(16);
    wave.writeRawData("data", 4);
    wave << quint32(silence.size());
    return wave.writeRawData(silence.constData(), silence.size()) == silence.size();
}

#ifdef Q_OS_LINUX
int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

#endif

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

void typeText(QQuickWindow *window, const QString &text) {
    for (const QChar ch : text) {
        const Qt::Key key = ch == ':' ? Qt::Key_Colon
                          : ch == '.' ? Qt::Key_Period
                          : ch == '-' ? Qt::Key_Minus
                          : ch == ' ' ? Qt::Key_Space
                          : (ch.toUpper() >= QChar('A') && ch.toUpper() <= QChar('Z'))
                              ? Qt::Key(Qt::Key_A + ch.toUpper().toLatin1() - 'A')
                          : ch.isDigit() ? Qt::Key(Qt::Key_0 + ch.digitValue())
                                         : Qt::Key_unknown;
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, QString(ch));
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, QString(ch));
        QCoreApplication::sendEvent(window, &press);
        QCoreApplication::sendEvent(window, &release);
    }
}

void clickItem(QQuickWindow *window, QQuickItem *root, const QString &name,
               Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    // A delegate exists before Qt Quick positions its children.
    QSignalSpy frames(window, &QQuickWindow::frameSwapped);
    window->update();
    QTRY_VERIFY(!frames.isEmpty());
    auto *target = item(root, name);
    QVERIFY(target && target->isVisible());
    for (auto *ancestor = target->parentItem(); ancestor; ancestor = ancestor->parentItem()) {
        const QVariant contentY = ancestor->property("contentY");
        if (!contentY.isValid())
            continue;
        const qreal controlY = target->mapToItem(ancestor, {0, target->height() / 2}).y();
        const qreal extent = ancestor->property("contentHeight").toReal();
        ancestor->setProperty("contentY", qBound(0.0, contentY.toReal() + controlY - ancestor->height() / 2,
                                                 qMax(0.0, extent - ancestor->height())));
    }
    const QPoint center = target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint();
    QTest::mouseClick(window, Qt::LeftButton, modifiers, center);
}

#ifdef Q_OS_LINUX
// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

#endif

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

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

class PresenterTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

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
        picker.files = {QUrl::fromLocalFile(first)};
        click("importSongsButton");
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(1'250'000);
        QTRY_VERIFY(item(workspace, "songTitle0"));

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
        QCOMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 00:01"));

        click("moveSongUp1");
        QTRY_COMPARE(item(workspace, "songTitle0")->property("text").toString(), QString("Second.m4a"));
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 00:03"));
        const QString copy = backend.soundtrack().first().toMap().value("path").toString();
        click("removeSong0");
        QTRY_VERIFY(!item(workspace, "songSeam0"));
        QCOMPARE(read(QDir(picker.folder).filePath(copy)), QByteArray("two"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_VERIFY(item(workspace, "songSeam0"));
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 00:03"));
        click("undoButton");
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 00:01"));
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
        click("snapFixedEnd");
        auto *snapMenu = window->findChild<QObject *>("snapFixedEndMenu");
        QVERIFY(snapMenu);
        QTRY_VERIFY(snapMenu->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(backend.project().pictures.at(0).fixedEndUs.value_or(-1), 1'250'000);
        click("fixedStartCheck");
        QTRY_COMPARE(backend.project().pictures.at(0).fixedStartUs.value_or(-1), 0);

        auto *fixedDrag = item(workspace, "pictureDragHandle0");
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

        // 1. With 2 songs (0..1:00, 1:00..2:00) and 3 flexible Pictures, Song Seam 0 renders
        // inside storyboardZone0 vertically between [P1, P2] above and [P3] below.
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

        // 4. Empty Zone 0 (0..1:00) is visible; dragging flexible P3 onto it highlights the Empty Zone
        // and sets P3's Fixed Start = 0:00.
        QTRY_VERIFY(item(workspace, "blackZone0") && item(workspace, "blackZone0")->isVisible());
        QTRY_COMPARE(item(workspace, "pictureName2")->property("text").toString(), QString("P3.png"));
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
        for (const QString &name : {"Flex.png", "Start.png", "End.png", "Conflict.png"})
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

        // Flexible Picture hides "Fixed"; Fixed Start, Fixed End, and conflicted Fixed Time all show it.
        QVERIFY(!fixed0->isVisible());
        QVERIFY(fixed1->isVisible());
        QVERIFY(fixed2->isVisible());
        QVERIFY(fixed3->isVisible());
        QCOMPARE(fixed1->property("text").toString(), QString("Fixed"));
        QCOMPARE(fixed2->property("text").toString(), QString("Fixed"));
        QCOMPARE(fixed3->property("text").toString(), QString("Fixed"));

        // Dark theme green is used on both normal and conflicted fixed Pictures.
        QVERIFY(!theme.light());
        const QColor darkGreen("#4ade80");
        QCOMPARE(fixed1->property("color").value<QColor>(), darkGreen);
        auto *card3 = item(workspace, "pictureCard3");
        QVERIFY(card3 && card3->property("hasTimingConflict").toBool());
        QCOMPARE(fixed3->property("color").value<QColor>(), darkGreen);

        // Positioned in the bottom-right row next to the reuse (+) and remove (x) buttons.
        auto *remove1 = item(workspace, "removePicture1");
        auto *card1 = item(workspace, "pictureCard1");
        QVERIFY(remove1 && card1);
        QTRY_VERIFY(fixed1->width() > 0 && remove1->width() > 0);
        const QPointF removeTopRight = remove1->mapToItem(card1, QPointF(remove1->width(), 0));
        const QPointF fixedTopLeft = fixed1->mapToItem(card1, QPointF(0, 0));
        const qreal removeCenterY = remove1->mapToItem(card1, QPointF(0, remove1->height() / 2.0)).y();
        const qreal fixedCenterY = fixed1->mapToItem(card1, QPointF(0, fixed1->height() / 2.0)).y();
        QVERIFY(fixedTopLeft.x() >= removeTopRight.x() - 1.0);
        QVERIFY(qAbs(fixedCenterY - removeCenterY) <= 2.0);

        // Live drag preview: dragging flexible Picture 0 onto Song Seam 0 shows "Fixed" before release.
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

        // Initial labels: Zone 1 (0..4s), Empty Zone (4..8s), Zone 2 (8..12s).
        QTRY_COMPARE(item(workspace, "zoneName0")->property("text").toString(), QString("Zone 1"));
        QCOMPARE(item(workspace, "zoneTime0")->property("text").toString(), QString(" · 00:00 – 00:04"));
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
        QCOMPARE(item(workspace, "zoneTime0")->property("text").toString(), QString(" · 00:00 – 00:04"));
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
};

QTEST_MAIN(PresenterTests)
#include "presenter_tests.moc"

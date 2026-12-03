#include <QDataStream>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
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

    QList<ProbeCompletion> probes;
};

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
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
        QCOMPARE(backend.projectFolder(), QFileInfo(picker.folder).canonicalFilePath());

        QTest::keyClick(window, Qt::Key_W, Qt::ControlModifier);
        QTRY_VERIFY(startView->isVisible());
        auto *recent = item(startView, "recentProjectButton");
        QVERIFY(recent);
        const QPoint recentCenter = recent->mapToScene(
            QPointF(recent->width() / 2, recent->height() / 2)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, recentCenter);
        QTRY_VERIFY(workspace->isVisible());

        auto click = [&](const QString &name) {
            auto *button = item(workspace, name);
            QVERIFY(button && button->isVisible());
            const QPoint center = button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
            QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center);
        };
        const QString first = dir.filePath("First.wav");
        const QString second = dir.filePath("Second.m4a");
        QVERIFY(write(first, "one"));
        QVERIFY(write(second, "two"));
        picker.files = {QUrl::fromLocalFile(first)};
        click("importSongsButton");
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(1'250'000);
        QTRY_VERIFY(item(workspace, "songTitle0"));

        QMimeData dragData;
        dragData.setUrls({QUrl::fromLocalFile(second)});
        const QPoint dropPosition = item(workspace, "storyboard")->mapToScene(QPointF(20, 20)).toPoint();
        const auto actions = Qt::CopyAction | Qt::MoveAction;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        QDragEnterEvent enter(QPointF(dropPosition), actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
#else
        QDragEnterEvent enter(dropPosition, actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
#endif
        QCoreApplication::sendEvent(window, &enter);
        QVERIFY(enter.isAccepted());
        QDropEvent drop(dropPosition, actions, &dragData, Qt::LeftButton, Qt::ShiftModifier);
        QCoreApplication::sendEvent(window, &drop);
        QVERIFY(drop.isAccepted());
        QCOMPARE(drop.dropAction(), Qt::CopyAction);
        QTRY_VERIFY(!runner.probes.isEmpty());
        runner.completeProbe(2'500'000);
        QTRY_VERIFY(item(workspace, "songTitle1") && item(workspace, "songSeam0"));
        QCOMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 0:01.25"));

        click("moveSongUp1");
        QTRY_COMPARE(item(workspace, "songTitle0")->property("text").toString(), QString("Second.m4a"));
        QTRY_COMPARE(item(workspace, "songSeam0")->property("text").toString(), QString("Song Seam · 0:02.5"));
        const QString copy = backend.soundtrack().first().toMap().value("path").toString();
        click("removeSong0");
        QTRY_VERIFY(!item(workspace, "songSeam0"));
        QCOMPARE(read(QDir(picker.folder).filePath(copy)), QByteArray("two"));

        auto *help = window->findChild<QObject *>("help");
        QVERIFY(help);
        QTest::keyClick(window, Qt::Key_F1);
        QTRY_VERIFY(help->property("opened").toBool());
        // A Material popup animates out: `opened` drops at once, `visible` after.
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(PresenterTests)
#include "presenter_tests.moc"

#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include <cmath>

#include "backend.h"

namespace {
class SavePicker : public FilePicker {
public:
    QString destination;

    void pick(const Request &, Completion complete) override {
        complete({{QUrl::fromLocalFile(destination)}, {}});
    }
};

QString toolPath(const QString &name) {
#ifdef Q_OS_WIN
    const QString bundled = QDir(QCoreApplication::applicationDirPath()).filePath(name + ".exe");
    if (QFile::exists(bundled))
        return bundled;
#endif
    return QStandardPaths::findExecutable(name);
}

QByteArray run(const QString &program, const QStringList &arguments) {
    QProcess process;
    process.start(program, arguments);
    if (!process.waitForFinished(15'000) || process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        qWarning().noquote() << program << process.errorString() << process.readAllStandardError();
        return {};
    }
    return process.readAllStandardOutput();
}

bool writeTone(const QString &path, int sampleRate, quint32 sampleCount, int frequency) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return false;

    QDataStream wave(&file);
    wave.setByteOrder(QDataStream::LittleEndian);
    wave.writeRawData("RIFF", 4);
    wave << quint32(36 + 2 * sampleCount);
    wave.writeRawData("WAVEfmt ", 8);
    wave << quint32(16) << quint16(1) << quint16(1) << quint32(sampleRate)
         << quint32(2 * sampleRate) << quint16(2) << quint16(16);
    wave.writeRawData("data", 4);
    wave << quint32(2 * sampleCount);
    for (quint32 sample = 0; sample < sampleCount; ++sample)
        wave << qint16(18'000 * std::sin(6.283185307179586 * frequency * sample / sampleRate));
    return wave.status() == QDataStream::Ok && file.flush();
}

int signChanges(const QByteArray &pcm, int first, int last) {
    int changes = 0;
    bool previous = qFromLittleEndian<qint16>(pcm.constData() + 2 * first) < 0;
    for (int sample = first + 1; sample < last; ++sample) {
        const bool negative = qFromLittleEndian<qint16>(pcm.constData() + 2 * sample) < 0;
        if (negative != previous)
            ++changes;
        previous = negative;
    }
    return changes;
}
}

class PresenterExportTests : public QObject {
    Q_OBJECT

private slots:
    void exportsFlexibleAndFixedPicturesAndBlackWithFullSoundtrack() {
        const QString ffmpeg = toolPath("ffmpeg");
        const QString ffprobe = toolPath("ffprobe");
        if (ffmpeg.isEmpty() || ffprobe.isEmpty())
            QSKIP("ffmpeg and ffprobe are required for the real export test");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SavePicker picker;
        picker.destination = dir.filePath("Final [résumé]'s video.mp4");
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        const QString folder = dir.filePath("Project [été]'s");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        backend.openRecentProject(folder);

        const QString redPath = dir.filePath("It's [red].png");
        const QString greenPath = dir.filePath("Skipped image.png");
        const QString bluePath = dir.filePath("Blå image.png");
        QImage red(12, 24, QImage::Format_RGB32);
        QImage blue(24, 12, QImage::Format_RGB32);
        QImage green(16, 9, QImage::Format_RGB32);
        red.fill(Qt::red);
        blue.fill(Qt::blue);
        green.fill(Qt::green);
        QVERIFY(red.save(redPath));
        QVERIFY(green.save(greenPath));
        QVERIFY(blue.save(bluePath));
        backend.importPictureUrls({QUrl::fromLocalFile(redPath), QUrl::fromLocalFile(greenPath),
                                   QUrl::fromLocalFile(bluePath)});

        const QString first = dir.filePath("Piano's [first].wav");
        const QString second = dir.filePath("Flûte [second].wav");
        QVERIFY(writeTone(first, 48'000, 2160, 440));   // 45 ms
        QVERIFY(writeTone(second, 32'000, 2016, 880));  // 63 ms
        backend.importSongUrls({QUrl::fromLocalFile(first), QUrl::fromLocalFile(second)});
        QTRY_COMPARE(backend.soundtrackDurationUs(), 108'000);
        QCOMPARE(backend.project().pictures.size(), 3);
        const QString greenPicture = backend.project().pictures.at(1).id;
        backend.setFixedTime(greenPicture, true, 10'001);
        backend.setFixedTime(greenPicture, false, 20'001);
        const QString bluePicture = backend.project().pictures.at(2).id;
        backend.setFixedTime(bluePicture, true, 30'001);
        backend.setFixedTime(bluePicture, false, 70'001);
        QVERIFY(backend.exportReady());

        backend.startExport();
        QVERIFY(backend.exportInProgress());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exportInProgress(), 30'000);
        QVERIFY2(!backend.exportError(), qPrintable(backend.exportMessage()));
        QVERIFY2(QFile::exists(picker.destination), qPrintable(backend.exportMessage()));

        const auto probe = QJsonDocument::fromJson(run(ffprobe, {"-v", "error", "-show_streams",
            "-show_format", "-of", "json", picker.destination})).object();
        const auto streams = probe.value("streams").toArray();
        QCOMPARE(streams.size(), 2);
        const auto video = streams.at(0).toObject();
        const auto audio = streams.at(1).toObject();
        QCOMPARE(video.value("codec_name").toString(), QString("h264"));
        QCOMPARE(video.value("width").toInt(), 1920);
        QCOMPARE(video.value("height").toInt(), 1080);
        QCOMPARE(video.value("r_frame_rate").toString(), QString("30/1"));
        QCOMPARE(video.value("avg_frame_rate").toString(), QString("30/1"));
        QCOMPARE(video.value("nb_frames").toString(), QString("4"));
        QCOMPARE(audio.value("codec_name").toString(), QString("aac"));
        QCOMPARE(audio.value("duration").toString().toDouble(), 0.108);
        const double duration = probe.value("format").toObject().value("duration").toString().toDouble();
        QVERIFY(duration >= 0.108 && duration < 0.108 + 1.0 / 30);

        // Read a small version of each frame to check the direct cut, side borders and empty Zone.
        const QByteArray pixels = run(ffmpeg, {"-v", "error", "-i", picker.destination, "-an",
            "-vf", "scale=16:10", "-pix_fmt", "rgb24", "-threads", "1", "-f", "rawvideo", "pipe:1"});
        constexpr int frameBytes = 16 * 10 * 3;
        QCOMPARE(pixels.size(), 4 * frameBytes);
        auto channel = [&](int frame, int x, int y, int component) {
            return uchar(pixels.at(frame * frameBytes + (y * 16 + x) * 3 + component));
        };
        auto black = [&](int frame, int x, int y) {
            return channel(frame, x, y, 0) < 16 && channel(frame, x, y, 1) < 16
                && channel(frame, x, y, 2) < 16;
        };
        QVERIFY(channel(0, 8, 5, 0) > 230);
        QVERIFY(black(0, 0, 5));
        QVERIFY(channel(1, 8, 5, 2) > 230);
        QVERIFY(channel(2, 8, 5, 2) > 230);
        QVERIFY(black(3, 8, 5));

        const QByteArray pcm = run(ffmpeg, {"-v", "error", "-i", picker.destination, "-vn",
            "-ac", "1", "-f", "s16le", "pipe:1"});
        QVERIFY(pcm.size() >= 5184 * 2);
        const int lowTone = signChanges(pcm, 480, 1920);
        const int highTone = signChanges(pcm, 2640, 4080);
        QVERIFY(lowTone >= 25 && lowTone <= 28);
        QVERIFY(highTone >= 51 && highTone <= 54);
    }

    void cancellationPreservesOutputAndSubframeSoundtrackStillExports() {
        const QString ffmpeg = toolPath("ffmpeg");
        const QString ffprobe = toolPath("ffprobe");
        if (ffmpeg.isEmpty() || ffprobe.isEmpty())
            QSKIP("ffmpeg and ffprobe are required for the real export test");

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SavePicker picker;
        picker.destination = dir.filePath("Output.mp4");
        QSettings settings(dir.filePath("settings.ini"), QSettings::IniFormat);
        Backend backend(picker, settings);
        const QString folder = dir.filePath("Project");
        QVERIFY(QDir().mkdir(folder));
        ProjectStore::Project project;
        QVERIFY(ProjectStore::create(folder, project).isEmpty());
        backend.openRecentProject(folder);

        const QString picture = dir.filePath("Slide.png");
        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::white);
        QVERIFY(image.save(picture));
        backend.importPictureUrls({QUrl::fromLocalFile(picture)});
        const QString song = dir.filePath("Half a millisecond.wav");
        QVERIFY(writeTone(song, 48'000, 24, 440));
        backend.importSongUrls({QUrl::fromLocalFile(song)});
        QTRY_COMPARE(backend.soundtrackDurationUs(), 500);

        QFile previous(picker.destination);
        QVERIFY(previous.open(QIODevice::WriteOnly));
        const QByteArray existing("existing output");
        QCOMPARE(previous.write(existing), existing.size());
        previous.close();

        backend.startExport();
        backend.cancelExport();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exportInProgress(), 30'000);
        QCOMPARE(backend.exportMessage(), QString("Export canceled."));
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(previous.readAll(), existing);
        previous.close();

        backend.startExport();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.exportInProgress(), 30'000);
        QVERIFY2(!backend.exportError(), qPrintable(backend.exportMessage()));
        const auto probe = QJsonDocument::fromJson(run(ffprobe, {"-v", "error", "-show_streams",
            "-of", "json", picker.destination})).object();
        const auto streams = probe.value("streams").toArray();
        QCOMPARE(streams.size(), 2);
        QCOMPARE(streams.at(0).toObject().value("nb_frames").toString(), QString("1"));
        QCOMPARE(streams.at(1).toObject().value("duration").toString().toDouble(), 0.0005);
    }

};

QTEST_MAIN(PresenterExportTests)
#include "presenter_export_tests.moc"

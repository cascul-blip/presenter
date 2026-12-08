#pragma once

#include <QCoreApplication>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QtTest>

#include "filepicker.h"
#include "mediaprocessrunner.h"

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

    void probeVideo(const QString &, const QString &thumbnailPath, QObject *, ProbeCompletion completion) override {
        videoThumbnailPaths.append(thumbnailPath);
        videoProbes.append(std::move(completion));
    }

    void completeProbe(qint64 durationUs) {
        auto complete = probes.takeFirst();
        complete({durationUs, {}});
    }

    void completeVideoProbe(qint64 durationUs) {
        auto complete = videoProbes.takeFirst();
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
    QList<ProbeCompletion> videoProbes;
    QStringList videoThumbnailPaths;
    ExportRequest exportRequest;
    ExportProgress exportProgress;
    ExportCompletion exportCompletion;
    bool exportCancelled = false;
};

inline QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

inline bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

// Two seconds of PCM with the whole fixture generated locally.
inline bool writeTestTrack(const QString &path) {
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
inline int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// A hyprctl that answers with response.json beside it and counts its calls.
inline QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}
#endif

inline QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
inline QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

inline void typeText(QQuickWindow *window, const QString &text) {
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

inline bool waitForFrame(QQuickWindow *window) {
    // A delegate exists before Qt Quick positions its children.
    QSignalSpy frames(window, &QQuickWindow::frameSwapped);
    window->update();
    return !frames.isEmpty() || frames.wait();
}

inline void clickItem(QQuickWindow *window, QQuickItem *root, const QString &name,
                      Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QVERIFY(waitForFrame(window));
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

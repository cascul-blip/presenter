// Adapted from Omacut's portal file picker (https://github.com/omacom/omacut).
// Copyright (c) 2026 David Heinemeier Hansson. MIT license in licenses/omacut.txt.
#pragma once

#include <QObject>
#include <QVariantMap>

#include "filepicker.h"

class QDBusMessage;
class QDBusPendingCallWatcher;

class PortalFilePicker : public QObject, public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);
    ~PortalFilePicker() override;

    void pick(const Request &request, Completion completion) override;

private slots:
    void handleResponse(uint response, const QVariantMap &results, const QDBusMessage &message);

private:
    bool connectToRequestPath(const QString &path);
    void clearPending();
    void closePendingRequest();
    void complete(Result result);

    QString m_pendingPath;
    Completion m_completion;
    QDBusPendingCallWatcher *m_pendingWatcher = nullptr;
};

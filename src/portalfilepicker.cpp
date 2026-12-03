// Adapted from Omacut’s portal file picker (https://github.com/omacom/omacut).
// Copyright (c) 2026 David Heinemeier Hansson. MIT license in licenses/omacut.txt.
#include "portalfilepicker.h"

#include <QDBusConnection>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusMetaType>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QRandomGenerator>

namespace {
struct PortalFilterRule {
    uint type;
    QString pattern;
};

using PortalFilterRules = QList<PortalFilterRule>;

struct PortalFileFilter {
    QString name;
    PortalFilterRules rules;
};

using PortalFileFilters = QList<PortalFileFilter>;

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFilterRule &rule) {
    argument.beginStructure();
    argument << rule.type << rule.pattern;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFilterRule &rule) {
    argument.beginStructure();
    argument >> rule.type >> rule.pattern;
    argument.endStructure();
    return argument;
}

QDBusArgument &operator<<(QDBusArgument &argument, const PortalFileFilter &filter) {
    argument.beginStructure();
    argument << filter.name << filter.rules;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, PortalFileFilter &filter) {
    argument.beginStructure();
    argument >> filter.name >> filter.rules;
    argument.endStructure();
    return argument;
}

constexpr auto service = "org.freedesktop.portal.Desktop";
constexpr auto desktopPath = "/org/freedesktop/portal/desktop";
constexpr auto chooserInterface = "org.freedesktop.portal.FileChooser";
constexpr auto requestInterface = "org.freedesktop.portal.Request";

QByteArray portalPathBytes(const QString &path) {
    QByteArray bytes = path.toUtf8();
    bytes.append('\0');
    return bytes;
}
}

PortalFilePicker::PortalFilePicker(QObject *parent) : QObject(parent) {
    qDBusRegisterMetaType<PortalFilterRule>();
    qDBusRegisterMetaType<PortalFilterRules>();
    qDBusRegisterMetaType<PortalFileFilter>();
    qDBusRegisterMetaType<PortalFileFilters>();
}

PortalFilePicker::~PortalFilePicker() {
    closePendingRequest();
    clearPending();
}

void PortalFilePicker::pick(const Request &request, Completion completion) {
    // Replacing a stuck picker lets the user retry after a portal restart.
    if (m_completion) {
        closePendingRequest();
        complete({});
    }
    m_completion = std::move(completion);

    const auto bus = QDBusConnection::sessionBus();
    if (!bus.isConnected()) {
        complete({{}, tr("The XDG desktop portal file chooser is not available.")});
        return;
    }

    const bool save = request.mode == Mode::SaveFile;
    const QString token = QStringLiteral("presenter_%1").arg(QRandomGenerator::global()->generate64());
    QVariantMap options{{"modal", true}, {"handle_token", token}};
    if (!request.initialFolder.isEmpty())
        options.insert("current_folder", portalPathBytes(request.initialFolder));
    if (save) {
        if (!request.suggestedName.isEmpty())
            options.insert("current_name", request.suggestedName);
    } else {
        options.insert("directory", request.mode == Mode::Folder);
        options.insert("multiple", request.multiple);
    }
    PortalFileFilters filters;
    for (const Filter &filter : request.filters) {
        PortalFilterRules rules;
        for (const QString &pattern : filter.patterns)
            rules.append({0, pattern});
        filters.append({filter.label, rules});
    }
    if (!filters.isEmpty())
        options.insert("filters", QVariant::fromValue(filters));

    // Subscribe before calling the chooser so a fast response cannot slip past.
    QString sender = bus.baseService().mid(1);
    sender.replace('.', '_');
    const QString predictedPath =
        QStringLiteral("/org/freedesktop/portal/desktop/request/%1/%2").arg(sender, token);
    if (!connectToRequestPath(predictedPath)) {
        complete({{}, tr("Could not listen for the portal file picker response.")});
        return;
    }

    // Construct the message directly so portal introspection cannot block the GUI thread.
    QDBusMessage message = QDBusMessage::createMethodCall(service, desktopPath, chooserInterface,
                                                         save ? "SaveFile" : "OpenFile");
    message << QString() << request.title << options;
    auto *watcher = new QDBusPendingCallWatcher(bus.asyncCall(message), this);
    m_pendingWatcher = watcher;
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this, watcher] {
        if (m_pendingWatcher != watcher)
            return;
        const QDBusPendingReply<QDBusObjectPath> reply = *watcher;
        watcher->deleteLater();
        m_pendingWatcher = nullptr;
        if (reply.isError()) {
            complete({{}, tr("The portal file picker failed: %1").arg(reply.error().message())});
            return;
        }

        // Older portals may return a path different from the one implied by the token.
        const QString actualPath = reply.value().path();
        if (actualPath != m_pendingPath) {
            clearPending();
            if (!connectToRequestPath(actualPath))
                complete({{}, tr("Could not listen for the portal file picker response.")});
        }
    });
}

bool PortalFilePicker::connectToRequestPath(const QString &path) {
    m_pendingPath = path;
    return QDBusConnection::sessionBus().connect(
        service, path, requestInterface, "Response", this,
        SLOT(handleResponse(uint,QVariantMap,QDBusMessage)));
}

void PortalFilePicker::handleResponse(uint response, const QVariantMap &results, const QDBusMessage &message) {
    if (!m_completion || message.path() != m_pendingPath)
        return;
    Result result;
    if (response == 0) {
        for (const QString &uri : results.value("uris").toStringList())
            result.urls.append(QUrl(uri));
    } else if (response != 1) {
        result.error = tr("The portal file picker could not complete the request.");
    }
    complete(std::move(result));
}

void PortalFilePicker::clearPending() {
    if (m_pendingWatcher) {
        m_pendingWatcher->deleteLater();
        m_pendingWatcher = nullptr;
    }
    if (!m_pendingPath.isEmpty()) {
        QDBusConnection::sessionBus().disconnect(
            service, m_pendingPath, requestInterface, "Response", this,
            SLOT(handleResponse(uint,QVariantMap,QDBusMessage)));
        m_pendingPath.clear();
    }
}

void PortalFilePicker::closePendingRequest() {
    if (!m_pendingPath.isEmpty())
        QDBusConnection::sessionBus().send(
            QDBusMessage::createMethodCall(service, m_pendingPath, requestInterface, "Close"));
}

void PortalFilePicker::complete(Result result) {
    clearPending();
    Completion completion = std::move(m_completion);
    completion(std::move(result));
}

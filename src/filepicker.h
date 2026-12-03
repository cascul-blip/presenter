#pragma once

#include <QList>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <functional>

class FilePicker {
public:
    enum class Mode { Folder, OpenFiles, SaveFile };

    struct Filter {
        QString label;
        QStringList patterns;
    };

    struct Request {
        Mode mode = Mode::Folder;
        QString title;
        QString initialFolder;
        QString suggestedName;
        QList<Filter> filters;
        bool multiple = false;
    };

    struct Result {
        QList<QUrl> urls;
        QString error;
    };

    using Completion = std::function<void(Result)>;

    virtual ~FilePicker() = default;
    virtual void pick(const Request &request, Completion completion) = 0;
};

#include "nativefilepicker.h"

#include <QDir>
#include <QFileDialog>

void NativeFilePicker::pick(const Request &request, Completion completion) {
    const QString initialPath = request.suggestedName.isEmpty()
        ? request.initialFolder : QDir(request.initialFolder).filePath(request.suggestedName);

    QStringList filters;
    for (const Filter &filter : request.filters)
        filters.append(QStringLiteral("%1 (%2)").arg(filter.label, filter.patterns.join(' ')));
    const QString filter = filters.join(";;");

    QStringList paths;
    if (request.mode == Mode::Folder)
        paths.append(QFileDialog::getExistingDirectory(nullptr, request.title, initialPath));
    else if (request.mode == Mode::SaveFile)
        paths.append(QFileDialog::getSaveFileName(nullptr, request.title, initialPath, filter));
    else if (request.multiple)
        paths = QFileDialog::getOpenFileNames(nullptr, request.title, initialPath, filter);
    else
        paths.append(QFileDialog::getOpenFileName(nullptr, request.title, initialPath, filter));

    Result result;
    for (const QString &path : paths) {
        if (!path.isEmpty())
            result.urls.append(QUrl::fromLocalFile(path));
    }
    completion(std::move(result));
}

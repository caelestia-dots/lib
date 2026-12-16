#include "caelestia/dots/backup.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qprocess.h>

#include <filesystem>
#include <stdexcept>
#include <system_error>

#include "util.hpp"

using Qt::StringLiterals::operator""_s;

namespace caelestia::dots {

namespace {

QString archive(const QStringList& members, const QString& to) {
    QProcess tar;
    const QStringList args = {
        u"--zstd"_s,
        u"--warning=no-file-ignored"_s,
        u"-C"_s,
        u"/"_s,
        u"--null"_s,
        u"-T"_s,
        u"-"_s,
        u"-cf"_s,
        to,
    };
    tar.start(u"tar"_s, args);
    tar.write(members.join(QChar::Null).toUtf8());
    tar.closeWriteChannel();
    // tar exits 1 when a file changed while it was being read
    if (tar.waitForFinished(-1) && tar.exitStatus() == QProcess::NormalExit && tar.exitCode() <= 1)
        return {};
    const auto output = QString::fromUtf8(tar.readAllStandardError()).trimmed();
    return output.isEmpty() ? tar.errorString() : output;
}

} // namespace

void backupFiles(const QStringList& files, const QString& archivePath) {
    QStringList members;
    for (const auto& file : files) {
        const QFileInfo info(file);
        if (info.exists() || info.isSymLink())
            members << QDir::cleanPath(info.absoluteFilePath()).mid(1);
    }
    if (members.isEmpty())
        return;

    const auto staging = archivePath + u".tmp"_s;
    if (!removePath(staging))
        fail<std::runtime_error>(u"cannot remove %1"_s.arg(staging));

    const auto error = archive(members, staging);
    if (!error.isEmpty()) {
        std::ignore = removePath(staging);
        fail<std::runtime_error>(u"cannot back up to %1: %2"_s.arg(archivePath, error));
    }

    std::error_code renameError;
    std::filesystem::rename(
        QFileInfo(staging).filesystemFilePath(), QFileInfo(archivePath).filesystemFilePath(), renameError);
    if (renameError)
        fail<std::runtime_error>(u"cannot replace %1; new backup left at %2"_s.arg(archivePath, staging));
}

} // namespace caelestia::dots

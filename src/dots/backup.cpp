#include "caelestia/dots/backup.hpp"

#include <qfileinfo.h>
#include <qprocess.h>

#include <stdexcept>

#include "util.hpp"

using Qt::StringLiterals::operator""_s;

namespace caelestia::dots {

namespace {

QString archive(const QString& dir, const QString& to) {
    const QFileInfo info(dir);
    QProcess tar;
    tar.setStandardInputFile(QProcess::nullDevice());
    const QStringList args = {
        u"--zstd"_s,
        u"--warning=no-file-ignored"_s,
        u"-C"_s,
        info.absolutePath(),
        u"-cf"_s,
        to,
        u"--"_s,
        info.fileName(),
    };
    tar.start(u"tar"_s, args);
    // tar exits 1 when a file changed while it was being read
    if (!tar.waitForFinished(-1) || tar.exitStatus() != QProcess::NormalExit || tar.exitCode() > 1)
        return QString::fromUtf8(tar.readAllStandardError()).trimmed();
    return {};
}

} // namespace

QString configBackupPath(const QString& dir) {
    return dir + u".bak.tar.zst"_s;
}

void backupConfigDir(const QString& dir) {
    const auto backup = configBackupPath(dir);
    const auto staging = backup + u".tmp"_s;
    if (!removePath(staging))
        fail<std::runtime_error>(u"cannot remove %1"_s.arg(staging));

    const auto error = archive(dir, staging);
    if (!error.isEmpty()) {
        std::ignore = removePath(staging);
        fail<std::runtime_error>(u"cannot back up %1: %2"_s.arg(dir, error));
    }

    if (!removePath(backup) || !QFile::rename(staging, backup))
        fail<std::runtime_error>(u"cannot replace %1; new backup left at %2"_s.arg(backup, staging));
}

} // namespace caelestia::dots

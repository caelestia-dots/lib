#include "caelestia/dots/backup.hpp"

#include <stdexcept>

#include "util.hpp"

using Qt::StringLiterals::operator""_s;

namespace caelestia::dots {

QString configBackupDir(const QString& dir) {
    return dir + u".bak"_s;
}

void backupConfigDir(const QString& dir) {
    const auto backup = configBackupDir(dir);
    const auto staging = backup + u".tmp"_s;
    if (!removePath(staging))
        fail<std::runtime_error>(u"cannot remove %1"_s.arg(staging));

    const auto error = copyArchive(dir, staging);
    if (!error.isEmpty()) {
        std::ignore = removePath(staging);
        fail<std::runtime_error>(u"cannot back up %1: %2"_s.arg(dir, error));
    }

    if (!removePath(backup) || !QFile::rename(staging, backup))
        fail<std::runtime_error>(u"cannot replace %1; new backup left at %2"_s.arg(backup, staging));
}

} // namespace caelestia::dots

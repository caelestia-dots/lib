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
    removePath(backup);

    const auto error = copyArchive(dir, backup);
    if (!error.isEmpty())
        fail<std::runtime_error>(u"cannot back up %1: %2"_s.arg(dir, error));
}

} // namespace caelestia::dots

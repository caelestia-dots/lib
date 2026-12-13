#pragma once

#include <qstandardpaths.h>
#include <qstring.h>

namespace caelestia::dots {

[[nodiscard]] QString configBackupPath(const QString& dir);
void backupConfigDir(const QString& dir = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation));

} // namespace caelestia::dots

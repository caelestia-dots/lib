#pragma once

#include <qstring.h>
#include <qstringlist.h>

namespace caelestia::dots {

// Archives the files that exist; paths are stored relative to /
void backupFiles(const QStringList& files, const QString& archive);

} // namespace caelestia::dots

#pragma once

#include <qstring.h>
#include <qstringlist.h>

class QProcess;

namespace caelestia::utils {

void isolateProcess(QProcess& proc);

bool execDetached(const QString& program, const QStringList& arguments, qint64* pid = nullptr);

} // namespace caelestia::utils

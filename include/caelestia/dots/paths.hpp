#pragma once

#include <qprocess.h>
#include <qstring.h>
#include <qstringlist.h>

namespace caelestia::dots {

[[nodiscard]] QString expandPath(
    const QString& text, const QProcessEnvironment& env = QProcessEnvironment::systemEnvironment());
[[nodiscard]] QStringList expandDests(
    const QString& dest, const QProcessEnvironment& env = QProcessEnvironment::systemEnvironment());

} // namespace caelestia::dots

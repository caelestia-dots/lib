#pragma once

#include <qstring.h>
#include <qstringlist.h>

#include <memory>

#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

[[nodiscard]] std::unique_ptr<packages::Transaction> hookTransaction(
    const QStringList& commands, const QString& dotsDir, packages::Mode mode);

} // namespace caelestia::dots

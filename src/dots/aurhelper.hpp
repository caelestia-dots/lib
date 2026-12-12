#pragma once

#include <qstring.h>

#include <memory>

#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

[[nodiscard]] std::unique_ptr<packages::Transaction> buildAurHelper(
    const QString& name, packages::Mode mode, const QString& aurUrlBase = QStringLiteral("https://aur.archlinux.org/"));

} // namespace caelestia::dots

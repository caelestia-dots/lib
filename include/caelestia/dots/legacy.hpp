#pragma once

#include <qbytearray.h>
#include <qstring.h>

#include <optional>

#include "caelestia/config/config.hpp"
#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/state.hpp"

namespace caelestia::dots::legacy {

struct Install {
    QByteArray state;
    SourceSpec source;
};

[[nodiscard]] std::optional<Install> detectState(const QString& statePath = dots::statePath(),
    const QString& cliJsonPath = caelestia::config::Config::configDir() + QStringLiteral("/cli.json"),
    const QString& configPath = dots::configPath());
[[nodiscard]] Config migrateConfig(const Install& install, const Manifest& manifest);
[[nodiscard]] State migrateState(const Install& install);

} // namespace caelestia::dots::legacy

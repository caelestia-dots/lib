#pragma once

#include <qbytearray.h>
#include <qdir.h>
#include <qstandardpaths.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qstringview.h>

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
    const QString& cliJsonPath = config::Config::configDir() + QStringLiteral("/cli.json"),
    const QString& configPath = dots::configPath());
[[nodiscard]] Config migrateConfig(const Install& install, const Manifest& manifest);
[[nodiscard]] State migrateState(const Install& install);

constexpr QStringView k_metaPackage = u"caelestia-meta";
constexpr QStringView k_legacyUrl = u"https://github.com/caelestia-dots/caelestia.git";

struct Dirs {
    QString home = QDir::homePath();
    QString config = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
    QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
};

[[nodiscard]] QString detect(const Dirs& dirs = {});
[[nodiscard]] QStringList symlinks(const QString& legacyDir, const Dirs& dirs = {});
[[nodiscard]] QStringList dereference(const QStringList& links);
[[nodiscard]] QStringList toDelete(const QString& legacyDir, const Dirs& dirs = {});

} // namespace caelestia::dots::legacy

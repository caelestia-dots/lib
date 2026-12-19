#pragma once

#include <qhash.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>

#include <optional>

#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

[[nodiscard]] std::optional<Manifest> manifestAt(const Source& source, const QString& rev);

struct PackagePlan {
    QStringList aurHelpersToInstall;
    QStringList packagesToInstall;
    QStringList packagesToRemove;
    QHash<QString, QList<RemovedPackage>> removedPackages;
    bool supported = false;
    QStringList warnings;
};

[[nodiscard]] PackagePlan planPackages(const Manifest& manifest, const QStringList& enabled, const State& state,
    const QString& cloneDir, const packages::Backend* backend);

struct FilePlan {
    QList<FileChange> place;
    QList<FileChange> conflicts;
    QList<FileChange> deletedChanged;
    QList<FileChange> remap;
    QStringList deletes;
    QStringList stale;
    QStringList untracked;
    QStringList warnings;
};

[[nodiscard]] FilePlan planFiles(Source& source, const QString& base, const QString& tip, const QList<Entry>& entries,
    const QHash<QString, QString>& deployed);

} // namespace caelestia::dots

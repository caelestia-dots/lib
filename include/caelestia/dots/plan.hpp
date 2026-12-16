#pragma once

#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

struct FileChange {
    QString repoPath;
    QString dest;
};

struct Plan {
    QString revision;
    QStringList enabled;
    QStringList aurHelpersToInstall;
    QStringList packagesToInstall;
    QStringList packagesToRemove;
    QList<FileChange> place;
    QList<FileChange> conflicts;
    QList<FileChange> deletedChanged;
    QStringList deletes;
    QStringList stale;
    QStringList untracked;
    QList<FileChange> remap;
    Hooks hooks;
    QStringList newlyEnabled;
    QStringList dropped;
    Transitions transitions;
    bool packagesSupported = false;
    QStringList warnings;

    [[nodiscard]] bool isEmpty() const;
};

[[nodiscard]] Plan plan(const Manifest& manifest, const Config& config, const State& state, Source& source,
    const QString& revision, const packages::Backend* backend);

} // namespace caelestia::dots

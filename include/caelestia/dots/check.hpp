#pragma once

#include <qfuture.h>
#include <qstring.h>
#include <qstringlist.h>

#include <memory>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/generator.hpp"
#include "caelestia/dots/plan.hpp"
#include "caelestia/dots/source.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

namespace caelestia::dots {

struct CheckResult {
    QString appliedRev;
    QString tipRev;
    QStringList subjects;
    Plan plan;
    Generator::Reconcile reconcile;
    std::shared_ptr<Source> source;
    State state;
};

[[nodiscard]] QFuture<CheckResult> checkForUpdates(const Config& config, const packages::Backend* backend,
    const QString& cloneDir = dots::cloneDir(), const QString& statePath = dots::statePath());

} // namespace caelestia::dots

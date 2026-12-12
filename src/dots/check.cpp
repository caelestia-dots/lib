#include "caelestia/dots/check.hpp"

#include <qfuture.h>

#include <memory>
#include <optional>

#include "caelestia/dots/manifest.hpp"
#include "lock.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

std::optional<Manifest> manifestAt(const Source& source, const QString& rev) {
    try {
        return parseManifest(source.textAt(rev, k_manifestFile.toString()));
    } catch (const SourceError&) {
        return std::nullopt;
    } catch (const ManifestError&) {
        return std::nullopt;
    }
}

CheckResult check(
    const Config& config, const packages::Backend* backend, const QString& cloneDir, const QString& statePath) {
    const auto lock = acquireCloneLock(cloneDir);
    if (!lock)
        fail<SourceError>(k_lockHeldMessage);

    CheckResult result;
    result.source = std::make_shared<Source>(config.source, cloneDir);
    auto& source = *result.source;

    source.ensure();
    result.tipRev = source.tip();
    source.checkout(result.tipRev);
    result.state = loadState(statePath);
    result.appliedRev = result.state.appliedRev;

    const auto manifest = parseManifest(source.textAt(result.tipRev, k_manifestFile.toString()));

    if (!result.appliedRev.isEmpty() && source.hasRev(result.appliedRev)) {
        result.subjects = source.subjectsBetween(result.appliedRev, result.tipRev);
        if (const auto old = manifestAt(source, result.appliedRev))
            result.reconcile = Generator(manifest).reconcile(*old, config);
    }

    result.plan = plan(manifest, config, result.state, source, result.tipRev, backend);
    return result;
}

} // namespace

QFuture<CheckResult> checkForUpdates(
    const Config& config, const packages::Backend* backend, const QString& cloneDir, const QString& statePath) {
    return QtFuture::makeReadyVoidFuture().then(QtFuture::Launch::Async, [config, backend, cloneDir, statePath] {
        return check(config, backend, cloneDir, statePath);
    });
}

} // namespace caelestia::dots

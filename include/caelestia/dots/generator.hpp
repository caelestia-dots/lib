#pragma once

#include <qhash.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"

namespace caelestia::dots {

struct Overrides {
    QStringList enable;
    QStringList disable;
};

class Generator {
public:
    explicit Generator(const Manifest& manifest);
    Generator(Manifest&&) = delete;

    struct Reconcile {
        QList<Group> newGroups;
        QHash<QString, QStringList> newMembers;
        QStringList removedGroups;
        QHash<QString, QStringList> removedMembers;
    };

    [[nodiscard]] Config defaults() const;
    [[nodiscard]] Config fromOverrides(const Overrides& overrides) const;
    [[nodiscard]] Validation validate(const Config& config) const;
    [[nodiscard]] QList<Group> openGroups(const Config& config) const;
    [[nodiscard]] Reconcile reconcile(const Manifest& old, const Config& config) const;
    [[nodiscard]] Config resolve(const Reconcile& reconcile, const Config& config) const;

private:
    const Manifest& m_manifest;
};

} // namespace caelestia::dots

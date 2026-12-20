#include "caelestia/dots/generator.hpp"

#include <qset.h>

#include <algorithm>
#include <utility>

#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

bool conflictsWithEnabled(const Manifest& manifest, const Component& candidate, const Config& config) {
    return std::ranges::any_of(manifest.enabled(config), [&](const QString& name) {
        return candidate.conflicts.contains(name) || manifest.component(name)->conflicts.contains(candidate.name);
    });
}

} // namespace

Generator::Generator(const Manifest& manifest)
    : m_manifest(manifest) {}

Config Generator::defaults() const {
    Config config;
    for (const auto& group : m_manifest.groups)
        config.groups.insert(group.name, group.defaults);
    return config;
}

Config Generator::fromOverrides(const Overrides& overrides) const {
    for (const auto& name : overrides.enable) {
        if (m_manifest.groupOf(name) == nullptr)
            fail<ConfigError>(u"Unknown component %1"_s.arg(name));
        if (overrides.disable.contains(name))
            fail<ConfigError>(u"Component %1 is both enabled and disabled"_s.arg(name));
    }
    for (const auto& name : overrides.disable) {
        if (m_manifest.groupOf(name) == nullptr)
            fail<ConfigError>(u"Unknown component %1"_s.arg(name));
    }

    auto config = defaults();
    for (const auto& name : overrides.enable)
        config.groups[m_manifest.groupOf(name)->name] << name;
    for (const auto& name : overrides.disable)
        config.groups[m_manifest.groupOf(name)->name].remove(name);
    return config;
}

Validation Generator::validate(const Config& config) const {
    return caelestia::dots::validate(m_manifest, config);
}

QList<Group> Generator::openGroups(const Config& config) const {
    QList<Group> open;
    for (const auto& group : m_manifest.groups) {
        if (!config.groups.contains(group.name))
            open << group;
    }
    return open;
}

Generator::Reconcile Generator::reconcile(const Manifest& old, const Config& config) const {
    Reconcile out;
    for (const auto& group : m_manifest.groups) {
        const auto* oldGroup = old.group(group.name);
        if (oldGroup == nullptr) {
            if (!config.groups.contains(group.name))
                out.newGroups << group;
            continue;
        }

        QStringList added;
        for (const auto& member : group.members) {
            if (std::ranges::find(oldGroup->members, member.name, &Component::name) == oldGroup->members.end())
                added << member.name;
        }

        if (!added.isEmpty())
            out.newMembers.insert(group.name, added);
    }

    for (auto it = config.groups.cbegin(); it != config.groups.cend(); ++it) {
        const auto* group = m_manifest.group(it.key());
        if (group == nullptr) {
            out.removedGroups << it.key();
            continue;
        }

        QStringList removed;
        for (const auto& pick : std::as_const(it.value())) {
            if (std::ranges::find(group->members, pick, &Component::name) == group->members.end())
                removed << pick;
        }

        if (removed.isEmpty())
            continue;

        removed.sort();
        out.removedMembers.insert(it.key(), removed);
    }
    out.removedGroups.sort();
    return out;
}

Config Generator::resolve(const Reconcile& reconcile, const Config& config) const {
    auto out = config;
    for (const auto& group : reconcile.newGroups)
        out.groups.insert(group.name, group.defaults);

    for (const auto& name : reconcile.removedGroups)
        out.groups.remove(name);

    for (auto it = reconcile.removedMembers.cbegin(); it != reconcile.removedMembers.cend(); ++it) {
        const auto picks = out.groups.find(it.key());
        if (picks == out.groups.end())
            continue;
        for (const auto& member : it.value())
            picks->remove(member);
    }
    for (auto it = reconcile.newMembers.cbegin(); it != reconcile.newMembers.cend(); ++it) {
        const auto* group = m_manifest.group(it.key());
        const auto picks = out.groups.find(it.key());
        if (group == nullptr || picks == out.groups.end())
            continue;

        for (const auto& member : group->members) {
            if (group->max > 0 && picks->size() >= group->max)
                break;
            if (it.value().contains(member.name) && group->defaults.contains(member.name) &&
                !conflictsWithEnabled(m_manifest, member, out))
                picks->insert(member.name);
        }
    }

    return out;
}

} // namespace caelestia::dots

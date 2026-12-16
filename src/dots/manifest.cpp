#include "caelestia/dots/manifest.hpp"

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>

#include <toml++/toml.hpp>

#include <algorithm>
#include <initializer_list>
#include <string_view>
#include <utility>

#include "caelestia/dots/config.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

constexpr std::initializer_list<std::string_view> k_hookKeys = {
    "pre_install",
    "post_install",
    "pre_update",
    "post_update",
    "pre_packages",
    "post_packages",
    "pre_files",
    "post_files",
};

constexpr std::initializer_list<std::string_view> k_transitionKeys = {
    "pre_enable",
    "post_enable",
    "pre_disable",
    "post_disable",
};

QString toQString(std::string_view str) {
    return QString::fromUtf8(str.data(), static_cast<qsizetype>(str.size()));
}

void checkKeys(const toml::table& table, std::initializer_list<std::string_view> allowed, const QString& where,
    std::initializer_list<std::string_view> extra = {}) {
    for (const auto& [key, value] : table) {
        if (std::ranges::find(allowed, key.str()) == allowed.end() &&
            std::ranges::find(extra, key.str()) == extra.end())
            fail<ManifestError>(u"Unknown key '%1' in %2"_s.arg(toQString(key.str()), where));
    }
}

const toml::table& requireTable(const toml::node& node, const QString& where) {
    const auto* table = node.as_table();
    if (table == nullptr)
        fail<ManifestError>(u"'%1' must be a table"_s.arg(where));
    return *table;
}

QString readString(const toml::node& node, const QString& key) {
    const auto* value = node.as_string();
    if (value == nullptr)
        fail<ManifestError>(u"'%1' must be a string"_s.arg(key));
    return toQString(value->get());
}

QStringList readStrings(const toml::node& node, const QString& key) {
    const auto* array = node.as_array();
    if (array == nullptr)
        fail<ManifestError>(u"'%1' must be an array of strings"_s.arg(key));

    QStringList out;
    for (const auto& item : *array)
        out << readString(item, key);
    return out;
}

int readInt(const toml::node& node, const QString& key) {
    const auto* value = node.as_integer();
    if (value == nullptr)
        fail<ManifestError>(u"'%1' must be an integer"_s.arg(key));
    return static_cast<int>(value->get());
}

QStringList Hooks::* hookMember(std::string_view key) {
    if (key == "pre_install")
        return &Hooks::preInstall;
    if (key == "post_install")
        return &Hooks::postInstall;
    if (key == "pre_update")
        return &Hooks::preUpdate;
    if (key == "post_update")
        return &Hooks::postUpdate;
    if (key == "pre_packages")
        return &Hooks::prePackages;
    if (key == "post_packages")
        return &Hooks::postPackages;
    if (key == "pre_files")
        return &Hooks::preFiles;
    return &Hooks::postFiles;
}

QStringList Transitions::* transitionMember(std::string_view key) {
    if (key == "pre_enable")
        return &Transitions::preEnable;
    if (key == "post_enable")
        return &Transitions::postEnable;
    if (key == "pre_disable")
        return &Transitions::preDisable;
    if (key == "post_disable")
        return &Transitions::postDisable;
    return nullptr;
}

Hooks parseHooks(const toml::node& node, const QString& where, Transitions* transitions = nullptr) {
    const auto& table = requireTable(node, where);
    checkKeys(table, k_hookKeys, where,
        transitions != nullptr ? k_transitionKeys : std::initializer_list<std::string_view>{});

    Hooks hooks;
    for (const auto& [key, value] : table) {
        auto list = readStrings(value, where + u"."_s + toQString(key.str()));
        if (const auto member = transitions != nullptr ? transitionMember(key.str()) : nullptr)
            transitions->*member = std::move(list);
        else
            hooks.*hookMember(key.str()) = std::move(list);
    }
    return hooks;
}

Entry parseEntry(const toml::node& node, const QString& where) {
    const auto& table = requireTable(node, where);
    checkKeys(table, { "src", "dest" }, where);

    const auto* src = table.get("src");
    const auto* dest = table.get("dest");

    if (src == nullptr)
        fail<ManifestError>(u"Missing 'src' in %1"_s.arg(where));
    if (dest == nullptr)
        fail<ManifestError>(u"Missing 'dest' in %1"_s.arg(where));

    return {
        .src = readString(*src, where + u".src"_s),
        .dest = readString(*dest, where + u".dest"_s),
    };
}

Component parseComponent(const toml::node& node, const QString& where) {
    const auto& table = requireTable(node, where);
    checkKeys(table, { "name", "packages", "exec", "conflicts", "hooks", "entries" }, where);
    const auto* name = table.get("name");
    if (name == nullptr)
        fail<ManifestError>(u"Missing 'name' in %1"_s.arg(where));

    Component comp;
    comp.name = readString(*name, where + u".name"_s);
    if (const auto* child = table.get("packages"))
        comp.packages = readStrings(*child, comp.name + u".packages"_s);
    if (const auto* child = table.get("exec")) {
        comp.exec = readStrings(*child, comp.name + u".exec"_s);
        if (comp.exec.isEmpty())
            fail<ManifestError>(u"'%1.exec' must not be empty"_s.arg(comp.name));
    }
    if (const auto* child = table.get("conflicts"))
        comp.conflicts = readStrings(*child, comp.name + u".conflicts"_s);
    if (const auto* child = table.get("hooks"))
        comp.hooks = parseHooks(*child, comp.name + u".hooks"_s, &comp.transitions);
    if (const auto* child = table.get("entries")) {
        const auto* array = child->as_array();
        if (array == nullptr)
            fail<ManifestError>(u"'%1.entries' must be an array of tables"_s.arg(comp.name));

        for (const auto& item : *array)
            comp.entries << parseEntry(item, comp.name + u".entries"_s);
    }

    return comp;
}

Group parseGroup(const toml::node& node, const QString& where) {
    const auto& table = requireTable(node, where);
    checkKeys(table, { "name", "label", "app", "default", "min", "max", "members" }, where);
    const auto* name = table.get("name");
    if (name == nullptr)
        fail<ManifestError>(u"Missing 'name' in %1"_s.arg(where));

    Group group;
    group.name = readString(*name, where + u".name"_s);
    if (const auto* child = table.get("label"))
        group.label = readString(*child, group.name + u".label"_s);
    if (const auto* child = table.get("app")) {
        group.app = readString(*child, group.name + u".app"_s);
        if (group.app.isEmpty())
            fail<ManifestError>(u"'%1.app' must not be empty"_s.arg(group.name));
    }
    if (const auto* child = table.get("default")) {
        const auto defaults = readStrings(*child, group.name + u".default"_s);
        group.defaults = { defaults.cbegin(), defaults.cend() };
    }
    if (const auto* child = table.get("min"))
        group.min = readInt(*child, group.name + u".min"_s);
    if (const auto* child = table.get("max"))
        group.max = readInt(*child, group.name + u".max"_s);
    if (const auto* child = table.get("members")) {
        const auto* array = child->as_array();
        if (array == nullptr)
            fail<ManifestError>(u"'%1.members' must be an array of tables"_s.arg(group.name));
        for (const auto& item : *array)
            group.members << parseComponent(item, group.name + u".members"_s);
    }

    if (group.min < 0)
        fail<ManifestError>(u"Group '%1' has negative min"_s.arg(group.name));
    if (group.max < 0)
        fail<ManifestError>(u"Group '%1' has negative max"_s.arg(group.name));
    for (const auto& pick : std::as_const(group.defaults)) {
        if (std::ranges::find(group.members, pick, &Component::name) == group.members.end())
            fail<ManifestError>(u"Group '%1' default '%2' is not a member"_s.arg(group.name, pick));
    }
    if (group.max > 0 && group.max < group.min)
        fail<ManifestError>(u"Group '%1' has max below min"_s.arg(group.name));
    if (group.name == k_aurHelperGroup && group.min < 1)
        fail<ManifestError>(u"Group '%1' requires min >= 1"_s.arg(group.name));

    return group;
}

template <typename T, typename Parse> QList<T> parseTables(const toml::table& root, std::string_view key, Parse parse) {
    const auto* node = root.get(key);
    if (node == nullptr)
        return {};

    const auto* array = node->as_array();
    if (array == nullptr)
        fail<ManifestError>(u"'%1' must be an array of tables"_s.arg(toQString(key)));

    QList<T> out;
    for (const auto& item : *array)
        out << parse(item, toQString(key));
    return out;
}

void validate(const Manifest& manifest) {
    QSet<QString> groupNames;
    QSet<QString> memberNames;
    QSet<QString> apps;
    for (const auto& group : manifest.groups) {
        if (groupNames.contains(group.name))
            fail<ManifestError>(u"Duplicate group '%1'"_s.arg(group.name));

        groupNames << group.name;

        if (!group.app.isEmpty()) {
            if (apps.contains(group.app))
                fail<ManifestError>(u"Duplicate app '%1'"_s.arg(group.app));

            apps << group.app;
        }

        for (const auto& member : group.members) {
            if (memberNames.contains(member.name))
                fail<ManifestError>(u"Duplicate member '%1'"_s.arg(member.name));

            memberNames << member.name;
        }
    }
}

void appendUnique(QStringList& list, const QStringList& more) {
    for (const auto& item : more) {
        if (!list.contains(item))
            list << item;
    }
}

QList<const Component*> pickedWithExec(const Group& group, const Config& config) {
    const auto it = config.groups.constFind(group.name);
    const auto& picks = it == config.groups.cend() ? group.defaults : *it;
    QList<const Component*> out;
    for (const auto& member : group.members) {
        if (picks.contains(member.name) && !member.exec.isEmpty())
            out << &member;
    }
    return out;
}

bool isAurHelper(const Manifest& manifest, const QString& comp) {
    const auto* group = manifest.groupOf(comp);
    return group != nullptr && group->name == k_aurHelperGroup;
}

} // namespace

Hooks& Hooks::operator+=(const Hooks& other) {
    preInstall += other.preInstall;
    postInstall += other.postInstall;
    preUpdate += other.preUpdate;
    postUpdate += other.postUpdate;
    prePackages += other.prePackages;
    postPackages += other.postPackages;
    preFiles += other.preFiles;
    postFiles += other.postFiles;
    return *this;
}

Transitions& Transitions::operator+=(const Transitions& other) {
    preEnable += other.preEnable;
    postEnable += other.postEnable;
    preDisable += other.preDisable;
    postDisable += other.postDisable;
    return *this;
}

QList<const Component*> Manifest::components() const {
    QList<const Component*> out;
    for (const auto& group : groups) {
        for (const auto& member : group.members)
            out << &member;
    }
    return out;
}

const Component* Manifest::component(const QString& name) const {
    for (const auto& group : groups) {
        const auto it = std::ranges::find(group.members, name, &Component::name);
        if (it != group.members.end())
            return &*it;
    }
    return nullptr;
}

const Group* Manifest::group(const QString& name) const {
    const auto it = std::ranges::find(groups, name, &Group::name);
    return it == groups.end() ? nullptr : &*it;
}

const Group* Manifest::groupOf(const QString& comp) const {
    const auto it = std::ranges::find_if(groups, [&](const Group& g) {
        return std::ranges::find(g.members, comp, &Component::name) != g.members.end();
    });
    return it == groups.end() ? nullptr : &*it;
}

QStringList Manifest::enabled(const Config& config) const {
    QStringList out;
    for (const auto& group : groups) {
        const auto it = config.groups.constFind(group.name);
        const auto& picks = it == config.groups.cend() ? group.defaults : *it;
        for (const auto& member : group.members) {
            if (picks.contains(member.name))
                out << member.name;
        }
    }
    return out;
}

QHash<QString, QStringList> Manifest::appDefaults(
    const Config& config, const QHash<QString, QStringList>& current) const {
    QHash<QString, QStringList> out;
    for (const auto& group : groups) {
        if (group.app.isEmpty())
            continue;

        const auto candidates = pickedWithExec(group, config);
        if (candidates.isEmpty())
            continue;

        const auto it = current.constFind(group.app);
        const auto stale = [&](const Component& member) {
            return member.exec == *it && std::ranges::find(candidates, &member) == candidates.end();
        };
        if (it == current.cend() || std::ranges::any_of(group.members, stale))
            out.insert(group.app, candidates.first()->exec);
    }
    return out;
}

QStringList Manifest::packagesFor(const QStringList& enabled) const {
    const auto all = components();
    QStringList out;
    appendUnique(out, packages);
    for (const auto* comp : all) {
        if (enabled.contains(comp->name) && !isAurHelper(*this, comp->name))
            appendUnique(out, comp->packages);
    }
    return out;
}

QStringList Manifest::aurHelpersFor(const QStringList& enabled) const {
    const auto all = components();
    QStringList out;
    for (const auto* comp : all) {
        if (enabled.contains(comp->name) && isAurHelper(*this, comp->name))
            appendUnique(out, comp->packages);
    }
    return out;
}

Hooks Manifest::hooksFor(const QStringList& enabled) const {
    const auto all = components();
    Hooks out = hooks;
    for (const auto* comp : all) {
        if (enabled.contains(comp->name))
            out += comp->hooks;
    }
    return out;
}

Transitions Manifest::transitionsFor(const QStringList& names) const {
    const auto all = components();
    Transitions out;
    for (const auto* comp : all) {
        if (names.contains(comp->name))
            out += comp->transitions;
    }
    return out;
}

QList<Entry> Manifest::entriesFor(const QStringList& enabled) const {
    const auto all = components();
    QList<Entry> out;
    for (const auto* comp : all) {
        if (enabled.contains(comp->name))
            out += comp->entries;
    }
    return out;
}

Manifest parseManifest(const QString& text) {
    toml::table root;
    try {
        root = toml::parse(text.toStdString());
    } catch (const toml::parse_error& e) {
        fail<ManifestError>(u"Invalid manifest: %1"_s.arg(toQString(e.description())));
    }

    for (const auto* legacy : { "post_package", "post_install", "post_update" }) {
        if (root.contains(legacy))
            fail<ManifestError>(u"Legacy top-level key '%1' is not supported; use [hooks]"_s.arg(toQString(legacy)));
    }
    if (root.contains("components"))
        fail<ManifestError>(u"Legacy top-level key 'components' is not supported; use [[groups.members]]"_s);
    checkKeys(root, { "version", "packages", "hooks", "groups" }, u"manifest"_s);

    const auto* version = root.get("version");
    if (version == nullptr)
        fail<ManifestError>(u"Missing 'version'"_s);

    Manifest manifest;
    manifest.version = readInt(*version, u"version"_s);
    if (manifest.version > k_supportedVersion)
        fail<ManifestError>(
            u"Manifest version %1 is newer than supported (%2); update caelestia-lib"_s.arg(manifest.version)
                .arg(k_supportedVersion));
    if (manifest.version < k_supportedVersion)
        fail<ManifestError>(u"Unsupported manifest 'version' %1"_s.arg(manifest.version));

    if (const auto* node = root.get("packages"))
        manifest.packages = readStrings(*node, u"packages"_s);
    if (const auto* node = root.get("hooks"))
        manifest.hooks = parseHooks(*node, u"hooks"_s);
    manifest.groups = parseTables<Group>(root, "groups", parseGroup);

    validate(manifest);
    return manifest;
}

} // namespace caelestia::dots

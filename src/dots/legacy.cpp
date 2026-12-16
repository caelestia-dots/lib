#include "caelestia/dots/legacy.hpp"

#include <qfile.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qset.h>

#include "caelestia/dots/generator.hpp"
#include "caelestia/packages/packages.hpp"

namespace caelestia::dots::legacy {

namespace {

using packages::Package;

Package named(const QString& name) {
    return Package{ .name = name, .version = {}, .source = {} };
}

QJsonObject readObject(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

SourceSpec readSource(const QString& cliJsonPath) {
    SourceSpec source;
    const auto dots = readObject(cliJsonPath).value(u"dots").toObject();
    if (const auto url = dots.value(u"url"); url.isString())
        source.url = url.toString();
    if (const auto branch = dots.value(u"branch"); branch.isString())
        source.branch = branch.toString();
    return source;
}

} // namespace

std::optional<Install> detectState(const QString& statePath, const QString& cliJsonPath, const QString& configPath) {
    if (QFile::exists(configPath))
        return std::nullopt;

    QFile file(statePath);
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;

    const auto data = file.readAll();
    const auto doc = QJsonDocument::fromJson(data);
    if (!doc.isObject() || doc.object().contains(u"version"))
        return std::nullopt;

    return Install{ .state = data, .source = readSource(cliJsonPath) };
}

Config migrateConfig(const Install& install, const Manifest& manifest) {
    const auto root = QJsonDocument::fromJson(install.state).object();

    auto config = Generator(manifest).defaults();
    const auto defaultHelpers = config.groups[k_aurHelperGroup.toString()];
    for (auto& picks : config.groups)
        picks.clear();
    config.source = install.source;
    const auto helper = root.value(u"aur_helper").toString();
    config.groups[k_aurHelperGroup.toString()] = helper.isEmpty() ? defaultHelpers : QSet<QString>{ helper };

    const auto enabled = root.value(u"enabled_components").toArray();
    for (const auto& name : enabled) {
        const auto* group = manifest.groupOf(name.toString());
        if (group != nullptr && group->name != k_aurHelperGroup)
            config.groups[group->name] << name.toString();
    }
    return config;
}

State migrateState(const Install& install) {
    const auto root = QJsonDocument::fromJson(install.state).object();

    State state;
    state.appliedRev = root.value(u"applied_rev").toString();

    const auto pkgs = root.value(u"packages");
    if (pkgs.isArray()) {
        const auto names = pkgs.toArray();
        for (const auto& name : names) {
            if (name.isString())
                state.packages.insert(name.toString(), { named(name.toString()) });
        }
    } else {
        const auto object = pkgs.toObject();
        for (auto it = object.begin(); it != object.end(); ++it) {
            if (it.value().isString())
                state.packages.insert(it.key(), { named(it.value().toString()) });
        }
    }

    const auto local = root.value(u"local_packages").toObject();
    for (auto it = local.begin(); it != local.end(); ++it) {
        QList<Package> list;
        const auto names = it.value().toArray();
        for (const auto& name : names) {
            if (name.isString())
                list << named(name.toString());
        }
        state.packages.insert(packages::k_localPrefix + it.key(), list);
    }

    const auto files = root.value(u"deployed_files").toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (it.value().isString())
            state.deployedFiles.insert(it.key(), it.value().toString());
    }

    const auto enabled = root.value(u"enabled_components").toArray();
    for (const auto& name : enabled) {
        if (name.isString())
            state.enabled << name.toString();
    }
    const auto helper = root.value(u"aur_helper").toString();
    if (!helper.isEmpty())
        state.enabled << helper;
    state.enabled.sort();
    state.enabled.removeDuplicates();

    return state;
}

} // namespace caelestia::dots::legacy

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

using Qt::StringLiterals::operator""_s;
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
    const auto dots = readObject(cliJsonPath).value(u"dots"_s).toObject();
    if (dots[u"url"_s].isString())
        source.url = dots[u"url"_s].toString();
    if (dots[u"branch"_s].isString())
        source.branch = dots[u"branch"_s].toString();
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
    if (!doc.isObject() || doc.object().contains(u"version"_s))
        return std::nullopt;

    return Install{ .state = data, .source = readSource(cliJsonPath) };
}

Config migrateConfig(const Install& install, const Manifest& manifest) {
    const auto root = QJsonDocument::fromJson(install.state).object();

    auto config = Generator(manifest).defaults();
    for (auto& picks : config.groups)
        picks.clear();
    config.source = install.source;
    const auto helper = root[u"aur_helper"_s].toString();
    config.groups[k_aurHelperGroup.toString()] = { helper.isEmpty() ? u"paru"_s : helper };

    const auto enabled = root[u"enabled_components"_s].toArray();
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
    state.appliedRev = root[u"applied_rev"_s].toString();

    const auto pkgs = root[u"packages"_s];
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

    const auto local = root[u"local_packages"_s].toObject();
    for (auto it = local.begin(); it != local.end(); ++it) {
        QList<Package> list;
        const auto names = it.value().toArray();
        for (const auto& name : names) {
            if (name.isString())
                list << named(name.toString());
        }
        state.packages.insert(packages::k_localPrefix + it.key(), list);
    }

    const auto files = root[u"deployed_files"_s].toObject();
    for (auto it = files.begin(); it != files.end(); ++it) {
        if (it.value().isString())
            state.deployedFiles.insert(it.key(), it.value().toString());
    }

    return state;
}

} // namespace caelestia::dots::legacy

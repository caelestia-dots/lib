#include "caelestia/dots/config.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qsavefile.h>
#include <qset.h>

#include <algorithm>
#include <cmath>
#include <utility>

#include "caelestia/config/config.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;

QString readString(const QJsonValue& value, const QString& key, const QString& fallback) {
    if (value.isUndefined())
        return fallback;
    if (!value.isString())
        fail<ConfigError>(u"'%1' must be a string"_s.arg(key));
    return value.toString();
}

SourceSpec parseSource(const QJsonValue& value) {
    SourceSpec source;
    if (value.isUndefined())
        return source;
    if (!value.isObject())
        fail<ConfigError>(u"'source' must be an object"_s);

    const auto object = value.toObject();
    source.url = readString(object[u"url"_s], u"source.url"_s, source.url);
    source.branch = readString(object[u"branch"_s], u"source.branch"_s, source.branch);
    return source;
}

QHash<QString, QSet<QString>> parseGroups(const QJsonValue& value) {
    QHash<QString, QSet<QString>> groups;
    if (value.isUndefined())
        return groups;
    if (!value.isObject())
        fail<ConfigError>(u"'groups' must be an object"_s);

    const auto object = value.toObject();
    for (auto it = object.begin(); it != object.end(); ++it) {
        if (!it.value().isArray())
            fail<ConfigError>(u"'groups.%1' must be an array of strings"_s.arg(it.key()));

        const auto array = it.value().toArray();
        QSet<QString> picks;
        for (const auto& pick : array) {
            if (!pick.isString())
                fail<ConfigError>(u"'groups.%1' must be an array of strings"_s.arg(it.key()));

            picks << pick.toString();
        }
        groups.insert(it.key(), picks);
    }
    return groups;
}

void checkGroups(const Manifest& manifest, const Config& config, Validation& out) {
    const auto keys = config.groups.keys();
    for (const auto& key : keys) {
        if (manifest.group(key) == nullptr)
            out.warnings << u"unknown group %1"_s.arg(key);
    }

    for (const auto& group : manifest.groups) {
        const auto it = config.groups.constFind(group.name);
        if (it == config.groups.cend())
            continue;

        for (const auto& pick : std::as_const(*it)) {
            if (std::ranges::find(group.members, pick, &Component::name) == group.members.end())
                out.warnings << u"group %1: unknown member %2"_s.arg(group.name, pick);
        }

        const auto count = std::ranges::count_if(group.members, [&picks = *it](const Component& member) {
            return picks.contains(member.name);
        });
        if (count < group.min)
            out.errors << u"group %1: needs at least %2 pick(s), got %3"_s.arg(group.name).arg(group.min).arg(count);
        if (group.max > 0 && count > group.max)
            out.errors << u"group %1: allows at most %2 pick(s), got %3"_s.arg(group.name).arg(group.max).arg(count);
    }
}

void checkConflicts(const Manifest& manifest, const QStringList& enabled, Validation& out) {
    for (qsizetype i = 0; i < enabled.size(); ++i) {
        for (qsizetype j = i + 1; j < enabled.size(); ++j) {
            const auto* a = manifest.component(enabled[i]);
            const auto* b = manifest.component(enabled[j]);
            if (a->conflicts.contains(b->name) || b->conflicts.contains(a->name))
                out.errors << u"%1 conflicts with %2"_s.arg(a->name, b->name);
        }
    }
}

} // namespace

QString configPath() {
    return caelestia::config::Config::configDir() + u"/dots.json"_s;
}

Config parseConfig(const QByteArray& json) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError)
        fail<ConfigError>(u"Invalid config: %1"_s.arg(error.errorString()));
    if (!doc.isObject())
        fail<ConfigError>(u"Config root must be an object"_s);

    const auto root = doc.object();
    const auto version = root[u"version"_s];
    if (!version.isDouble() || std::islessgreater(version.toDouble(), static_cast<double>(version.toInt())))
        fail<ConfigError>(u"'version' must be an integer"_s);

    Config config;
    config.version = version.toInt();
    config.source = parseSource(root[u"source"_s]);
    config.groups = parseGroups(root[u"groups"_s]);
    return config;
}

QByteArray serializeConfig(const Config& config) {
    QJsonObject groups;
    for (auto it = config.groups.cbegin(); it != config.groups.cend(); ++it) {
        QStringList picks(it.value().cbegin(), it.value().cend());
        picks.sort();
        groups.insert(it.key(), QJsonArray::fromStringList(picks));
    }

    const QJsonObject root{
        { u"version"_s, config.version },
        { u"source"_s, QJsonObject{ { u"url"_s, config.source.url }, { u"branch"_s, config.source.branch } } },
        { u"groups"_s, groups },
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

std::optional<Config> loadConfig(const QString& path) {
    QFile file(path);
    if (!file.exists())
        return std::nullopt;
    if (!file.open(QIODevice::ReadOnly))
        fail<ConfigError>(u"Cannot read %1: %2"_s.arg(path, file.errorString()));
    return parseConfig(file.readAll());
}

void saveConfig(const Config& config, const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        fail<ConfigError>(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
    file.write(serializeConfig(config));
    if (!file.commit())
        fail<ConfigError>(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
}

Validation validate(const Manifest& manifest, const Config& config) {
    Validation out;
    if (config.version != k_supportedVersion)
        out.errors << u"unsupported version %1"_s.arg(config.version);

    checkGroups(manifest, config, out);
    checkConflicts(manifest, manifest.enabled(config), out);
    return out;
}

} // namespace caelestia::dots

#include "caelestia/dots/state.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsonarray.h>
#include <qjsondocument.h>
#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qsavefile.h>

#include <cmath>

#include "caelestia/config/paths.hpp"
#include "util.hpp"

namespace caelestia::dots {

namespace {

using Qt::StringLiterals::operator""_s;
using packages::Package;

QString readString(const QJsonValue& value, const QString& key) {
    if (!value.isString())
        fail<StateError>(u"'%1' must be a string"_s.arg(key));
    return value.toString();
}

QJsonObject readObject(const QJsonValue& value, const QString& key) {
    if (value.isUndefined())
        return {};
    if (!value.isObject())
        fail<StateError>(u"'%1' must be an object"_s.arg(key));
    return value.toObject();
}

QList<Package> parsePackageList(const QString& key, const QJsonValue& value) {
    if (!value.isArray())
        fail<StateError>(u"'packages.%1' must be an array"_s.arg(key));

    QList<Package> list;
    const auto items = value.toArray();
    for (const auto& item : items) {
        if (!item.isObject())
            fail<StateError>(u"'packages.%1' must contain objects"_s.arg(key));

        const auto object = item.toObject();
        const auto field = [&](const QString& name) {
            const auto value = object.value(name);
            return value.isUndefined() ? QString() : readString(value, u"packages.%1.%2"_s.arg(key, name));
        };
        list << Package{ .name = field(u"name"_s), .version = field(u"version"_s), .source = field(u"source"_s) };
    }
    return list;
}

} // namespace

QString statePath() {
    return caelestia::config::ConfigPaths::stateDir() + u"/dots-state.json"_s;
}

QString cloneDir() {
    return caelestia::config::ConfigPaths::stateDir() + u"/dots"_s;
}

State parseState(const QByteArray& json) {
    QJsonParseError error;
    const auto doc = QJsonDocument::fromJson(json, &error);
    if (error.error != QJsonParseError::NoError)
        fail<StateError>(u"Invalid state: %1"_s.arg(error.errorString()));
    if (!doc.isObject())
        fail<StateError>(u"State root must be an object"_s);

    const auto root = doc.object();
    State state;

    if (const auto version = root.value(u"version"); !version.isUndefined()) {
        if (!version.isDouble() || std::islessgreater(version.toDouble(), static_cast<double>(version.toInt())))
            fail<StateError>(u"'version' must be an integer"_s);
        state.version = version.toInt();
    }
    if (const auto appliedRev = root.value(u"appliedRev"); !appliedRev.isUndefined())
        state.appliedRev = readString(appliedRev, u"appliedRev"_s);

    const auto pkgs = readObject(root.value(u"packages"), u"packages"_s);
    for (auto it = pkgs.begin(); it != pkgs.end(); ++it)
        state.packages.insert(it.key(), parsePackageList(it.key(), it.value()));

    const auto files = readObject(root.value(u"deployedFiles"), u"deployedFiles"_s);
    for (auto it = files.begin(); it != files.end(); ++it)
        state.deployedFiles.insert(it.key(), readString(it.value(), u"deployedFiles.%1"_s.arg(it.key())));

    if (const auto enabled = root.value(u"enabled"); !enabled.isUndefined()) {
        if (!enabled.isArray())
            fail<StateError>(u"'enabled' must be an array"_s);
        const auto names = enabled.toArray();
        for (const auto& name : names)
            state.enabled << readString(name, u"enabled"_s);
    }

    return state;
}

QByteArray serializeState(const State& state) {
    QJsonObject pkgs;
    for (auto it = state.packages.cbegin(); it != state.packages.cend(); ++it) {
        QJsonArray list;
        for (const auto& pkg : it.value()) {
            list << QJsonObject{
                { u"name"_s, pkg.name },
                { u"version"_s, pkg.version },
                { u"source"_s, pkg.source },
            };
        }
        pkgs.insert(it.key(), list);
    }

    QJsonObject files;
    for (auto it = state.deployedFiles.cbegin(); it != state.deployedFiles.cend(); ++it)
        files.insert(it.key(), it.value());

    QJsonArray enabled;
    for (const auto& name : state.enabled)
        enabled << name;

    const QJsonObject root{
        { u"version"_s, state.version },
        { u"appliedRev"_s, state.appliedRev },
        { u"packages"_s, pkgs },
        { u"deployedFiles"_s, files },
        { u"enabled"_s, enabled },
    };
    return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

State loadState(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};

    try {
        return parseState(file.readAll());
    } catch (const StateError&) {
        return {};
    }
}

void saveState(const State& state, const QString& path) {
    QDir().mkpath(QFileInfo(path).absolutePath());

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        fail<StateError>(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
    file.write(serializeState(state));
    if (!file.commit())
        fail<StateError>(u"Cannot write %1: %2"_s.arg(path, file.errorString()));
}

} // namespace caelestia::dots

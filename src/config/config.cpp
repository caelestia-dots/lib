#include "caelestia/config/config.hpp"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qjsondocument.h>
#include <qlist.h>
#include <qloggingcategory.h>
#include <qsavefile.h>
#include <qstandardpaths.h>

#include <optional>
#include <utility>

#include "caelestia/utils/filewatcher.hpp"

namespace caelestia::config {

using Qt::StringLiterals::operator""_s;

namespace {

Q_LOGGING_CATEGORY(logConfig, "caelestia.config", QtInfoMsg)

QJsonObject setNested(QJsonObject object, const QList<QStringView>& keys, qsizetype index, const QJsonValue& value) {
    const auto key = keys[index].toString();
    if (index == keys.size() - 1)
        object[key] = value;
    else
        object[key] = setNested(object[key].toObject(), keys, index + 1, value);
    return object;
}

std::optional<QJsonObject> readRoot() {
    QFile file(Config::configPath());
    if (!file.open(QIODevice::ReadOnly)) {
        qCDebug(logConfig) << "Unable to open" << file.fileName() << file.errorString();
        return std::nullopt;
    }

    QJsonParseError error{};
    const auto doc = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError) {
        qCWarning(logConfig) << "Failed to parse" << file.fileName() << error.errorString();
        return std::nullopt;
    }
    if (!doc.isObject()) {
        qCWarning(logConfig) << "Root of" << file.fileName() << "is not an object";
        return std::nullopt;
    }

    return doc.object();
}

} // namespace

Config& Config::instance() {
    static Config s_config;
    return s_config;
}

QString Config::configDir() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + u"/caelestia"_s;
}

QString Config::configPath() {
    return configDir() + u"/config.json"_s;
}

Config::Config()
    : m_apps(this)
    , m_paths(this)
    , m_scheme(this)
    , m_theme(this) {
    reload();
}

Config::~Config() = default;

const ConfigApps& Config::apps() const {
    return m_apps;
}

const ConfigPaths& Config::paths() const {
    return m_paths;
}

const ConfigScheme& Config::scheme() const {
    return m_scheme;
}

const ConfigTheme& Config::theme() const {
    return m_theme;
}

QJsonObject Config::root() const {
    const QReadLocker locker(&m_lock);
    return m_root;
}

QJsonValue Config::value(QStringView path, const QJsonValue& fallback) const {
    QJsonValue current = root();
    const auto keys = path.split(u'.');
    for (const auto key : keys) {
        if (!current.isObject())
            return fallback;
        current = current.toObject().value(key);
    }
    return current.isUndefined() ? fallback : current;
}

void Config::reload() {
    auto root = readRoot().value_or({});

    const QWriteLocker locker(&m_lock);
    m_root = std::move(root);
}

const utils::FileWatcher& Config::watch() {
    if (m_watcher)
        return *m_watcher;

    m_watcher = std::make_unique<utils::FileWatcher>(configPath());
    QObject::connect(m_watcher.get(), &utils::FileWatcher::changed, m_watcher.get(), [this] {
        reloadWatched();
    });
    return *m_watcher;
}

void Config::reloadWatched() {
    auto root = readRoot();

    if (!root && QFile::exists(configPath()))
        return;

    const QWriteLocker locker(&m_lock);
    m_root = std::move(root).value_or({});
}

bool Config::setValue(QStringView path, const QJsonValue& value) {
    const auto keys = path.split(u'.');
    if (keys.isEmpty() || keys.first().isEmpty())
        return false;

    const QWriteLocker locker(&m_lock);
    m_root = setNested(m_root, keys, 0, value);
    return write();
}

bool Config::write() const {
    const auto path = configPath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        qCWarning(logConfig) << "Unable to create directory for" << path;
        return false;
    }

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        qCWarning(logConfig) << "Unable to open" << path << file.errorString();
        return false;
    }

    file.write(QJsonDocument(m_root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        qCWarning(logConfig) << "Unable to write" << path << file.errorString();
        return false;
    }
    return true;
}

} // namespace caelestia::config

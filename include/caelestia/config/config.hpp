#pragma once

#include <qjsonobject.h>
#include <qjsonvalue.h>
#include <qreadwritelock.h>
#include <qstring.h>
#include <qtclasshelpermacros.h>

#include <memory>

#include "caelestia/config/apps.hpp"
#include "caelestia/config/paths.hpp"
#include "caelestia/config/scheme.hpp"
#include "caelestia/config/theme.hpp"

namespace caelestia::utils {

class FileWatcher;

} // namespace caelestia::utils

namespace caelestia::config {

class Config {
public:
    Q_DISABLE_COPY_MOVE(Config)
    ~Config();

    static Config& instance();

    [[nodiscard]] static QString configDir();
    [[nodiscard]] static QString configPath();

    [[nodiscard]] QJsonObject root() const;
    [[nodiscard]] QJsonValue value(QStringView path, const QJsonValue& fallback = QJsonValue::Undefined) const;

    void reload();
    const utils::FileWatcher& watch();
    bool setValue(QStringView path, const QJsonValue& value);

    // Config options
    [[nodiscard]] const ConfigApps& apps() const;
    [[nodiscard]] const ConfigPaths& paths() const;
    [[nodiscard]] const ConfigScheme& scheme() const;
    [[nodiscard]] const ConfigTheme& theme() const;

private:
    explicit Config();

    [[nodiscard]] bool write() const;
    void reloadWatched();

    QJsonObject m_root;
    mutable QReadWriteLock m_lock;

    ConfigApps const m_apps;
    ConfigPaths const m_paths;
    ConfigScheme const m_scheme;
    ConfigTheme const m_theme;

    std::unique_ptr<utils::FileWatcher> m_watcher;
};

} // namespace caelestia::config

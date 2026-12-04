#pragma once

#include <qbytearray.h>
#include <qhash.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qstringview.h>

#include <optional>
#include <stdexcept>

#include "caelestia/dots/manifest.hpp"

namespace caelestia::dots {

constexpr QStringView k_defaultSourceUrl = u"https://github.com/caelestia-dots/caelestia.git";

struct SourceSpec {
    QString url = k_defaultSourceUrl.toString();
    QString branch = QStringLiteral("main");

    bool operator==(const SourceSpec&) const = default;
};

struct Config {
    int version = 1;
    SourceSpec source;
    QHash<QString, QSet<QString>> groups;

    bool operator==(const Config&) const = default;
};

struct Validation {
    QStringList errors;
    QStringList warnings;

    [[nodiscard]] bool ok() const { return errors.isEmpty(); }
};

class ConfigError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[nodiscard]] QString configPath();
[[nodiscard]] Config parseConfig(const QByteArray& json);
[[nodiscard]] QByteArray serializeConfig(const Config& config);
[[nodiscard]] std::optional<Config> loadConfig(const QString& path = configPath());
void saveConfig(const Config& config, const QString& path = configPath());
[[nodiscard]] Validation validate(const Manifest& manifest, const Config& config);

} // namespace caelestia::dots

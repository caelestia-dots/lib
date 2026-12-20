#include "caelestia/config/scheme.hpp"

#include <qjsonobject.h>

#include "caelestia/config/config.hpp"

namespace caelestia::config {

using Qt::StringLiterals::operator""_s;

ConfigScheme::ConfigScheme(Config* config)
    : m_config(config) {}

SmartSchemeOpts ConfigScheme::smart() const {
    return {
        .mode = m_config->value(u"scheme.smart.mode", true).toBool(),
        .flavour = m_config->value(u"scheme.smart.flavour", true).toBool(),
    };
}

void ConfigScheme::setSmart(const SmartSchemeOpts& smart) const {
    m_config->setValue(u"scheme.smart", QJsonObject{ { u"mode"_s, smart.mode }, { u"flavour"_s, smart.flavour } });
}

} // namespace caelestia::config

#include "caelestia/config/theme.hpp"

#include "caelestia/config/config.hpp"

namespace caelestia::config {

using Qt::StringLiterals::operator""_s;

ConfigTheme::ConfigTheme(Config* config)
    : m_config(config) {}

bool ConfigTheme::targetEnabled(QStringView target) const {
    return m_config->value(u"theme.targets."_s + target, true).toBool();
}

void ConfigTheme::setTargetEnabled(QStringView target, bool enabled) const {
    m_config->setValue(u"theme.targets."_s + target, enabled);
}

QString ConfigTheme::iconTheme() const {
    return m_config->value(u"theme.iconTheme").toString();
}

void ConfigTheme::setIconTheme(const QString& iconTheme) const {
    m_config->setValue(u"theme.iconTheme", iconTheme);
}

QString ConfigTheme::iconThemeLight() const {
    auto val = m_config->value(u"theme.iconThemeLight").toString();
    if (!val.isEmpty())
        return val;
    if (const auto theme = iconTheme(); !theme.isEmpty())
        return theme;
    return u"Papirus-Light"_s;
}

void ConfigTheme::setIconThemeLight(const QString& iconTheme) const {
    m_config->setValue(u"theme.iconThemeLight", iconTheme);
}

QString ConfigTheme::iconThemeDark() const {
    auto val = m_config->value(u"theme.iconThemeDark").toString();
    if (!val.isEmpty())
        return val;
    if (const auto theme = iconTheme(); !theme.isEmpty())
        return theme;
    return u"Papirus-Dark"_s;
}

void ConfigTheme::setIconThemeDark(const QString& iconTheme) const {
    m_config->setValue(u"theme.iconThemeDark", iconTheme);
}

QString ConfigTheme::postHook() const {
    return m_config->value(u"theme.postHook").toString();
}

void ConfigTheme::setPostHook(const QString& hook) const {
    m_config->setValue(u"theme.postHook", hook);
}

} // namespace caelestia::config

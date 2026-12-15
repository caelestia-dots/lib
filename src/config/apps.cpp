#include "caelestia/config/apps.hpp"

#include <qjsonarray.h>
#include <qjsonvalue.h>

#include "caelestia/config/config.hpp"

namespace caelestia::config {

using Qt::StringLiterals::operator""_s;

namespace {

QStringList readArgv(const Config* config, QStringView path, const QStringList& fallback) {
    const auto value = config->value(path);
    if (value.isString())
        return value.toString().isEmpty() ? fallback : QStringList{ value.toString() };
    if (!value.isArray())
        return fallback;

    QStringList argv;
    const auto array = value.toArray();
    for (const auto& item : array) {
        if (item.isString())
            argv << item.toString();
    }
    return argv.isEmpty() ? fallback : argv;
}

} // namespace

ConfigApps::ConfigApps(Config* config)
    : m_config(config) {}

// TODO: impls for the methods in apps.hpp
QStringList ConfigApps::defaultTerminal() {
    return { u"foot"_s };
}

QStringList ConfigApps::terminal() const {
    return readArgv(m_config, u"apps.terminal"_s, defaultTerminal());
}

void ConfigApps::setTerminal(const QStringList& terminal) const {
    m_config->setValue(u"apps.terminal"_s, QJsonArray::fromStringList(terminal));
}

QStringList ConfigApps::defaultBrowser() {
    return { u"firefox"_s };
}

QStringList ConfigApps::browser() const {
    return readArgv(m_config, u"apps.browser"_s, defaultBrowser());
}

void ConfigApps::setBrowser(const QStringList& browser) const {
    m_config->setValue(u"apps.browser"_s, QJsonArray::fromStringList(browser));
}

QStringList ConfigApps::defaultEditor() {
    return { u"codium"_s };
}

QStringList ConfigApps::editor() const {
    return readArgv(m_config, u"apps.editor"_s, defaultEditor());
}

void ConfigApps::setEditor(const QStringList& editor) const {
    m_config->setValue(u"apps.editor"_s, QJsonArray::fromStringList(editor));
}

QStringList ConfigApps::defaultFileExplorer() {
    return { u"thunar"_s };
}

QStringList ConfigApps::fileExplorer() const {
    return readArgv(m_config, u"apps.fileExplorer"_s, defaultFileExplorer());
}

void ConfigApps::setFileExplorer(const QStringList& fileExplorer) const {
    m_config->setValue(u"apps.fileExplorer"_s, QJsonArray::fromStringList(fileExplorer));
}

QStringList ConfigApps::defaultAudioSettings() {
    return { u"pwvucontrol"_s };
}

QStringList ConfigApps::audioSettings() const {
    return readArgv(m_config, u"apps.audioSettings"_s, defaultAudioSettings());
}

void ConfigApps::setAudioSettings(const QStringList& audioSettings) const {
    m_config->setValue(u"apps.audioSettings"_s, QJsonArray::fromStringList(audioSettings));
}

QStringList ConfigApps::defaultShell() {
    return { u"fish"_s };
}

QStringList ConfigApps::shell() const {
    return readArgv(m_config, u"apps.shell"_s, defaultShell());
}

void ConfigApps::setShell(const QStringList& shell) const {
    m_config->setValue(u"apps.shell"_s, QJsonArray::fromStringList(shell));
}

} // namespace caelestia::config

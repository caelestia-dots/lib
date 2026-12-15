#pragma once

#include <qstringlist.h>
#include <qtclasshelpermacros.h>

namespace caelestia::config {

class Config;

class ConfigApps {
public:
    Q_DISABLE_COPY_MOVE(ConfigApps)

    [[nodiscard]] static QStringList defaultTerminal();
    [[nodiscard]] QStringList terminal() const;
    void setTerminal(const QStringList& terminal) const;

    [[nodiscard]] static QStringList defaultBrowser();
    [[nodiscard]] QStringList browser() const;
    void setBrowser(const QStringList& browser) const;

    [[nodiscard]] static QStringList defaultEditor();
    [[nodiscard]] QStringList editor() const;
    void setEditor(const QStringList& editor) const;

    [[nodiscard]] static QStringList defaultFileExplorer();
    [[nodiscard]] QStringList fileExplorer() const;
    void setFileExplorer(const QStringList& fileExplorer) const;

    [[nodiscard]] static QStringList defaultAudioSettings();
    [[nodiscard]] QStringList audioSettings() const;
    void setAudioSettings(const QStringList& audioSettings) const;

    [[nodiscard]] static QStringList defaultShell();
    [[nodiscard]] QStringList shell() const;
    void setShell(const QStringList& shell) const;

private:
    explicit ConfigApps(Config* config);

    Config* const m_config;

    friend Config;
};

} // namespace caelestia::config

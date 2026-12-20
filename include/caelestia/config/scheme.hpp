#pragma once

#include <qtclasshelpermacros.h>

namespace caelestia::config {

class Config;

struct SmartSchemeOpts {
    bool mode = true;
    bool flavour = true;
};

class ConfigScheme {
public:
    Q_DISABLE_COPY_MOVE(ConfigScheme)

    [[nodiscard]] SmartSchemeOpts smart() const;
    void setSmart(const SmartSchemeOpts& smart) const;

private:
    explicit ConfigScheme(Config* config);

    Config* const m_config;

    friend Config;
};

} // namespace caelestia::config

#include <qlist.h>
#include <qstandardpaths.h>

#include <array>
#include <utility>

#include "caelestia/theme/theme.hpp"
#include "util.hpp"

namespace caelestia::theme {

using Qt::StringLiterals::operator""_s;

namespace {

struct Browser {
    const char16_t* command;
    const char16_t* process;
};

constexpr std::array k_browsers = {
    Browser{ .command = u"chromium", .process = u"chromium" },
    Browser{ .command = u"brave", .process = u"brave" },
    Browser{ .command = u"google-chrome-stable", .process = u"chrome" },
};

} // namespace

void Theme::applyChromium() const {
    QList<Browser> installed;
    for (const auto& browser : k_browsers) {
        if (!QStandardPaths::findExecutable(QString::fromUtf16(browser.command)).isEmpty())
            installed << browser;
    }
    if (installed.isEmpty())
        return;

    const auto helper = QStringLiteral(CAELESTIA_CHROMIUM_HELPER_BIN);
    if (run(u"sudo"_s, { u"-n"_s, helper, hex(m_scheme.colours.surface) }) != 0) {
        qCWarning(lcTheme) << "Failed to write chromium policy via" << helper;
        return;
    }

    for (const auto& browser : std::as_const(installed)) {
        // Without a running instance, this would start the browser and wait for it to exit.
        // The policy is read on startup anyway
        if (processRunning(QString::fromUtf16(browser.process)))
            run(QString::fromUtf16(browser.command), { u"--refresh-platform-policy"_s, u"--no-startup-window"_s });
    }
}

} // namespace caelestia::theme

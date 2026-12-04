#pragma once

#include <qstring.h>

namespace caelestia::dots {

constexpr int k_supportedVersion = 1;

template <typename Error> [[noreturn]] void fail(const QString& message) {
    throw Error(message.toStdString());
}

} // namespace caelestia::dots

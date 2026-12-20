#pragma once

#include <qfuture.h>
#include <qlist.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qstringview.h>

#include <span>

#include "caelestia/scheme/scheme.hpp"

namespace caelestia::scheme {

struct DynamicStyle {
    QStringView name;
    std::span<const Mode> modes;
    void (*adjust)(SchemeColours&, Mode);
};

class DynamicScheme : public Scheme {
public:
    explicit DynamicScheme(const DynamicStyle& style, QColor colour);

    [[nodiscard]] static QStringList styleNames();
    [[nodiscard]] static const DynamicStyle* findStyle(QStringView name);

private:
    const DynamicStyle& m_style;
    const QColor m_colour;

    [[nodiscard]] QList<Mode> modes(const QString& flavour) const override;
    [[nodiscard]] QFuture<SchemeData> load(const QString& flavour, Mode mode) const override;
};

} // namespace caelestia::scheme

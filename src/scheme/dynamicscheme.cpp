#include "dynamicscheme.hpp"

#include <qbytearray.h>
#include <qdatastream.h>
#include <qiodevice.h>
#include <qstringlist.h>

#include <array>
#include <stdexcept>
#include <utility>

#include "caelestia/scheme/generator.hpp"
#include "colournames.hpp"
#include "logging.hpp"
#include "schemecache.hpp"
#include "styles.hpp"

namespace caelestia::scheme {

using Qt::StringLiterals::operator""_s;

namespace {

std::optional<SchemeColours> coloursFromBytes(const QByteArray& bytes) {
    QDataStream stream(bytes);
    stream.setVersion(QDataStream::Qt_6_0);
    const auto colour = [&stream] {
        QRgb rgba = 0;
        stream >> rgba;
        return QColor::fromRgba(rgba);
    };

#define COLOUR(name) .name = colour(),
    const SchemeColours colours{ CAELESTIA_SCHEME_COLOURS(COLOUR) };
#undef COLOUR

    if (stream.status() != QDataStream::Ok || !stream.atEnd()) {
        qCWarning(lcScheme) << "Cached scheme has unexpected size:" << bytes.size();
        return std::nullopt;
    }
    return colours;
}

QByteArray coloursToBytes(const SchemeColours& colours) {
    QByteArray bytes;
    QDataStream stream(&bytes, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
#define COLOUR(name) stream << colours.name.rgba();
    CAELESTIA_SCHEME_COLOURS(COLOUR)
#undef COLOUR
    return bytes;
}

constexpr int k_maxSize = 1024 * 1024;
constexpr int k_cacheVersion = 5;

constexpr auto k_variants = std::to_array<std::pair<DynamicVariant, QStringView>>({
    { DynamicVariant::Monochrome, u"monochrome" },
    { DynamicVariant::Neutral, u"neutral" },
    { DynamicVariant::TonalSpot, u"tonalspot" },
    { DynamicVariant::Vibrant, u"vibrant" },
    { DynamicVariant::Expressive, u"expressive" },
    { DynamicVariant::Fidelity, u"fidelity" },
    { DynamicVariant::Content, u"content" },
    { DynamicVariant::Rainbow, u"rainbow" },
    { DynamicVariant::FruitSalad, u"fruitsalad" },
    { DynamicVariant::Cmf, u"cmf" },
});

constexpr std::array k_lightDark = { Mode::Light, Mode::Dark };
constexpr std::array k_darkOnly = { Mode::Dark };

constexpr auto k_styles = std::to_array<DynamicStyle>({
    {
        .name = u"dynamic",
        .modes = k_lightDark,
        .adjust =
            [](SchemeColours&, Mode) {
            },
    },
    {
        .name = u"dynamic-hard",
        .modes = k_lightDark,
        .adjust = hardenSurfaces,
    },
    {
        .name = u"dynamic-black",
        .modes = k_darkOnly,
        .adjust = blackenSurfaces,
    },
});

QString toString(DynamicVariant variant) {
    for (const auto& [v, name] : k_variants) {
        if (v == variant)
            return name.toString();
    }
    Q_UNREACHABLE_RETURN(QString());
}

DynamicVariant toVariant(QStringView name) {
    for (const auto& [variant, n] : k_variants) {
        if (n == name)
            return variant;
    }
    throw std::invalid_argument(u"No such variant: %1"_s.arg(name).toStdString());
}

QStringList variantNames() {
    QStringList names;
    names.reserve(k_variants.size());
    for (const auto& [variant, name] : k_variants)
        names.append(name.toString());
    return names;
}

} // namespace

DynamicScheme::DynamicScheme(const DynamicStyle& style, QColor colour)
    : Scheme(style.name.toString(), variantNames(), toString(DynamicVariant::TonalSpot))
    , m_style(style)
    , m_colour(colour) {}

QStringList DynamicScheme::styleNames() {
    QStringList names;
    names.reserve(k_styles.size());
    for (const auto& style : k_styles)
        names.append(style.name.toString());
    return names;
}

const DynamicStyle* DynamicScheme::findStyle(QStringView name) {
    for (const auto& style : k_styles) {
        if (style.name == name)
            return &style;
    }
    return nullptr;
}

QList<Mode> DynamicScheme::modes(const QString& flavour) const {
    Q_UNUSED(flavour);
    return { m_style.modes.begin(), m_style.modes.end() };
}

QFuture<SchemeData> DynamicScheme::load(const QString& flavour, Mode mode) const {
    const auto variant = toVariant(flavour);
    const auto key = SchemeCache::keyFor(m_style.name, m_colour, variant, mode);
    return SchemeCache::instance().lookup(key).then(QtFuture::Launch::Async,
        [&style = m_style, name = name(), colour = m_colour, flavour, variant, mode, key](
            const QByteArray& cached) -> SchemeData {
            if (!cached.isEmpty()) {
                if (const auto colours = coloursFromBytes(cached))
                    return { .name = name, .flavour = flavour, .mode = mode, .colours = *colours };
            }

            auto colours = generate(colour, variant, mode);
            style.adjust(colours, mode);
            SchemeCache::instance().store(key, coloursToBytes(colours));
            return { .name = name, .flavour = flavour, .mode = mode, .colours = colours };
        });
}

SchemeCache::SchemeCache()
    : BlobCache(u"schemes"_s, k_maxSize, k_cacheVersion) {}

SchemeCache& SchemeCache::instance() {
    static SchemeCache s_instance;
    return s_instance;
}

QString SchemeCache::keyFor(QStringView scheme, QColor sourceColour, DynamicVariant flavour, Mode mode) {
    return utils::Cache::keyFor(
        u"%1|%2|%3|%4"_s.arg(scheme, QString::number(sourceColour.rgba(), 16), toString(flavour), modeName(mode)));
}

} // namespace caelestia::scheme

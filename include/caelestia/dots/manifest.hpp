#pragma once

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qstringview.h>

#include <stdexcept>

namespace caelestia::dots {

constexpr QStringView k_aurHelperGroup = u"aur_helper";
constexpr QStringView k_manifestFile = u"manifest.toml";

struct Entry {
    QString src;
    QString dest;

    bool operator==(const Entry&) const = default;
};

struct Hooks {
    QStringList preInstall;
    QStringList postInstall;
    QStringList preUpdate;
    QStringList postUpdate;
    QStringList prePackages;
    QStringList postPackages;
    QStringList preFiles;
    QStringList postFiles;

    Hooks& operator+=(const Hooks& other);
    bool operator==(const Hooks&) const = default;
};

struct Transitions {
    QStringList preEnable;
    QStringList postEnable;
    QStringList preDisable;
    QStringList postDisable;

    Transitions& operator+=(const Transitions& other);
    bool operator==(const Transitions&) const = default;
};

struct Component {
    QString name;
    QStringList packages;
    QStringList exec;
    QList<Entry> entries;
    QStringList conflicts;
    Hooks hooks;
    Transitions transitions;
};

struct Group {
    QString name;
    QString label;
    QString app;
    QList<Component> members;
    QSet<QString> defaults;
    int min = 0;
    int max = 0;

    // label, or name when the manifest gives none
    [[nodiscard]] const QString& displayName() const { return label.isEmpty() ? name : label; }
};

struct Config;

struct Manifest {
    int version = 1;
    QStringList packages;
    Hooks hooks;
    QList<Group> groups;

    [[nodiscard]] QList<const Component*> components() const;
    [[nodiscard]] const Component* component(const QString& name) const;
    [[nodiscard]] const Group* group(const QString& name) const;
    [[nodiscard]] const Group* groupOf(const QString& comp) const;
    [[nodiscard]] QStringList enabled(const Config& config) const;
    [[nodiscard]] QHash<QString, QStringList> appDefaults(
        const Config& config, const QHash<QString, QStringList>& current) const;
    [[nodiscard]] QStringList packagesFor(const QStringList& enabled) const;
    [[nodiscard]] QStringList aurHelpersFor(const QStringList& enabled) const;
    [[nodiscard]] Hooks hooksFor(const QStringList& enabled) const;
    [[nodiscard]] Transitions transitionsFor(const QStringList& names) const;
    [[nodiscard]] QList<Entry> entriesFor(const QStringList& enabled) const;
};

class ManifestError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

[[nodiscard]] Manifest parseManifest(const QString& text);

} // namespace caelestia::dots

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtest.h>

#include <tuple>
#include <type_traits>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/generator.hpp"
#include "caelestia/dots/manifest.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

static_assert(!std::is_constructible_v<Generator, Manifest>);

namespace {

constexpr auto k_example = R"(
version = 1

[[groups]]
name = "aur_helper"
default = ["paru"]
min = 1
max = 1
[[groups.members]]
name = "paru"
[[groups.members]]
name = "yay"

[[groups]]
name = "browser"
default = ["firefox"]
[[groups.members]]
name = "firefox"
[[groups.members]]
name = "zen"
conflicts = ["firefox"]
)";

constexpr auto k_next = R"(
version = 1

[[groups]]
name = "aur_helper"
default = ["paru"]
min = 1
max = 1
[[groups.members]]
name = "paru"

[[groups]]
name = "browser"
default = ["firefox"]
[[groups.members]]
name = "firefox"
[[groups.members]]
name = "zen"
[[groups.members]]
name = "brave"

[[groups]]
name = "editor"
default = ["micro"]
[[groups.members]]
name = "micro"
)";

constexpr auto k_grown = R"(
version = 1

[[groups]]
name = "aur_helper"
default = ["paru", "nix"]
min = 1
max = 1
[[groups.members]]
name = "paru"
[[groups.members]]
name = "yay"
[[groups.members]]
name = "nix"

[[groups]]
name = "browser"
default = ["firefox", "brave", "zen"]
[[groups.members]]
name = "firefox"
[[groups.members]]
name = "zen"
[[groups.members]]
name = "brave"
[[groups.members]]
name = "vivaldi"
)";

Manifest grown() {
    return parseManifest(QString::fromUtf8(k_grown));
}

Manifest example() {
    return parseManifest(QString::fromUtf8(k_example));
}

Manifest next() {
    return parseManifest(QString::fromUtf8(k_next));
}

Config withGroups(const QHash<QString, QSet<QString>>& groups) {
    Config config;
    config.groups = groups;
    return config;
}

} // namespace

class TestGenerator : public QObject {
    Q_OBJECT

private slots:

    void defaultsWriteEveryGroup() {
        const auto m = example();
        const auto c = Generator(m).defaults();
        QCOMPARE(c.groups.size(), 2);
        QCOMPARE(c.groups.value(u"aur_helper"_s), (QSet<QString>{ u"paru"_s }));
        QCOMPARE(c.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s }));
    }

    void overridesEnableGroupedMember() {
        const auto m = example();
        const auto c = Generator(m).fromOverrides({ .enable = { u"zen"_s }, .disable = {} });
        QCOMPARE(c.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s, u"zen"_s }));
    }

    void overridesDisableRemovesPick() {
        const auto m = example();
        const auto c = Generator(m).fromOverrides({ .enable = {}, .disable = { u"firefox"_s } });
        QVERIFY(c.groups.value(u"browser"_s).isEmpty());
    }

    void overridesRejectUnknownAndBoth() {
        const auto m = example();
        const Generator g(m);
        QVERIFY_THROWS_EXCEPTION(
            ConfigError, std::ignore = g.fromOverrides({ .enable = { u"nope"_s }, .disable = {} }));
        QVERIFY_THROWS_EXCEPTION(
            ConfigError, std::ignore = g.fromOverrides({ .enable = {}, .disable = { u"nope"_s } }));
        QVERIFY_THROWS_EXCEPTION(
            ConfigError, std::ignore = g.fromOverrides({ .enable = { u"zen"_s }, .disable = { u"zen"_s } }));
    }

    void validateDelegates() {
        const auto m = example();
        const Generator g(m);
        QVERIFY(g.validate(g.defaults()).ok());
        QVERIFY(!g.validate(g.fromOverrides({ .enable = { u"zen"_s }, .disable = {} })).ok());
    }

    void openGroupsListsAbsent() {
        const auto m = example();
        const Generator g(m);
        const auto all = g.openGroups(Config{});
        QCOMPARE(all.size(), 2);
        QCOMPARE(all.first().name, u"aur_helper"_s);
        const auto open = g.openGroups(withGroups({ { u"aur_helper"_s, { u"paru"_s } } }));
        QCOMPARE(open.size(), 1);
        QCOMPARE(open.first().name, u"browser"_s);
    }

    void reconcileFindsNewAndRemoved() {
        const auto old = example();
        const auto m = next();
        const auto r = Generator(m).reconcile(old, withGroups({
                                                       { u"aur_helper"_s, { u"paru"_s, u"yay"_s } },
                                                       { u"browser"_s, { u"firefox"_s } },
                                                       { u"legacy"_s, { u"x"_s } },
                                                   }));
        QCOMPARE(r.newGroups.size(), 1);
        QCOMPARE(r.newGroups.first().name, u"editor"_s);
        QCOMPARE(r.newMembers.size(), 1);
        QCOMPARE(r.newMembers.value(u"browser"_s), (QStringList{ u"brave"_s }));
        QCOMPARE(r.removedGroups, (QStringList{ u"legacy"_s }));
        QCOMPARE(r.removedMembers.size(), 1);
        QCOMPARE(r.removedMembers.value(u"aur_helper"_s), (QStringList{ u"yay"_s }));
    }

    void reconcileSkipsOldGroupAbsentFromConfig() {
        const auto old = example();
        const auto m = next();
        const auto r = Generator(m).reconcile(old, withGroups({ { u"aur_helper"_s, { u"paru"_s } } }));
        QCOMPARE(r.newGroups.size(), 1);
        QCOMPARE(r.newGroups.first().name, u"editor"_s);
        QCOMPARE(r.newMembers.value(u"browser"_s), (QStringList{ u"brave"_s }));
    }

    void reconcileSkipsNewGroupAlreadyInConfig() {
        const auto old = example();
        const auto m = next();
        const auto r = Generator(m).reconcile(old, withGroups({ { u"editor"_s, { u"micro"_s, u"vim"_s } } }));
        QVERIFY(r.newGroups.isEmpty());
        QCOMPARE(r.removedMembers.size(), 1);
        QCOMPARE(r.removedMembers.value(u"editor"_s), (QStringList{ u"vim"_s }));
    }

    void reconcileOfDefaultsIsEmpty() {
        const auto m = example();
        const Generator g(m);
        const auto r = g.reconcile(m, g.defaults());
        QVERIFY(r.newGroups.isEmpty());
        QVERIFY(r.newMembers.isEmpty());
        QVERIFY(r.removedGroups.isEmpty());
        QVERIFY(r.removedMembers.isEmpty());
    }

    void resolveAddsNewGroupDefaults() {
        const auto old = example();
        const auto m = next();
        const Generator g(m);
        const auto config = withGroups({ { u"aur_helper"_s, { u"paru"_s } }, { u"browser"_s, { u"firefox"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QCOMPARE(resolved.groups.size(), 3);
        QCOMPARE(resolved.groups.value(u"editor"_s), (QSet<QString>{ u"micro"_s }));
    }

    void resolvePicksNewDefaultMembers() {
        const auto old = example();
        const auto m = grown();
        const Generator g(m);
        const auto config = withGroups({ { u"browser"_s, { u"firefox"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QCOMPARE(resolved.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s, u"brave"_s }));
        QVERIFY(!resolved.groups.contains(u"aur_helper"_s));
    }

    void resolveRespectsMax() {
        const auto old = example();
        const auto m = grown();
        const Generator g(m);
        const auto config = withGroups({ { u"aur_helper"_s, { u"paru"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QCOMPARE(resolved.groups.value(u"aur_helper"_s), (QSet<QString>{ u"paru"_s }));
    }

    void resolveDropsRemoved() {
        const auto old = example();
        const auto m = next();
        const Generator g(m);
        const auto config = withGroups({
            { u"aur_helper"_s, { u"paru"_s, u"yay"_s } },
            { u"browser"_s, { u"firefox"_s } },
            { u"legacy"_s, { u"x"_s } },
        });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QVERIFY(!resolved.groups.contains(u"legacy"_s));
        QCOMPARE(resolved.groups.value(u"aur_helper"_s), (QSet<QString>{ u"paru"_s }));
        QCOMPARE(resolved.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s }));
    }

    void resolveReplacesRemovedMemberWithinMax() {
        const auto old =
            parseManifest(u"version = 1\n[[groups]]\nname = \"aur_helper\"\ndefault = [\"yay\"]\nmin = 1\nmax = 1\n"
                          "[[groups.members]]\nname = \"yay\"\n"_s);
        const auto m =
            parseManifest(u"version = 1\n[[groups]]\nname = \"aur_helper\"\ndefault = [\"paru\"]\nmin = 1\nmax = 1\n"
                          "[[groups.members]]\nname = \"paru\"\n"_s);
        const Generator g(m);
        const auto config = withGroups({ { u"aur_helper"_s, { u"yay"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QCOMPARE(resolved.groups.value(u"aur_helper"_s), (QSet<QString>{ u"paru"_s }));
    }

    void resolveLeavesRemovedPickUnreplaced() {
        const auto old = example();
        const auto m =
            parseManifest(u"version = 1\n[[groups]]\nname = \"aur_helper\"\ndefault = [\"yay\"]\nmin = 1\nmax = 1\n"
                          "[[groups.members]]\nname = \"yay\"\n"_s);
        const Generator g(m);
        const auto config = withGroups({ { u"aur_helper"_s, { u"paru"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QVERIFY(resolved.groups.value(u"aur_helper"_s).isEmpty());
        QVERIFY(!g.validate(resolved).ok());
    }

    void resolveSkipsNewDefaultConflictingWithPick() {
        const auto old =
            parseManifest(u"version = 1\n[[groups]]\nname = \"wm\"\n[[groups.members]]\nname = \"hyprland\"\n"_s);
        const auto m = parseManifest(u"version = 1\n[[groups]]\nname = \"wm\"\ndefault = [\"niri\", \"sway\"]\n"
                                     "[[groups.members]]\nname = \"hyprland\"\nconflicts = [\"sway\"]\n"
                                     "[[groups.members]]\nname = \"niri\"\nconflicts = [\"hyprland\"]\n"
                                     "[[groups.members]]\nname = \"sway\"\n"
                                     "[[groups.members]]\nname = \"river\"\n"_s);
        const Generator g(m);
        const auto config = withGroups({ { u"wm"_s, { u"hyprland"_s } } });
        const auto resolved = g.resolve(g.reconcile(old, config), config);
        QCOMPARE(resolved.groups.value(u"wm"_s), (QSet<QString>{ u"hyprland"_s }));
        QVERIFY(g.validate(resolved).ok());
    }

    void resolveEmptyReconcileIsIdentity() {
        const auto m = example();
        const Generator g(m);
        const auto config = g.fromOverrides({ .enable = { u"zen"_s }, .disable = {} });
        QCOMPARE(g.resolve({}, config), config);
    }

    void overridesAreIdempotent() {
        const auto m = example();
        const Generator g(m);
        const auto c = g.fromOverrides({ .enable = { u"zen"_s, u"zen"_s }, .disable = {} });
        QCOMPARE(c.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s, u"zen"_s }));
        QCOMPARE(g.fromOverrides({ .enable = {}, .disable = { u"zen"_s } }), g.defaults());
    }
};

QTEST_GUILESS_MAIN(TestGenerator)
#include "generator_test.moc"

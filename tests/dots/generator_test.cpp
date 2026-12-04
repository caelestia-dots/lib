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

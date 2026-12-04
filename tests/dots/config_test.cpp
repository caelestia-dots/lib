#include <qbytearray.h>
#include <qdir.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <tuple>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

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

Manifest example() {
    return parseManifest(QString::fromUtf8(k_example));
}

constexpr auto k_declaringFirst = R"(
version = 1

[[groups]]
name = "editor"
[[groups.members]]
name = "vim"
conflicts = ["emacs"]
[[groups.members]]
name = "emacs"
)";

Config withGroups(const QHash<QString, QSet<QString>>& groups) {
    Config config;
    config.groups = groups;
    return config;
}

} // namespace

class TestConfig : public QObject {
    Q_OBJECT

private slots:

    void roundTripsJson() {
        const Config c{
            .version = 1,
            .source = { .url = u"https://example.com/x.git"_s, .branch = u"dev"_s },
            .groups = { { u"browser"_s, { u"zen"_s } }, { u"aur_helper"_s, { u"yay"_s } } },
        };
        QCOMPARE(parseConfig(serializeConfig(c)), c);
    }

    void picksAreDedupedAndSortedOnWrite() {
        const auto c = parseConfig(R"({"version": 1, "groups": {"editor": ["zed", "micro", "zed"]}})");
        QCOMPARE(c.groups.value(u"editor"_s), (QSet<QString>{ u"micro"_s, u"zed"_s }));
        QVERIFY(serializeConfig(c).contains("[\n            \"micro\",\n            \"zed\"\n        ]"));
    }

    void missingKeysTakeDefaults() {
        QCOMPARE(parseConfig("{\"version\": 1}"), Config{});
        QCOMPARE(parseConfig("{\"version\": 1, \"source\": {}}"), Config{});
    }

    void malformedJsonThrows() {
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{nope"));
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("[]"));
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{\"version\": \"1\"}"));
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{\"version\": 1.5}"));
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{\"version\": 1, \"groups\": []}"));
        QVERIFY_THROWS_EXCEPTION(
            ConfigError, std::ignore = parseConfig("{\"version\": 1, \"groups\": {\"a\": \"x\"}}"));
        QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{\"version\": 1, \"groups\": {\"a\": [1]}}"));
    }

    void missingFileIsNullopt() {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(!loadConfig(dir.filePath(u"dots.json"_s)).has_value());
    }

    void saveThenLoad() {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"sub/dots.json"_s);
        const auto c = withGroups({ { u"browser"_s, { u"zen"_s } } });
        saveConfig(c, path);
        const auto loaded = loadConfig(path);
        QVERIFY(loaded.has_value());
        QCOMPARE(loaded.value_or(Config{}), c);
    }

    void enabledFollowsGroupsAndDefaults() {
        const auto m = example();
        QCOMPARE(m.enabled(withGroups({ { u"browser"_s, { u"zen"_s } } })), (QStringList{ u"paru"_s, u"zen"_s }));
        QCOMPARE(m.enabled(Config{}), (QStringList{ u"paru"_s, u"firefox"_s }));
        QCOMPARE(m.enabled(withGroups({ { u"browser"_s, {} } })), (QStringList{ u"paru"_s }));
    }

    void validConfigIsOk() {
        const auto v = validate(example(), Config{});
        QVERIFY(v.ok());
        QVERIFY(v.warnings.isEmpty());
    }

    void unsupportedVersionErrors() {
        Config c;
        c.version = 2;
        QVERIFY(!validate(example(), c).ok());
    }

    void unknownMemberWarns() {
        const auto v = validate(example(), withGroups({ { u"browser"_s, { u"chrome"_s } } }));
        QVERIFY(v.ok());
        QCOMPARE(v.warnings.size(), 1);
        QCOMPARE(v.warnings.first(), u"group browser: unknown member chrome"_s);
    }

    void unknownGroupWarns() {
        const auto v = validate(example(), withGroups({ { u"nope"_s, { u"a"_s } } }));
        QVERIFY(v.ok());
        QCOMPARE(v.warnings, (QStringList{ u"unknown group nope"_s }));
    }

    void cardinalityErrors() {
        const auto m = example();
        QVERIFY(!validate(m, withGroups({ { u"aur_helper"_s, {} } })).ok());
        QVERIFY(!validate(m, withGroups({ { u"aur_helper"_s, { u"paru"_s, u"yay"_s } } })).ok());
        QVERIFY(!validate(m, withGroups({ { u"aur_helper"_s, { u"nope"_s } } })).ok());
        QVERIFY(validate(m, withGroups({ { u"browser"_s, { u"zen"_s, u"firefox"_s } } })).errors.size() == 1);
    }

    void conflictIsSymmetric() {
        const auto m = example();
        const auto v = validate(m, withGroups({ { u"browser"_s, { u"firefox"_s, u"zen"_s } } }));
        QCOMPARE(v.errors.size(), 1);
        QVERIFY(v.errors.first().contains(u"zen"_s));
        QVERIFY(v.errors.first().contains(u"firefox"_s));
    }

    void conflictIsSymmetricWhenDeclarerIsFirst() {
        const auto m = parseManifest(QString::fromUtf8(k_declaringFirst));
        const auto v = validate(m, withGroups({ { u"editor"_s, { u"vim"_s, u"emacs"_s } } }));
        QCOMPARE(v.errors.size(), 1);
        QVERIFY(v.errors.first().contains(u"vim"_s));
        QVERIFY(v.errors.first().contains(u"emacs"_s));
    }

    void loneConflictDeclarerIsOk() {
        const auto v = validate(example(), withGroups({ { u"browser"_s, { u"zen"_s } } }));
        QVERIFY(v.ok());
        QVERIFY(v.errors.isEmpty());
    }

    void enabledIgnoresNonMemberPicks() {
        const auto m = example();
        QCOMPARE(m.enabled(withGroups({ { u"browser"_s, { u"chrome"_s, u"zen"_s } } })),
            (QStringList{ u"paru"_s, u"zen"_s }));
    }

    void emptyObjectThrows() { QVERIFY_THROWS_EXCEPTION(ConfigError, std::ignore = parseConfig("{}")); }
};

QTEST_GUILESS_MAIN(TestConfig)
#include "config_test.moc"

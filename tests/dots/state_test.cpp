#include <qbytearray.h>
#include <qdir.h>
#include <qfile.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <tuple>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/legacy.hpp"
#include "caelestia/dots/manifest.hpp"
#include "caelestia/dots/state.hpp"
#include "caelestia/packages/packages.hpp"

using namespace caelestia::dots;
using caelestia::packages::Package;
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

[[groups]]
name = "editor"
default = ["micro"]
[[groups.members]]
name = "nvim"
[[groups.members]]
name = "micro"

[[groups]]
name = "shell"
default = ["fish"]
[[groups.members]]
name = "fish"
)";

Package named(const QString& name) {
    return Package{ .name = name, .version = {}, .source = {} };
}

void write(const QString& path, const QByteArray& data) {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

constexpr auto k_legacyState = R"({
    "aur_helper": "yay",
    "applied_rev": null,
    "enabled_components": ["firefox", "nvim", "discord"],
    "packages": {"awk": "gawk"},
    "local_packages": {"p/x": ["x"]},
    "deployed_files": {"/abs/dest": "rel/src"}
})";

} // namespace

class TestState : public QObject {
    Q_OBJECT

private slots:

    void roundTripsState() {
        const State s{
            .version = 1,
            .appliedRev = u"abc123"_s,
            .packages = { { u"awk"_s, { Package{ .name = u"gawk"_s, .version = u"5"_s, .source = u"core"_s } } } },
            .deployedFiles = { { u"/a"_s, u"b"_s } },
            .enabled = { u"a"_s },
        };
        QCOMPARE(parseState(serializeState(s)), s);
    }

    void enabledRoundTrips() {
        State s;
        s.enabled = { u"a"_s, u"b"_s };
        QCOMPARE(parseState(serializeState(s)).enabled, (QStringList{ u"a"_s, u"b"_s }));
    }

    void missingEnabledIsEmpty() { QVERIFY(parseState(R"({"version": 1})").enabled.isEmpty()); }

    void missingAndMalformedAreDefault() {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"state.json"_s);
        QCOMPARE(loadState(path), State{});

        write(path, "not json");
        QCOMPARE(loadState(path), State{});
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState("not json"));
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState(R"({"packages": 3})"));
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState(R"({"packages": {"a": 1}})"));
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState(R"({"packages": {"a": [1]}})"));
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState(R"({"deployedFiles": {"a": 1}})"));
        QVERIFY_THROWS_EXCEPTION(StateError, std::ignore = parseState(R"({"version": 1.5})"));
        QCOMPARE(parseState("{}"), State{});
    }

    void savesAndLoads() {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto path = dir.filePath(u"sub/state.json"_s);
        State s;
        s.appliedRev = u"r"_s;
        saveState(s, path);
        QCOMPARE(loadState(path), s);
    }

    void detectsLegacyState() {
        const QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto statePath = dir.filePath(u"state.json"_s);
        const auto cliPath = dir.filePath(u"cli.json"_s);
        const auto configPath = dir.filePath(u"dots.json"_s);

        QVERIFY(!legacy::detectState(statePath, cliPath, configPath));

        write(statePath, k_legacyState);
        write(cliPath, R"({"dots": {"url": "u", "branch": "b"}})");
        const auto install = legacy::detectState(statePath, cliPath, configPath);
        QVERIFY(install.has_value());
        const auto source = install.has_value() ? install->source : SourceSpec{};
        QCOMPARE(source, (SourceSpec{ .url = u"u"_s, .branch = u"b"_s }));

        write(configPath, "{}");
        QVERIFY(!legacy::detectState(statePath, cliPath, configPath));
        QFile::remove(configPath);

        write(statePath, R"({"version": 1})");
        QVERIFY(!legacy::detectState(statePath, cliPath, configPath));
    }

    void migratesConfigAndState() {
        const legacy::Install install{ .state = k_legacyState, .source = { .url = u"u"_s, .branch = u"b"_s } };

        const auto config = legacy::migrateConfig(install, parseManifest(QString::fromUtf8(k_example)));
        QCOMPARE(config.source, install.source);
        QCOMPARE(config.groups.size(), 4);
        QVERIFY(config.groups.contains(u"shell"_s));
        QVERIFY(config.groups.value(u"shell"_s).isEmpty());
        QCOMPARE(config.groups.value(u"aur_helper"_s), (QSet<QString>{ u"yay"_s }));
        QCOMPARE(config.groups.value(u"browser"_s), (QSet<QString>{ u"firefox"_s }));
        QCOMPARE(config.groups.value(u"editor"_s), (QSet<QString>{ u"nvim"_s }));

        const auto state = legacy::migrateState(install);
        QVERIFY(state.appliedRev.isEmpty());
        QCOMPARE(state.packages.size(), 2);
        QCOMPARE(state.packages.value(u"awk"_s), (QList<Package>{ named(u"gawk"_s) }));
        QCOMPARE(state.packages.value(u"local:p/x"_s), (QList<Package>{ named(u"x"_s) }));
        QCOMPARE(state.deployedFiles.value(u"/abs/dest"_s), u"rel/src"_s);
        QCOMPARE(state.enabled, (QStringList{ u"discord"_s, u"firefox"_s, u"nvim"_s, u"yay"_s }));
    }

    void aurHelperDefaultsToParuAndIgnoresEnabledHelper() {
        const auto manifest = parseManifest(QString::fromUtf8(k_example));
        const legacy::Install missing{ .state = R"({"enabled_components": []})", .source = {} };
        QCOMPARE(legacy::migrateConfig(missing, manifest).groups.value(u"aur_helper"_s), (QSet<QString>{ u"paru"_s }));

        const QByteArray enabledJson = R"({"aur_helper": "yay", "enabled_components": ["paru"]})";
        const legacy::Install enabledHelper{ .state = enabledJson, .source = {} };
        QCOMPARE(
            legacy::migrateConfig(enabledHelper, manifest).groups.value(u"aur_helper"_s), (QSet<QString>{ u"yay"_s }));

        const QByteArray listedJson = R"({"aur_helper": "yay", "enabled_components": ["yay", "nvim"]})";
        const legacy::Install listedHelper{ .state = listedJson, .source = {} };
        QCOMPARE(legacy::migrateState(listedHelper).enabled, (QStringList{ u"nvim"_s, u"yay"_s }));
    }

    void skipsNonStringLegacyEntries() {
        const QByteArray json = R"({"packages": {"a": "b", "c": 1}, "local_packages": {"d": ["e", 2]},
                         "deployed_files": {"/x": "y", "/z": null}})";
        const legacy::Install install{ .state = json, .source = {} };
        const auto state = legacy::migrateState(install);
        QCOMPARE(state.packages.size(), 2);
        QVERIFY(!state.packages.contains(u"c"_s));
        QCOMPARE(state.packages.value(u"local:d"_s), (QList<Package>{ named(u"e"_s) }));
        QCOMPARE(state.deployedFiles.size(), 1);

        const legacy::Install list{ .state = R"({"packages": ["a", 3]})", .source = {} };
        QCOMPARE(legacy::migrateState(list).packages.size(), 1);
    }

    void migratesListFormPackages() {
        const legacy::Install install{ .state = R"({"applied_rev": "sha", "packages": ["awk"]})", .source = {} };
        const auto state = legacy::migrateState(install);
        QCOMPARE(state.appliedRev, u"sha"_s);
        QCOMPARE(state.packages.value(u"awk"_s), (QList<Package>{ named(u"awk"_s) }));
    }
};

QTEST_GUILESS_MAIN(TestState)
#include "state_test.moc"

#include <qhash.h>
#include <qlist.h>
#include <qset.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtest.h>

#include <tuple>

#include "caelestia/dots/config.hpp"
#include "caelestia/dots/manifest.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_example = R"(
version = 1

packages = ["caelestia-shell", "caelestia-cli"]

[hooks]
pre_install   = []
post_install  = ["caelestia shell -d >/dev/null"]
pre_update    = []
post_update   = ["caelestia shell -r -d >/dev/null"]
pre_packages  = []
post_packages = []
pre_files     = []
post_files    = []

[[groups]]
name = "aur_helper"
label = "AUR helper"
default = ["paru"]
min = 1
max = 1
[[groups.members]]
name = "paru"
packages = ["paru"]
[[groups.members]]
name = "yay"
packages = ["yay"]

[[groups]]
name = "browser"
default = ["firefox"]
min = 0
max = 0
[[groups.members]]
name = "firefox"
packages = ["firefox", "local:packages/caelestia-firefox-theme"]
conflicts = []
hooks.post_packages = ["bash $CAELESTIA_DOTS/firefox/init_firefox.sh"]
[[groups.members.entries]]
src = "firefox/userChrome.css"
dest = "$HOME/.mozilla/firefox/*.default*/chrome/userChrome.css"
[[groups.members]]
name = "zen"
packages = ["zen-browser-bin", "firefox"]
hooks.post_packages = ["echo zen"]
)";

QString withBody(const QString& body) {
    return u"version = 1\n"_s + body;
}

constexpr auto k_apps = R"(
[[groups]]
name = "browser"
app = "browser"
default = ["a"]
[[groups.members]]
name = "a"
exec = ["ax"]
[[groups.members]]
name = "b"
exec = ["bx", "--new"]
[[groups.members]]
name = "c"

[[groups]]
name = "plain"
default = ["p"]
[[groups.members]]
name = "p"
exec = ["px"]
)";

Manifest appManifest() {
    return parseManifest(withBody(QString::fromUtf8(k_apps)));
}

Config picks(const QSet<QString>& browser) {
    Config config;
    config.groups.insert(u"browser"_s, browser);
    return config;
}

} // namespace

class TestManifest : public QObject {
    Q_OBJECT

private slots:

    void parsesFullExample() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        QCOMPARE(m.packages, (QStringList{ u"caelestia-shell"_s, u"caelestia-cli"_s }));
        QCOMPARE(m.hooks.postInstall.size(), 1);
        QCOMPARE(m.groups.size(), 2);
        QCOMPARE(m.group(u"browser"_s)->max, 0);
        QCOMPARE(m.component(u"firefox"_s)->hooks.postPackages.size(), 1);
        QCOMPARE(m.component(u"firefox"_s)->entries.first().dest,
            u"$HOME/.mozilla/firefox/*.default*/chrome/userChrome.css"_s);
        QCOMPARE(m.groupOf(u"paru"_s)->name, u"aur_helper"_s);
        const auto all = m.components();
        QStringList names;
        for (const auto* comp : all)
            names << comp->name;
        QCOMPARE(names, (QStringList{ u"paru"_s, u"yay"_s, u"firefox"_s, u"zen"_s }));
        QVERIFY(m.groupOf(u"nope"_s) == nullptr);
    }

    void parsesGroupLabel() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        QCOMPARE(m.group(u"aur_helper"_s)->label, u"AUR helper"_s);
        QCOMPARE(m.group(u"aur_helper"_s)->displayName(), u"AUR helper"_s);
    }

    void displayNameFallsBackToName() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        QVERIFY(m.group(u"browser"_s)->label.isEmpty());
        QCOMPARE(m.group(u"browser"_s)->displayName(), u"browser"_s);
        const auto empty = parseManifest(withBody(u"[[groups]]\nname = \"g\"\nlabel = \"\"\n"_s));
        QCOMPARE(empty.group(u"g"_s)->displayName(), u"g"_s);
    }

    void rejectsNonStringLabel() {
        QVERIFY_THROWS_EXCEPTION(
            ManifestError, std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\nlabel = 1\n"_s)));
    }

    void rejectsMissingVersion() {
        QVERIFY_THROWS_EXCEPTION(ManifestError, std::ignore = parseManifest(u"packages = []\n"_s));
    }

    void rejectsNewerVersion() {
        try {
            std::ignore = parseManifest(u"version = 2\n"_s);
            QFAIL("expected ManifestError");
        } catch (const ManifestError& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"update"_s));
        }
    }

    void rejectsLegacyShape() {
        try {
            std::ignore = parseManifest(withBody(u"post_install = [\"x\"]\n"_s));
            QFAIL("expected ManifestError");
        } catch (const ManifestError& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"[hooks]"_s));
        }
        try {
            std::ignore = parseManifest(withBody(u"[[components]]\nname = \"a\"\n"_s));
            QFAIL("expected ManifestError");
        } catch (const ManifestError& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"[[groups.members]]"_s));
        }
    }

    void rejectsUnknownKey() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore =
                parseManifest(withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\nfoo = 1\n"_s)));
        QVERIFY_THROWS_EXCEPTION(
            ManifestError, std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\nmembers = [\"a\"]\n"_s)));
    }

    void rejectsUnknownHookKey() {
        try {
            std::ignore = parseManifest(withBody(u"[hooks]\nbogus_hook = []\n"_s));
            QFAIL("expected ManifestError");
        } catch (const ManifestError& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"bogus_hook"_s));
        }
    }

    void rejectsUnknownTopLevelKey() {
        try {
            std::ignore = parseManifest(withBody(u"bogus_key = 1\n"_s));
            QFAIL("expected ManifestError");
        } catch (const ManifestError& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"bogus_key"_s));
        }
    }

    void rejectsDuplicateMemberNames() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g1\"\n[[groups.members]]\nname = \"a\"\n"
                                                 "[[groups]]\nname = \"g2\"\n[[groups.members]]\nname = \"a\"\n"_s)));
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\n"
                                                 "[[groups.members]]\nname = \"a\"\n"_s)));
    }

    void rejectsUnknownDefault() {
        QVERIFY_THROWS_EXCEPTION(
            ManifestError, std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\ndefault = [\"nope\"]\n"
                                                                "[[groups.members]]\nname = \"a\"\n"_s)));
    }

    void rejectsAurHelperMinZero() {
        QVERIFY_THROWS_EXCEPTION(
            ManifestError, std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"aur_helper\"\n"
                                                                "[[groups.members]]\nname = \"a\"\n"_s)));
    }

    void rejectsBadBounds() {
        const auto body = u"[[groups]]\nname = \"g\"\n%1\n[[groups.members]]\nname = \"a\"\n"_s;
        QVERIFY_THROWS_EXCEPTION(ManifestError, std::ignore = parseManifest(withBody(body.arg(u"min = -1"_s))));
        QVERIFY_THROWS_EXCEPTION(ManifestError, std::ignore = parseManifest(withBody(body.arg(u"max = -1"_s))));
        QVERIFY_THROWS_EXCEPTION(ManifestError, std::ignore = parseManifest(withBody(body.arg(u"min = 2\nmax = 1"_s))));
    }

    void rejectsDuplicateGroups() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\n[[groups]]\nname = \"g\"\n"_s)));
    }

    void packagesForDedupesAndSkipsHelpers() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        const QStringList enabled{ u"zen"_s, u"firefox"_s, u"paru"_s };
        QCOMPARE(m.packagesFor(enabled), (QStringList{ u"caelestia-shell"_s, u"caelestia-cli"_s, u"firefox"_s,
                                             u"local:packages/caelestia-firefox-theme"_s, u"zen-browser-bin"_s }));
        QCOMPARE(m.aurHelpersFor(enabled), (QStringList{ u"paru"_s }));
    }

    void hooksForMergesGlobalThenComponents() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        const auto hooks = m.hooksFor({ u"zen"_s, u"firefox"_s });
        QCOMPARE(hooks.postInstall, (QStringList{ u"caelestia shell -d >/dev/null"_s }));
        QCOMPARE(hooks.postPackages, (QStringList{ u"bash $CAELESTIA_DOTS/firefox/init_firefox.sh"_s, u"echo zen"_s }));
    }

    void parsesComponentTransitions() {
        const auto m = parseManifest(withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\n"
                                              "hooks.pre_enable = [\"a\"]\nhooks.post_disable = [\"b\"]\n"
                                              "hooks.post_files = [\"c\"]\n"_s));
        const auto* comp = m.component(u"a"_s);
        QCOMPARE(comp->transitions.preEnable, (QStringList{ u"a"_s }));
        QCOMPARE(comp->transitions.postDisable, (QStringList{ u"b"_s }));
        QVERIFY(comp->transitions.postEnable.isEmpty());
        QCOMPARE(comp->hooks.postFiles, (QStringList{ u"c"_s }));
    }

    void rejectsTopLevelTransition() {
        QVERIFY_THROWS_EXCEPTION(ManifestError, std::ignore = parseManifest(withBody(u"[hooks]\npre_enable = []\n"_s)));
    }

    void transitionsForFollowsManifestOrder() {
        const auto m = parseManifest(withBody(u"[[groups]]\nname = \"g\"\n"
                                              "[[groups.members]]\nname = \"a\"\nhooks.pre_enable = [\"a\"]\n"
                                              "[[groups.members]]\nname = \"b\"\nhooks.pre_enable = [\"b\"]\n"
                                              "[[groups.members]]\nname = \"c\"\nhooks.pre_enable = [\"c\"]\n"_s));
        const auto t = m.transitionsFor({ u"c"_s, u"a"_s });
        QCOMPARE(t.preEnable, (QStringList{ u"a"_s, u"c"_s }));
        QVERIFY(t.postEnable.isEmpty());
    }

    void entriesForListsEnabledOnly() {
        const auto m = parseManifest(QString::fromUtf8(k_example));
        QCOMPARE(m.entriesFor({ u"firefox"_s }).size(), 1);
        QVERIFY(m.entriesFor({ u"zen"_s }).isEmpty());
    }

    void parsesExec() {
        const auto m = parseManifest(
            withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\nexec = [\"a\", \"-x\"]\n"
                     "[[groups.members]]\nname = \"b\"\n"_s));
        QCOMPARE(m.component(u"a"_s)->exec, (QStringList{ u"a"_s, u"-x"_s }));
        QVERIFY(m.component(u"b"_s)->exec.isEmpty());
    }

    void rejectsEmptyExec() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore =
                parseManifest(withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\nexec = []\n"_s)));
    }

    void rejectsNonStringExec() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore = parseManifest(
                withBody(u"[[groups]]\nname = \"g\"\n[[groups.members]]\nname = \"a\"\nexec = \"a\"\n"_s)));
    }

    void parsesApp() {
        const auto m = parseManifest(withBody(u"[[groups]]\nname = \"g\"\napp = \"terminal\"\n"_s));
        QCOMPARE(m.group(u"g"_s)->app, u"terminal"_s);
        QVERIFY(parseManifest(withBody(u"[[groups]]\nname = \"g\"\n"_s)).group(u"g"_s)->app.isEmpty());
    }

    void rejectsEmptyApp() {
        QVERIFY_THROWS_EXCEPTION(
            ManifestError, std::ignore = parseManifest(withBody(u"[[groups]]\nname = \"g\"\napp = \"\"\n"_s)));
    }

    void rejectsDuplicateApp() {
        QVERIFY_THROWS_EXCEPTION(ManifestError,
            std::ignore = parseManifest(
                withBody(u"[[groups]]\nname = \"g\"\napp = \"x\"\n[[groups]]\nname = \"h\"\napp = \"x\"\n"_s)));
    }

    void appDefaultsUnsetUsesFirstPickedExec() {
        const auto m = appManifest();
        const auto out = m.appDefaults(picks({ u"b"_s, u"c"_s }), {});
        QCOMPARE(out.size(), 1);
        QCOMPARE(out.value(u"browser"_s), (QStringList{ u"bx"_s, u"--new"_s }));
    }

    void appDefaultsKeepsPickedMember() {
        const auto m = appManifest();
        QVERIFY(m.appDefaults(picks({ u"a"_s, u"b"_s }), { { u"browser"_s, { u"bx"_s, u"--new"_s } } }).isEmpty());
    }

    void appDefaultsReplacesUnpickedMember() {
        const auto m = appManifest();
        const auto out = m.appDefaults(picks({ u"b"_s }), { { u"browser"_s, { u"ax"_s } } });
        QCOMPARE(out.value(u"browser"_s), (QStringList{ u"bx"_s, u"--new"_s }));
    }

    void appDefaultsKeepsUnmanaged() {
        const auto m = appManifest();
        QVERIFY(m.appDefaults(picks({ u"a"_s }), { { u"browser"_s, { u"custom"_s } } }).isEmpty());
    }

    void appDefaultsNoPickedExec() {
        const auto m = appManifest();
        QVERIFY(m.appDefaults(picks({ u"c"_s }), {}).isEmpty());
        QVERIFY(m.appDefaults(picks({}), { { u"browser"_s, { u"ax"_s } } }).isEmpty());
    }

    void appDefaultsIgnoresGroupWithoutApp() {
        const auto m = appManifest();
        QVERIFY(!m.appDefaults(picks({ u"a"_s }), {}).contains(u"plain"_s));
        QCOMPARE(m.appDefaults(picks({ u"a"_s }), {}).size(), 1);
    }

    void appDefaultsFallsBackToGroupDefaults() {
        const auto m = appManifest();
        QCOMPARE(m.appDefaults(Config{}, {}).value(u"browser"_s), (QStringList{ u"ax"_s }));
    }
};

QTEST_GUILESS_MAIN(TestManifest)
#include "manifest_test.moc"

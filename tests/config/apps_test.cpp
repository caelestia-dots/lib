#include <qjsonarray.h>
#include <qjsonobject.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include "caelestia/config/config.hpp"
#include "common.hpp"

using namespace caelestia::config;
using Qt::StringLiterals::operator""_s;

class TestConfigApps : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;

    static QJsonObject writtenApps() { return readJson(Config::configPath()).value(u"apps"_s).toObject(); }

private slots:

    void initTestCase() {
        QVERIFY(m_root.isValid());
        qputenv("XDG_CONFIG_HOME", m_root.path().toUtf8());
    }

    void defaultsWhenUnset() {
        const auto& apps = Config::instance().apps();
        QVERIFY(Config::instance().root().isEmpty());
        QCOMPARE(apps.terminal(), ConfigApps::defaultTerminal());
        QCOMPARE(apps.browser(), ConfigApps::defaultBrowser());
        QCOMPARE(apps.editor(), ConfigApps::defaultEditor());
        QCOMPARE(apps.fileExplorer(), ConfigApps::defaultFileExplorer());
        QCOMPARE(apps.audioSettings(), ConfigApps::defaultAudioSettings());
        QCOMPARE(apps.shell(), ConfigApps::defaultShell());
    }

    void defaultValues() {
        QCOMPARE(ConfigApps::defaultTerminal(), (QStringList{ u"foot"_s }));
        QCOMPARE(ConfigApps::defaultBrowser(), (QStringList{ u"firefox"_s }));
        QCOMPARE(ConfigApps::defaultEditor(), (QStringList{ u"codium"_s }));
        QCOMPARE(ConfigApps::defaultFileExplorer(), (QStringList{ u"thunar"_s }));
        QCOMPARE(ConfigApps::defaultAudioSettings(), (QStringList{ u"pwvucontrol"_s }));
        QCOMPARE(ConfigApps::defaultShell(), (QStringList{ u"fish"_s }));
    }

    void readsConfiguredArrays() {
        auto& config = Config::instance();
        writeFile(Config::configPath(), R"({"apps":{
            "terminal":["kitty","-e"],"browser":["zen"],"editor":["nvim"],
            "fileExplorer":["nautilus"],"audioSettings":["pavucontrol"],"shell":["zsh","-l"]}})");
        config.reload();

        const auto& apps = config.apps();
        QCOMPARE(apps.terminal(), (QStringList{ u"kitty"_s, u"-e"_s }));
        QCOMPARE(apps.browser(), (QStringList{ u"zen"_s }));
        QCOMPARE(apps.editor(), (QStringList{ u"nvim"_s }));
        QCOMPARE(apps.fileExplorer(), (QStringList{ u"nautilus"_s }));
        QCOMPARE(apps.audioSettings(), (QStringList{ u"pavucontrol"_s }));
        QCOMPARE(apps.shell(), (QStringList{ u"zsh"_s, u"-l"_s }));
    }

    void stringIsReadAsOneElementList() {
        auto& config = Config::instance();
        writeFile(Config::configPath(), R"({"apps":{"terminal":"kitty"}})");
        config.reload();
        QCOMPARE(config.apps().terminal(), (QStringList{ u"kitty"_s }));
    }

    void emptyOrInvalidFallsBackToDefault() {
        auto& config = Config::instance();
        writeFile(Config::configPath(),
            R"({"apps":{"terminal":"","browser":42,"editor":null,"fileExplorer":{},"audioSettings":[],"shell":[1,null]}})");
        config.reload();

        const auto& apps = config.apps();
        QCOMPARE(apps.terminal(), ConfigApps::defaultTerminal());
        QCOMPARE(apps.browser(), ConfigApps::defaultBrowser());
        QCOMPARE(apps.editor(), ConfigApps::defaultEditor());
        QCOMPARE(apps.fileExplorer(), ConfigApps::defaultFileExplorer());
        QCOMPARE(apps.audioSettings(), ConfigApps::defaultAudioSettings());
        QCOMPARE(apps.shell(), ConfigApps::defaultShell());
    }

    void settersUpdateAndPersist() {
        auto& config = Config::instance();
        config.reload();
        const auto& apps = config.apps();

        apps.setTerminal({ u"alacritty"_s, u"-e"_s });
        apps.setBrowser({ u"chromium"_s });
        apps.setEditor({ u"helix"_s });
        apps.setFileExplorer({ u"dolphin"_s });
        apps.setAudioSettings({ u"qpwgraph"_s });
        apps.setShell({ u"bash"_s, u"-l"_s });

        QCOMPARE(apps.terminal(), (QStringList{ u"alacritty"_s, u"-e"_s }));
        QCOMPARE(apps.browser(), (QStringList{ u"chromium"_s }));
        QCOMPARE(apps.editor(), (QStringList{ u"helix"_s }));
        QCOMPARE(apps.fileExplorer(), (QStringList{ u"dolphin"_s }));
        QCOMPARE(apps.audioSettings(), (QStringList{ u"qpwgraph"_s }));
        QCOMPARE(apps.shell(), (QStringList{ u"bash"_s, u"-l"_s }));

        const auto written = writtenApps();
        QCOMPARE(written[u"terminal"_s].toArray(), QJsonArray::fromStringList({ u"alacritty"_s, u"-e"_s }));
        QCOMPARE(written[u"browser"_s].toArray(), QJsonArray::fromStringList({ u"chromium"_s }));
        QCOMPARE(written[u"editor"_s].toArray(), QJsonArray::fromStringList({ u"helix"_s }));
        QCOMPARE(written[u"fileExplorer"_s].toArray(), QJsonArray::fromStringList({ u"dolphin"_s }));
        QCOMPARE(written[u"audioSettings"_s].toArray(), QJsonArray::fromStringList({ u"qpwgraph"_s }));
        QCOMPARE(written[u"shell"_s].toArray(), QJsonArray::fromStringList({ u"bash"_s, u"-l"_s }));
    }

    void settersPreserveOtherKeys() {
        auto& config = Config::instance();
        writeFile(Config::configPath(), R"({"apps":{"browser":"zen"},"other":1})");
        config.reload();

        config.apps().setTerminal({ u"kitty"_s });
        QCOMPARE(config.apps().browser(), (QStringList{ u"zen"_s }));
        QCOMPARE(config.value(u"other").toInt(), 1);
        QCOMPARE(writtenApps().value(u"browser"_s).toString(), u"zen"_s);
    }

    void settingEmptyRevertsToDefault() {
        const auto& apps = Config::instance().apps();
        apps.setTerminal({});
        QCOMPARE(apps.terminal(), ConfigApps::defaultTerminal());
        QVERIFY(writtenApps().value(u"terminal"_s).toArray().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestConfigApps)

#include "apps_test.moc"

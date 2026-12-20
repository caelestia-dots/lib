#include <qjsonobject.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include "caelestia/config/config.hpp"
#include "common.hpp"

using namespace caelestia::config;
using Qt::StringLiterals::operator""_s;

class TestConfigScheme : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;

    static QJsonObject writtenScheme() { return readJson(Config::configPath()).value(u"scheme"_s).toObject(); }

private slots:

    void initTestCase() {
        QVERIFY(m_root.isValid());
        qputenv("XDG_CONFIG_HOME", m_root.path().toUtf8());
    }

    void defaultsWhenUnset() {
        QVERIFY(Config::instance().root().isEmpty());
        const auto smart = Config::instance().scheme().smart();
        QVERIFY(smart.mode);
        QVERIFY(smart.flavour);
    }

    void readsConfiguredValues() {
        auto& config = Config::instance();
        writeFile(Config::configPath(), R"({"scheme":{"smart":{"mode":false}}})");
        config.reload();

        const auto smart = config.scheme().smart();
        QVERIFY(!smart.mode);
        QVERIFY(smart.flavour);
    }

    void settersPersist() {
        auto& config = Config::instance();
        config.reload();
        config.scheme().setSmart({ .mode = true, .flavour = false });

        const auto smart = config.scheme().smart();
        QVERIFY(smart.mode);
        QVERIFY(!smart.flavour);

        const auto written = writtenScheme().value(u"smart"_s).toObject();
        QCOMPARE(written[u"mode"_s].toBool(), true);
        QCOMPARE(written[u"flavour"_s].toBool(), false);
    }
};

QTEST_GUILESS_MAIN(TestConfigScheme)

#include "scheme_test.moc"

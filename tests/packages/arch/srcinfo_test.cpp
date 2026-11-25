#include <qdir.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

#include <stdexcept>
#include <tuple>

#include "common.hpp"
#include "srcinfo.hpp"

using namespace caelestia::packages;
using Qt::StringLiterals::operator""_s;

class TestSrcInfo : public QObject {
    Q_OBJECT

private slots:

    void parsesNamesVersionAndDepends() {
        const auto info =
            parseSrcInfo(u"pkgbase = foo\n\tpkgver = 1.2\n\tpkgrel = 3\n\tepoch = 2\n\tdepends = a\n\tdepends = b\n"
                         "pkgname = foo\npkgname = foo-extra\n"_s);
        QCOMPARE(info.names, (QStringList{ u"foo"_s, u"foo-extra"_s }));
        QCOMPARE(info.version, u"2:1.2-3"_s);
        QCOMPARE(info.depends, (QStringList{ u"a"_s, u"b"_s }));
    }

    void missingVersionIsEmpty() {
        const auto info = parseSrcInfo(u"pkgbase = foo\n\tpkgver = 1.2\npkgname = foo\n"_s);
        QCOMPARE(info.names, (QStringList{ u"foo"_s }));
        QVERIFY(info.version.isEmpty());
    }

    void hungMakepkgTimesOut() {
        const QTemporaryDir root;
        QVERIFY(root.isValid());
        const auto script = root.filePath(u"bin/makepkg"_s);
        writeFile(script, "#!/bin/sh\nexec sleep 30\n");
        QVERIFY(::chmod(script.toUtf8().constData(), 0755) == 0);
        qputenv("PATH", (root.filePath(u"bin"_s) + u':' + qEnvironmentVariable("PATH")).toUtf8());

        try {
            std::ignore = readSrcInfo(root.path(), 200);
            QFAIL("expected a timeout");
        } catch (const std::runtime_error& e) {
            QVERIFY(QString::fromUtf8(e.what()).contains(u"Timed out"_s));
            QVERIFY(QString::fromUtf8(e.what()).contains(root.path()));
        }
    }
};

QTEST_GUILESS_MAIN(TestSrcInfo)
#include "srcinfo_test.moc"

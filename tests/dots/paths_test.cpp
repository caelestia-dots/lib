#include <qdir.h>
#include <qfile.h>
#include <qprocess.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include "caelestia/dots/paths.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

class TestPaths : public QObject {
    Q_OBJECT

private slots:

    void expandsEnvAndTilde() {
        QProcessEnvironment env;
        env.insert(u"HOME"_s, u"/h"_s);
        QCOMPARE(expandPath(u"~/x"_s, env), u"/h/x"_s);
        QCOMPARE(expandPath(u"~"_s, env), u"/h"_s);
        QCOMPARE(expandPath(u"$XDG_CONFIG_HOME/foo"_s, env), u"/h/.config/foo"_s);
        QCOMPARE(expandPath(u"${XDG_DATA_HOME}/y"_s, env), u"/h/.local/share/y"_s);
        QCOMPARE(expandPath(u"$XDG_STATE_HOME"_s, env), u"/h/.local/state"_s);
        QCOMPARE(expandPath(u"$XDG_CACHE_HOME"_s, env), u"/h/.cache"_s);
    }

    void envOverridesXdgDefault() {
        QProcessEnvironment env;
        env.insert(u"HOME"_s, u"/h"_s);
        env.insert(u"XDG_CONFIG_HOME"_s, u"/c"_s);
        QCOMPARE(expandPath(u"$XDG_CONFIG_HOME/a"_s, env), u"/c/a"_s);
    }

    void unknownVarIsKeptVerbatim() {
        QProcessEnvironment env;
        env.insert(u"HOME"_s, u"/h"_s);
        QCOMPARE(expandPath(u"$NOPE/x"_s, env), u"$NOPE/x"_s);
        QCOMPARE(expandPath(u"${NOPE}/x"_s, env), u"${NOPE}/x"_s);
    }

    void malformedDollarsAreKept() {
        QProcessEnvironment env;
        env.insert(u"HOME"_s, u"/h"_s);
        QCOMPARE(expandPath(u"${}/x"_s, env), u"${}/x"_s);
        QCOMPARE(expandPath(u"a$"_s, env), u"a$"_s);
        QCOMPARE(expandPath(u"$$"_s, env), u"$$"_s);
    }

    void noGlobReturnsSingle() {
        QProcessEnvironment env;
        env.insert(u"HOME"_s, u"/h"_s);
        QCOMPARE(expandDests(u"~/nope/x"_s, env), QStringList{ u"/h/nope/x"_s });
    }

    void globMatchesDirsWithTail() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath(u"a/chrome"_s));
        QVERIFY(QDir(tmp.path()).mkpath(u".h/chrome"_s));
        QFile file(tmp.filePath(u"b"_s));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();

        const QProcessEnvironment env;
        const auto root = tmp.path();
        QCOMPARE(expandDests(root + u"/*/chrome/x"_s, env), QStringList{ root + u"/a/chrome/x"_s });
        QCOMPARE(expandDests(root + u"/*"_s, env), (QStringList{ root + u"/a"_s, root + u"/b"_s }));
        QCOMPARE(expandDests(root + u"/.*/chrome"_s, env), QStringList{ root + u"/.h/chrome"_s });
        QCOMPARE(expandDests(root + u"/[ab]/chrome"_s, env), QStringList{ root + u"/a/chrome"_s });
    }

    void globIsCaseSensitive() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath(u"Abc"_s));
        QVERIFY(QDir(tmp.path()).mkpath(u"abd"_s));
        const QProcessEnvironment env;
        QCOMPARE(expandDests(tmp.path() + u"/a*"_s, env), QStringList{ tmp.path() + u"/abd"_s });
    }

    void globKeepsBrokenSymlinks() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QFile::link(tmp.filePath(u"missing"_s), tmp.filePath(u"dangling"_s)));
        const QProcessEnvironment env;
        QCOMPARE(expandDests(tmp.path() + u"/dang*"_s, env), QStringList{ tmp.path() + u"/dangling"_s });
    }

    void globSortsByCodepoint() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath(u"B"_s));
        QVERIFY(QDir(tmp.path()).mkpath(u"a"_s));
        const QProcessEnvironment env;
        QCOMPARE(expandDests(tmp.path() + u"/*"_s, env), (QStringList{ tmp.path() + u"/B"_s, tmp.path() + u"/a"_s }));
    }

    void relativeGlobStaysRelative() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        QVERIFY(QDir(tmp.path()).mkpath(u"zq1"_s));
        const QProcessEnvironment env;
        const QDir previous = QDir::current();
        QVERIFY(QDir::setCurrent(tmp.path()));
        const auto result = expandDests(u"zq*"_s, env);
        QVERIFY(QDir::setCurrent(previous.path()));
        QCOMPARE(result, QStringList{ u"zq1"_s });
    }

    void globMatchesNothingIsEmpty() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QProcessEnvironment env;
        QVERIFY(expandDests(tmp.path() + u"/*/x"_s, env).isEmpty());
        QVERIFY(expandDests(tmp.path() + u"/zz*"_s, env).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPaths)
#include "paths_test.moc"

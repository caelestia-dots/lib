#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include "common.hpp"
#include "deployer.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

class TestDeployer : public QObject {
    Q_OBJECT

private slots:

    void placeFileReplaces() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/a/run.sh"_s);
        const QString dest = tmp.filePath(u"out/run.sh"_s);
        const QString messyDest = tmp.path() + u"//out/./run.sh"_s;
        writeFile(src, "new");
        writeFile(dest, "old");
        QVERIFY(QFile::setPermissions(src, QFile::permissions(src) | QFileDevice::ExeOwner));

        Deployer::placeFile(src, messyDest);

        QCOMPARE(readFile(dest), u"new"_s);
        QVERIFY(QFile::permissions(dest) & QFileDevice::ExeOwner);
        QCOMPARE(QDir(tmp.filePath(u"out"_s)).entryList(QDir::Files).size(), 1);
    }

    void placeFileReplacesDirAtDest() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/f"_s);
        const QString dest = tmp.filePath(u"out/f"_s);
        writeFile(src, "x");
        writeFile(dest + u"/inner"_s, "y");

        Deployer::placeFile(src, dest);

        QVERIFY(QFileInfo(dest).isFile());
        QCOMPARE(readFile(dest), u"x"_s);
    }

    void placeFileReplacesSymlinkWithoutFollowing() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/f"_s);
        const QString target = tmp.filePath(u"target"_s);
        const QString dest = tmp.filePath(u"out/f"_s);
        writeFile(src, "new");
        writeFile(target, "keep");
        QVERIFY(QDir().mkpath(tmp.filePath(u"out"_s)));
        QVERIFY(QFile::link(target, dest));

        Deployer::placeFile(src, dest);

        QVERIFY(!QFileInfo(dest).isSymLink());
        QCOMPARE(readFile(dest), u"new"_s);
        QCOMPARE(readFile(target), u"keep"_s);
    }

    void writeNewKeepsExistingDest() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/f"_s);
        const QString dest = tmp.filePath(u"out/f"_s);
        writeFile(src, "up");
        writeFile(dest, "mine");

        const QString path = Deployer::writeNew(src, dest);

        QCOMPARE(path, dest + u".new"_s);
        QCOMPARE(readFile(path), u"up"_s);
        QCOMPARE(readFile(dest), u"mine"_s);
    }

    void pruneStopsAtProtectedAndNonEmpty() {
        const QTemporaryDir tmp;
        const Deployer deployer({ tmp.path() });

        QVERIFY(QDir().mkpath(tmp.filePath(u"a/b/c"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"a/b/c/file"_s), tmp.path());
        QVERIFY(!QFileInfo::exists(tmp.filePath(u"a"_s)));
        QVERIFY(QFileInfo(tmp.path()).isDir());

        QVERIFY(QDir().mkpath(tmp.filePath(u"a/b/c"_s)));
        writeFile(tmp.filePath(u"a/keep"_s), "k");
        deployer.pruneEmptyDirs(tmp.filePath(u"a/b/c/file"_s), tmp.path());
        QVERIFY(!QFileInfo::exists(tmp.filePath(u"a/b"_s)));
        QVERIFY(QFileInfo(tmp.filePath(u"a"_s)).isDir());

        QVERIFY(QDir().mkpath(tmp.filePath(u"p/q"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"p/q/file"_s), tmp.filePath(u"p"_s));
        QVERIFY(QFileInfo(tmp.filePath(u"p"_s)).isDir());
        QVERIFY(!QFileInfo::exists(tmp.filePath(u"p/q"_s)));
    }

    void pruneStopsAtProtectedDir() {
        const QTemporaryDir tmp;
        const Deployer deployer({ tmp.filePath(u"a"_s) });

        QVERIFY(QDir().mkpath(tmp.filePath(u"a/b/c"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"a/b/c/file"_s), tmp.path());

        QVERIFY(!QFileInfo::exists(tmp.filePath(u"a/b"_s)));
        QVERIFY(QFileInfo(tmp.filePath(u"a"_s)).isDir());
    }

    void pruneIgnoresStartOutsideStop() {
        const QTemporaryDir tmp;
        const Deployer deployer({ tmp.path() });

        QVERIFY(QDir().mkpath(tmp.filePath(u"x/y"_s)));
        QVERIFY(QDir().mkpath(tmp.filePath(u"s"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"x/y/file"_s), tmp.filePath(u"s"_s));

        QVERIFY(QFileInfo(tmp.filePath(u"x/y"_s)).isDir());
    }
};

QTEST_GUILESS_MAIN(TestDeployer)
#include "deployer_test.moc"

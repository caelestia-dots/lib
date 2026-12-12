#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qhash.h>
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

    void placeFileReplacesAndRecords() {
        const QTemporaryDir tmp;
        const QString root = tmp.filePath(u"clone"_s);
        const QString src = root + u"/a/run.sh"_s;
        const QString dest = tmp.filePath(u"out/run.sh"_s);
        const QString messyDest = tmp.path() + u"//out/./run.sh"_s;
        writeFile(src, "new");
        writeFile(dest, "old");
        QVERIFY(QFile::setPermissions(src, QFile::permissions(src) | QFileDevice::ExeOwner));

        Deployer deployer(root, { tmp.path() });
        deployer.placeFile(src, messyDest);

        QCOMPARE(readFile(dest), u"new"_s);
        QVERIFY(QFile::permissions(dest) & QFileDevice::ExeOwner);
        QCOMPARE(deployer.deployedFiles().value(dest), u"a/run.sh"_s);
        QCOMPARE(QDir(tmp.filePath(u"out"_s)).entryList(QDir::Files).size(), 1);
    }

    void placeFileReplacesDirAtDest() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/f"_s);
        const QString dest = tmp.filePath(u"out/f"_s);
        writeFile(src, "x");
        writeFile(dest + u"/inner"_s, "y");

        Deployer deployer(tmp.filePath(u"clone"_s), { tmp.path() });
        deployer.placeFile(src, dest);

        QVERIFY(QFileInfo(dest).isFile());
        QCOMPARE(readFile(dest), u"x"_s);
    }

    void placeDirRecursesAndReplacesFile() {
        const QTemporaryDir tmp;
        const QString root = tmp.filePath(u"clone"_s);
        writeFile(root + u"/d/a"_s, "a");
        writeFile(root + u"/d/.hidden"_s, "h");
        writeFile(root + u"/d/sub/b"_s, "b");
        QVERIFY(QDir().mkpath(root + u"/d/empty"_s));
        const QString dest = tmp.filePath(u"out/d"_s);
        writeFile(dest, "was a file");

        Deployer deployer(root, { tmp.path() });
        deployer.place(root + u"/d"_s, dest);

        QCOMPARE(readFile(dest + u"/a"_s), u"a"_s);
        QCOMPARE(readFile(dest + u"/.hidden"_s), u"h"_s);
        QCOMPARE(readFile(dest + u"/sub/b"_s), u"b"_s);
        QVERIFY(QFileInfo(dest + u"/empty"_s).isDir());
        QCOMPARE(deployer.deployedFiles().value(dest + u"/sub/b"_s), u"d/sub/b"_s);
    }

    void placeDirHandlesSymlinks() {
        const QTemporaryDir tmp;
        const QString root = tmp.filePath(u"clone"_s);
        writeFile(root + u"/d/real"_s, "r");
        QVERIFY(QDir().mkpath(root + u"/realdir"_s));
        writeFile(root + u"/realdir/inner"_s, "i");
        QVERIFY(QFile::link(root + u"/d/real"_s, root + u"/d/filelink"_s));
        QVERIFY(QFile::link(root + u"/realdir"_s, root + u"/d/dirlink"_s));
        QVERIFY(QFile::link(root + u"/nowhere"_s, root + u"/d/dangling"_s));
        const QString dest = tmp.filePath(u"out/d"_s);

        Deployer deployer(root, { tmp.path() });
        deployer.place(root + u"/d"_s, dest);

        QCOMPARE(readFile(dest + u"/filelink"_s), u"r"_s);
        QVERIFY(!QFileInfo(dest + u"/filelink"_s).isSymLink());
        QVERIFY(QFileInfo(dest + u"/dirlink"_s).isDir());
        QVERIFY(QDir(dest + u"/dirlink"_s).isEmpty());
        QVERIFY(!QFileInfo(dest + u"/dangling"_s).isSymLink());
        QVERIFY(!QFileInfo::exists(dest + u"/dangling"_s));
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

        Deployer deployer(tmp.filePath(u"clone"_s), { tmp.path() });
        deployer.placeFile(src, dest);

        QVERIFY(!QFileInfo(dest).isSymLink());
        QCOMPARE(readFile(dest), u"new"_s);
        QCOMPARE(readFile(target), u"keep"_s);
    }

    void writeNewDoesNotRecord() {
        const QTemporaryDir tmp;
        const QString src = tmp.filePath(u"clone/f"_s);
        const QString dest = tmp.filePath(u"out/f"_s);
        writeFile(src, "up");
        writeFile(dest, "mine");

        Deployer deployer(tmp.filePath(u"clone"_s), { tmp.path() });
        const QString path = deployer.writeNew(src, dest);

        QCOMPARE(path, dest + u".new"_s);
        QCOMPARE(readFile(path), u"up"_s);
        QCOMPARE(readFile(dest), u"mine"_s);
        QVERIFY(deployer.deployedFiles().isEmpty());
    }

    void pruneStopsAtProtectedAndNonEmpty() {
        const QTemporaryDir tmp;
        const Deployer deployer(tmp.filePath(u"clone"_s), { tmp.path() });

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
        const Deployer deployer(tmp.filePath(u"clone"_s), { tmp.filePath(u"a"_s) });

        QVERIFY(QDir().mkpath(tmp.filePath(u"a/b/c"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"a/b/c/file"_s), tmp.path());

        QVERIFY(!QFileInfo::exists(tmp.filePath(u"a/b"_s)));
        QVERIFY(QFileInfo(tmp.filePath(u"a"_s)).isDir());
    }

    void pruneIgnoresStartOutsideStop() {
        const QTemporaryDir tmp;
        const Deployer deployer(tmp.filePath(u"clone"_s), { tmp.path() });

        QVERIFY(QDir().mkpath(tmp.filePath(u"x/y"_s)));
        QVERIFY(QDir().mkpath(tmp.filePath(u"s"_s)));
        deployer.pruneEmptyDirs(tmp.filePath(u"x/y/file"_s), tmp.filePath(u"s"_s));

        QVERIFY(QFileInfo(tmp.filePath(u"x/y"_s)).isDir());
    }
};

QTEST_GUILESS_MAIN(TestDeployer)
#include "deployer_test.moc"

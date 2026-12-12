#include <qbytearray.h>
#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qhash.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <tuple>

#include "caelestia/dots/source.hpp"
#include "common.hpp"
#include "fixture.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

class TestSource : public QObject {
    Q_OBJECT

private slots:

    void ensureClonesThenFetches() {
        FixtureRepo repo;
        repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));

        QVERIFY(!source.exists());
        source.ensure();
        QVERIFY(source.exists());

        const auto sha = repo.commit({ { u"b.txt"_s, "2" } }, u"second"_s);
        source.ensure();
        QCOMPARE(source.tip(), sha);
    }

    void ensureReclonesOnUrlChange() {
        FixtureRepo first;
        first.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        FixtureRepo second;
        const auto sha = second.commit({ { u"z.txt"_s, "9" } }, u"other"_s);
        const QTemporaryDir tmp;
        const auto dir = tmp.filePath(u"clone"_s);

        Source(SourceSpec{ .url = first.remote, .branch = u"main"_s }, dir).ensure();
        Source moved(SourceSpec{ .url = second.remote, .branch = u"main"_s }, dir);
        moved.ensure();
        QCOMPARE(moved.tip(), sha);
        QVERIFY(QFileInfo::exists(moved.workingPath(u"z.txt"_s)));
        QVERIFY(!QFileInfo::exists(moved.workingPath(u"a.txt"_s)));
    }

    void tipHasRevAndChangedFiles() {
        FixtureRepo repo;
        const auto a = repo.commit({ { u"foot/foot.ini"_s, "x" }, { u"README"_s, "r" } }, u"first"_s);
        const auto b = repo.commit({ { u"foot/foot.ini"_s, "y" } }, u"second"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QCOMPARE(source.tip(), b);
        QVERIFY(source.hasRev(a));
        QVERIFY(!source.hasRev(u"deadbeef"_s));
        QCOMPARE(source.changedFiles(a, b), QStringList{ u"foot/foot.ini"_s });
        source.checkout(a);
        QCOMPARE(readFile(source.workingPath(u"foot/foot.ini"_s)), u"x"_s);
    }

    void filesAtRecursesDirs() {
        FixtureRepo repo;
        const auto sha = repo.commit(
            { { u"foot/foot.ini"_s, "x" }, { u"foot/themes/dark.ini"_s, "d" }, { u"other"_s, "o" } }, u"first"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QCOMPARE(source.filesAt(sha, u"foot"_s), (QStringList{ u"foot/foot.ini"_s, u"foot/themes/dark.ini"_s }));
    }

    void blobAtAndTextAt() {
        FixtureRepo repo;
        const auto sha = repo.commit({ { u"a.txt"_s, "h\xc3\xa9llo" } }, u"first"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QCOMPARE(source.blobAt(sha, u"a.txt"_s), QByteArray("h\xc3\xa9llo"));
        QCOMPARE(source.blobAt(sha, u"a.txt"_s), QByteArray("h\xc3\xa9llo"));
        QCOMPARE(source.textAt(sha, u"a.txt"_s), QString::fromUtf8("h\xc3\xa9llo"));
    }

    void subjectsBetween() {
        FixtureRepo repo;
        const auto a = repo.commit({ { u"a"_s, "1" } }, u"first"_s);
        const auto b = repo.commit({ { u"a"_s, "2" } }, u"second"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QCOMPARE(source.subjectsBetween(a, b), QStringList{ u"second"_s });
    }

    void subjectsBetweenSameRevIsEmpty() {
        FixtureRepo repo;
        const auto a = repo.commit({ { u"a"_s, "1" } }, u"first"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QVERIFY(source.subjectsBetween(a, a).isEmpty());
    }

    void changedFilesShowsRenamedPath() {
        FixtureRepo repo;
        const auto a = repo.commit({ { u"old.txt"_s, "some content\nover lines\n" } }, u"first"_s);
        const auto b = repo.commit(
            { { u"old.txt"_s, QByteArray() }, { u"new.txt"_s, "some content\nover lines\n" } }, u"rename"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QCOMPARE(source.changedFiles(a, b), QStringList{ u"new.txt"_s });
    }

    void blobAtIsCached() {
        FixtureRepo repo;
        const auto sha = repo.commit({ { u"a.txt"_s, "1" } }, u"first"_s);
        const QTemporaryDir tmp;
        const auto dir = tmp.filePath(u"clone"_s);
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, dir);
        source.ensure();

        QCOMPARE(source.blobAt(sha, u"a.txt"_s), "1"_ba);
        QVERIFY(QDir(dir).removeRecursively());
        QCOMPARE(source.blobAt(sha, u"a.txt"_s), "1"_ba);
    }

    void gitDirMustBeDirectory() {
        const QTemporaryDir tmp;
        const auto dir = tmp.filePath(u"clone"_s);
        writeFile(dir + u"/.git"_s, "gitdir: elsewhere");
        const Source source(SourceSpec{ .url = u"unused"_s, .branch = u"main"_s }, dir);

        QVERIFY(!source.exists());
    }

    void fixtureBranchesDiverge() {
        FixtureRepo repo;
        const auto base = repo.commit({ { u"a"_s, "1" } }, u"base"_s);
        const auto otherTip = repo.commit({ { u"o"_s, "1" } }, u"on-other"_s, u"other"_s);
        const auto mainTip = repo.commit({ { u"m"_s, "1" } }, u"on-main"_s);
        const QTemporaryDir tmp;
        Source main(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"main"_s));
        Source other(SourceSpec{ .url = repo.remote, .branch = u"other"_s }, tmp.filePath(u"other"_s));
        main.ensure();
        other.ensure();

        QCOMPARE(main.tip(), mainTip);
        QCOMPARE(other.tip(), otherTip);
        QCOMPARE(main.subjectsBetween(base, main.tip()), QStringList{ u"on-main"_s });
        QCOMPARE(other.subjectsBetween(base, other.tip()), QStringList{ u"on-other"_s });
    }

    void missingBlobThrows() {
        FixtureRepo repo;
        const auto sha = repo.commit({ { u"a"_s, "1" } }, u"first"_s);
        const QTemporaryDir tmp;
        Source source(SourceSpec{ .url = repo.remote, .branch = u"main"_s }, tmp.filePath(u"clone"_s));
        source.ensure();

        QVERIFY_THROWS_EXCEPTION(SourceError, std::ignore = source.blobAt(sha, u"nope"_s));
    }
};

QTEST_GUILESS_MAIN(TestSource)
#include "source_test.moc"

#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <stdexcept>

#include "caelestia/dots/backup.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_ba;
using Qt::StringLiterals::operator""_s;

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

void extract(const QString& archive, const QString& into) {
    QDir().mkpath(into);
    QProcess tar;
    tar.start(u"tar"_s, { u"-C"_s, into, u"-xf"_s, archive });
    QVERIFY(tar.waitForFinished());
    QCOMPARE(tar.exitCode(), 0);
}

qsizetype memberCount(const QString& archive) {
    QProcess tar;
    tar.start(u"tar"_s, { u"-tf"_s, archive });
    return tar.waitForFinished() && tar.exitCode() == 0 ? tar.readAllStandardOutput().trimmed().count('\n') + 1 : -1;
}

} // namespace

class TestBackup : public QObject {
    Q_OBJECT

private slots:

    void archivesListedFiles() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto first = tmp.filePath(u"a/one.txt"_s);
        const auto second = tmp.filePath(u"b/c/two.txt"_s);
        writeFile(first, "one");
        writeFile(second, "two");
        const auto archive = tmp.filePath(u"out.tar.zst"_s);

        backupFiles({ first, second }, archive);

        const auto root = tmp.filePath(u"root"_s);
        extract(archive, root);
        QCOMPARE(readFile(root + first), "one"_ba);
        QCOMPARE(readFile(root + second), "two"_ba);
    }

    void skipsMissingFiles() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto present = tmp.filePath(u"present.txt"_s);
        writeFile(present, "data");
        const auto archive = tmp.filePath(u"out.tar.zst"_s);

        backupFiles({ tmp.filePath(u"missing.txt"_s), present }, archive);

        const auto root = tmp.filePath(u"root"_s);
        extract(archive, root);
        QCOMPARE(readFile(root + present), "data"_ba);
        QCOMPARE(memberCount(archive), 1);
    }

    void nothingExistingWritesNothing() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto archive = tmp.filePath(u"out.tar.zst"_s);

        backupFiles({ tmp.filePath(u"missing.txt"_s) }, archive);

        QVERIFY(!QFileInfo::exists(archive));
    }

    void nothingExistingKeepsOldArchive() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto archive = tmp.filePath(u"out.tar.zst"_s);
        writeFile(archive, "old");

        backupFiles({ tmp.filePath(u"missing.txt"_s) }, archive);

        QCOMPARE(readFile(archive), "old"_ba);
    }

    void replacesExistingArchive() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto file = tmp.filePath(u"app/new.txt"_s);
        writeFile(file, "new");
        const auto archive = tmp.filePath(u"out.tar.zst"_s);
        writeFile(archive, "old");

        backupFiles({ file }, archive);

        const auto root = tmp.filePath(u"root"_s);
        extract(archive, root);
        QCOMPARE(readFile(root + file), "new"_ba);
    }

    void failedBackupKeepsOldArchive() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto file = tmp.filePath(u"app/new.txt"_s);
        writeFile(file, "new");
        const auto archive = tmp.filePath(u"out.tar.zst"_s);
        writeFile(archive, "old");
        const auto fakeTar = tmp.filePath(u"bin/tar"_s);
        writeFile(fakeTar, "#!/bin/sh\nfor last; do :; done\necho partial > \"$last\"\nexit 2\n");
        QVERIFY(QFile::setPermissions(fakeTar, QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        const auto path = qgetenv("PATH");
        qputenv("PATH", tmp.filePath(u"bin"_s).toUtf8());

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backupFiles({ file }, archive));

        qputenv("PATH", path);
        QCOMPARE(readFile(archive), "old"_ba);
        QVERIFY(!QFileInfo::exists(archive + u".tmp"_s));
    }

    void missingTarKeepsOldArchive() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto file = tmp.filePath(u"app/new.txt"_s);
        writeFile(file, "new");
        const auto archive = tmp.filePath(u"out.tar.zst"_s);
        writeFile(archive, "old");
        const auto path = qgetenv("PATH");
        qputenv("PATH", tmp.path().toUtf8());

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backupFiles({ file }, archive));

        qputenv("PATH", path);
        QCOMPARE(readFile(archive), "old"_ba);
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "backup_test.moc"

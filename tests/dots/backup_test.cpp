#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qprocess.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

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

} // namespace

class TestBackup : public QObject {
    Q_OBJECT

private slots:

    void backupReplacesExisting() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto dir = tmp.filePath(u"cfg"_s);
        const auto backup = configBackupPath(dir);
        QCOMPARE(backup, dir + u".bak.tar.zst"_s);
        writeFile(dir + u"/app/new.txt"_s, "new");
        QVERIFY(QFile::link(u"/nonexistent/target"_s, dir + u"/link"_s));
        writeFile(backup, "old");

        backupConfigDir(dir);

        const auto out = tmp.filePath(u"out"_s);
        extract(backup, out);
        QCOMPARE(readFile(out + u"/cfg/app/new.txt"_s), "new"_ba);
        QCOMPARE(QFileInfo(out + u"/cfg/link"_s).symLinkTarget(), u"/nonexistent/target"_s);
    }

    void backupSkipsSockets() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto dir = tmp.filePath(u"cfg"_s);
        writeFile(dir + u"/file.txt"_s, "data");
        QCOMPARE(::mknod(QFile::encodeName(dir + u"/sock"_s).constData(), S_IFSOCK | 0600, 0), 0);

        backupConfigDir(dir);

        const auto out = tmp.filePath(u"out"_s);
        extract(configBackupPath(dir), out);
        QCOMPARE(readFile(out + u"/cfg/file.txt"_s), "data"_ba);
    }

    void failedBackupKeepsOldBackup() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto dir = tmp.filePath(u"missing"_s);
        const auto backup = configBackupPath(dir);
        writeFile(backup, "old");

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backupConfigDir(dir));

        QCOMPARE(readFile(backup), "old"_ba);
        QCOMPARE(QDir(tmp.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot),
            QStringList{ u"missing.bak.tar.zst"_s });
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "backup_test.moc"

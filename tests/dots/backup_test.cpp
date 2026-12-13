#include <qdir.h>
#include <qfile.h>
#include <qfileinfo.h>
#include <qstring.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <stdexcept>

#include "caelestia/dots/backup.hpp"

using namespace caelestia::dots;
using Qt::StringLiterals::operator""_s;

namespace {

void writeFile(const QString& path, const QByteArray& data) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(data);
}

} // namespace

class TestBackup : public QObject {
    Q_OBJECT

private slots:

    void backupReplacesExisting() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto dir = tmp.filePath(u"cfg"_s);
        writeFile(dir + u"/new.txt"_s, "new");
        writeFile(configBackupDir(dir) + u"/old.txt"_s, "old");

        backupConfigDir(dir);

        QVERIFY(QFileInfo::exists(configBackupDir(dir) + u"/new.txt"_s));
        QVERIFY(!QFileInfo::exists(configBackupDir(dir) + u"/old.txt"_s));
        QCOMPARE(configBackupDir(dir), dir + u".bak"_s);
    }

    void failedCopyKeepsOldBackup() {
        const QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const auto dir = tmp.filePath(u"missing"_s);
        const auto backup = configBackupDir(dir);
        writeFile(backup + u"/old.txt"_s, "old");

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backupConfigDir(dir));

        QVERIFY(QFileInfo::exists(backup + u"/old.txt"_s));
        QCOMPARE(QDir(tmp.path()).entryList(QDir::AllEntries | QDir::NoDotAndDotDot), QStringList{ u"missing.bak"_s });
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "backup_test.moc"

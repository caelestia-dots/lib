#include <qfile.h>
#include <qsavefile.h>
#include <qsignalspy.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include "caelestia/utils/filewatcher.hpp"
#include "common.hpp"

using namespace caelestia::utils;
using Qt::StringLiterals::operator""_s;

class TestFileWatcher : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;
    int m_case = 0;

    QString nextPath() { return u"%1/%2/watched.json"_s.arg(m_root.path()).arg(++m_case); }

private slots:

    void initTestCase() { QVERIFY(m_root.isValid()); }

    void emitsOnModification() {
        const auto path = nextPath();
        writeFile(path, "a");
        const FileWatcher watcher(path);
        const QSignalSpy spy(&watcher, &FileWatcher::changed);

        writeFile(path, "b");
        QTRY_VERIFY(!spy.isEmpty());
    }

    void emitsOnCreation() {
        const auto path = nextPath();
        const FileWatcher watcher(path);
        const QSignalSpy spy(&watcher, &FileWatcher::changed);

        writeFile(path, "a");
        QTRY_VERIFY(!spy.isEmpty());
    }

    void emitsOnDeletion() {
        const auto path = nextPath();
        writeFile(path, "a");
        const FileWatcher watcher(path);
        const QSignalSpy spy(&watcher, &FileWatcher::changed);

        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(!spy.isEmpty());
    }

    void keepsWatchingAcrossAtomicReplace() {
        const auto path = nextPath();
        writeFile(path, "a");
        const FileWatcher watcher(path);
        QSignalSpy spy(&watcher, &FileWatcher::changed);

        for (const auto* data : { "b", "c" }) {
            spy.clear();
            QSaveFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(data);
            QVERIFY(file.commit());
            QTRY_VERIFY(!spy.isEmpty());
        }
    }

    void ignoresSiblingFiles() {
        const auto path = nextPath();
        writeFile(path, "a");
        const FileWatcher watcher(path);
        const QSignalSpy spy(&watcher, &FileWatcher::changed);

        writeFile(QFileInfo(path).absolutePath() + u"/other.lock"_s, "x");
        QVERIFY(QFile::remove(QFileInfo(path).absolutePath() + u"/other.lock"_s));
        QTest::qWait(200);
        QVERIFY(spy.isEmpty());
    }

    void doesNotCreateDirWhenDisabled() {
        const auto path = nextPath();
        const FileWatcher watcher(path, false);
        QVERIFY(!QFileInfo::exists(QFileInfo(path).absolutePath()));
    }
};

QTEST_GUILESS_MAIN(TestFileWatcher)
#include "filewatcher_test.moc"

#include <qelapsedtimer.h>
#include <qfile.h>
#include <qsignalspy.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/types.h>

#include <csignal>

#include "caelestia/packages/packages.hpp"
#include "common.hpp"
#include "hooks.hpp"

using namespace caelestia::dots;
using caelestia::packages::Mode;
using caelestia::packages::Transaction;
using Qt::StringLiterals::operator""_s;

class TestHooks : public QObject {
    Q_OBJECT

private slots:

    void runsInOrderWithEnv() {
        const QTemporaryDir tmp;
        const QString out = tmp.filePath(u"out"_s);
        const QString dots = tmp.filePath(u"dots"_s);
        const QString cmd = u"echo $CAELESTIA_DOTS >> '%1'"_s.arg(out);

        const auto transaction = hookTransaction({ cmd, cmd }, dots, Mode::Unattended);
        QSignalSpy finished(transaction.get(), &Transaction::finished);

        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.first().first().toBool(), true);
        QCOMPARE(readFile(out), u"%1\n%1\n"_s.arg(dots));
    }

    void failingHookWarnsAndContinues() {
        const QTemporaryDir tmp;
        const QString ok = tmp.filePath(u"ok"_s);

        const auto transaction =
            hookTransaction({ u"exit 3"_s, u"touch '%1'"_s.arg(ok) }, tmp.path(), Mode::Unattended);
        QSignalSpy finished(transaction.get(), &Transaction::finished);

        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.first().first().toBool(), true);
        QVERIFY(QFile::exists(ok));
        QVERIFY(transaction->output().contains(u"hook failed: exit 3"_s));
    }

    void unattendedCapturesOutput() {
        const QTemporaryDir tmp;

        const auto transaction =
            hookTransaction({ u"echo one; echo two >&2; printf last"_s }, tmp.path(), Mode::Unattended);
        const QSignalSpy lines(transaction.get(), &Transaction::outputLine);
        QSignalSpy finished(transaction.get(), &Transaction::finished);

        QVERIFY(finished.wait(10000));
        QStringList seen;
        for (const auto& args : lines)
            seen << args.at(0).toString();
        QCOMPARE(seen.size(), 4);
        QCOMPARE(seen.at(0), u"Running hook: echo one; echo two >&2; printf last"_s);
        QVERIFY(seen.contains(u"one"_s));
        QVERIFY(seen.contains(u"two"_s));
        QCOMPARE(seen.last(), u"last"_s);
        QCOMPARE(transaction->output(), seen);
    }

    void emptyListFinishesAsynchronously() {
        const auto transaction = hookTransaction({}, QString(), Mode::Unattended);
        QSignalSpy finished(transaction.get(), &Transaction::finished);

        QCOMPARE(finished.size(), 0);
        QVERIFY(finished.wait(10000));
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), true);
    }

    void cancelStopsRemainingHooks() {
        const QTemporaryDir tmp;
        const QString never = tmp.filePath(u"never"_s);
        const QString pidFile = tmp.filePath(u"pid"_s);

        const auto transaction =
            hookTransaction({ u"echo $$ > '%1'; exec sleep 30"_s.arg(pidFile), u"touch '%1'"_s.arg(never) }, tmp.path(),
                Mode::Unattended);
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QTRY_VERIFY(QFile::exists(pidFile) && !readFile(pidFile).trimmed().isEmpty());
        const auto pid = static_cast<pid_t>(readFile(pidFile).trimmed().toLongLong());
        QVERIFY(::kill(pid, 0) == 0);

        transaction->cancel();

        QVERIFY(finished.wait(10000));
        QTRY_VERIFY(::kill(pid, 0) != 0);
        QTest::qWait(100);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(!QFile::exists(never));
    }

    void destroyingTransactionKillsRunningHook() {
        const QTemporaryDir tmp;
        const QString pidFile = tmp.filePath(u"pid"_s);
        QTest::failOnWarning();

        auto transaction =
            hookTransaction({ u"echo $$ > '%1'; exec sleep 30"_s.arg(pidFile) }, tmp.path(), Mode::Unattended);
        const QSignalSpy finished(transaction.get(), &Transaction::finished);
        QTRY_VERIFY(QFile::exists(pidFile) && !readFile(pidFile).trimmed().isEmpty());
        const auto pid = static_cast<pid_t>(readFile(pidFile).trimmed().toLongLong());

        transaction.reset();

        QCOMPARE(finished.size(), 0);
        QTRY_VERIFY(::kill(pid, 0) != 0);
    }

    void runningLineReachesSequenceOnceBeforeHookOutput() {
        const QTemporaryDir tmp;

        const auto transaction = hookTransaction({ u"echo out"_s }, tmp.path(), Mode::Unattended);
        const QSignalSpy lines(transaction.get(), &Transaction::outputLine);
        QSignalSpy finished(transaction.get(), &Transaction::finished);

        QVERIFY(finished.wait(10000));
        QStringList seen;
        for (const auto& args : lines)
            seen << args.at(0).toString();
        QCOMPARE(seen, (QStringList{ u"Running hook: echo out"_s, u"out"_s }));
    }

    void cancelFromOutputSlotStopsRemainingHooks_data() {
        QTest::addColumn<QString>("trigger");
        QTest::addColumn<QStringList>("commands");
        QTest::newRow("running") << u"Running hook:"_s << QStringList{ u"touch '%1'"_s };
        QTest::newRow("exited") << u"hook failed:"_s << QStringList{ u"exit 3"_s, u"touch '%1'"_s };
    }

    void cancelFromOutputSlotStopsRemainingHooks() {
        QFETCH(QString, trigger);
        QFETCH(QStringList, commands);
        const QTemporaryDir tmp;
        const QString never = tmp.filePath(u"never"_s);
        commands.last() = commands.last().arg(never);

        const auto transaction = hookTransaction(commands, tmp.path(), Mode::Unattended);
        const QSignalSpy finished(transaction.get(), &Transaction::finished);
        connect(transaction.get(), &Transaction::outputLine, transaction.get(), [&](const QString& line) {
            if (line.contains(trigger))
                transaction->cancel();
        });

        QTest::qWait(300);
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(!QFile::exists(never));
    }
};

QTEST_GUILESS_MAIN(TestHooks)
#include "hooks_test.moc"

#include <qdir.h>
#include <qfileinfo.h>
#include <qsignalspy.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

#include <memory>
#include <stdexcept>

#include "common.hpp"
#include "processtransaction.hpp"

using namespace caelestia::packages;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_fakeProgram = R"(#!/bin/sh
echo "line one"
echo "line two" >&2
printf 'no newline'
exit "${FAKE_EXIT:-0}"
)";

} // namespace

class TestTransaction : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;
    QString m_program;

    [[nodiscard]] static QProcessEnvironment env(const QString& exit) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"FAKE_EXIT"_s, exit);
        return env;
    }

private slots:

    void initTestCase() {
        QVERIFY(m_root.isValid());
        m_program = m_root.filePath(u"fake"_s);
        writeFile(m_program, k_fakeProgram);
        QVERIFY(::chmod(m_program.toUtf8().constData(), 0755) == 0);
    }

    void streamsMergedOutputAndSucceeds() {
        const ProcessTransaction transaction(m_program, {}, env(u"0"_s), false);
        const QSignalSpy lines(&transaction, &Transaction::outputLine);
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(transaction.running());
        QVERIFY(finished.wait());
        QVERIFY(!transaction.running());
        QVERIFY(transaction.succeeded());
        QCOMPARE(finished.first().first().toBool(), true);
        QCOMPARE(transaction.output(), (QStringList{ u"line one"_s, u"line two"_s, u"no newline"_s }));
        QCOMPARE(lines.size(), 3);
    }

    void reportsNonZeroExit() {
        const ProcessTransaction transaction(m_program, {}, env(u"3"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output().size(), 3);
    }

    void reportsMissingProgram() {
        const ProcessTransaction transaction(m_root.filePath(u"missing"_s), {}, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QVERIFY(!transaction.output().isEmpty());
    }

    void cancelTerminatesProcess() {
        ProcessTransaction transaction(u"sleep"_s, { u"30"_s }, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        transaction.cancel();
        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
    }

    void destroyingDetachesRunningProcess() {
        const auto marker = m_root.filePath(u"detached"_s);
        const auto started = m_root.filePath(u"detached-started"_s);
        auto transaction = std::make_unique<ProcessTransaction>(u"sh"_s,
            QStringList{ u"-c"_s, u"touch '%1'; sleep 0.2; touch '%2'"_s.arg(started, marker) }, env(u"0"_s), false);
        QVERIFY(transaction->running());
        QTRY_VERIFY(QFileInfo::exists(started));
        transaction.reset();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(marker), 5000);
    }

    void neverFinishesInsideConstructor() {
        const ProcessTransaction transaction(m_root.filePath(u"missing"_s), {}, env(u"0"_s), false);
        const QSignalSpy lines(&transaction, &Transaction::outputLine);
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(transaction.running());
        QVERIFY(finished.isEmpty());
        QVERIFY(lines.isEmpty());
        QVERIFY(finished.wait());
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
    }

    void cancelBeforeStartSkipsProgram() {
        const auto marker = m_root.filePath(u"cancelled"_s);
        ProcessTransaction transaction(u"touch"_s, { marker }, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);

        transaction.cancel();
        QVERIFY(finished.isEmpty());
        QVERIFY(finished.wait());
        QTest::qWait(200);

        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.first().first().toBool(), false);
        QVERIFY(!QFileInfo::exists(marker));
    }

    void destroyBeforeStartSkipsProgram() {
        const auto marker = m_root.filePath(u"destroyed"_s);
        QTest::failOnWarning();

        auto transaction = std::make_unique<ProcessTransaction>(u"touch"_s, QStringList{ marker }, env(u"0"_s), false);
        transaction.reset();
        QTest::qWait(200);

        QVERIFY(!QFileInfo::exists(marker));
    }

    void inheritedStdioFinishesWithoutOutput() {
        const ProcessTransaction transaction(u"true"_s, {}, env(u"0"_s), true);
        QSignalSpy finished(&transaction, &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction.succeeded());
        QVERIFY(transaction.output().isEmpty());
    }

    void runsInWorkingDirectory() {
        const auto dir = m_root.filePath(u"cwd"_s);
        QVERIFY(QDir().mkpath(dir));
        const ProcessTransaction transaction(u"pwd"_s, {}, env(u"0"_s), false, dir);
        QSignalSpy finished(&transaction, &Transaction::finished);
        QVERIFY(finished.wait());
        QVERIFY(transaction.succeeded());
        QCOMPARE(transaction.output().size(), 1);
        QCOMPARE(QFileInfo(transaction.output().first()).canonicalFilePath(), QFileInfo(dir).canonicalFilePath());
    }

    void resultResolvesOnSuccess() {
        const ProcessTransaction transaction(m_program, {}, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        auto future = transaction.result();
        QVERIFY(finished.wait());
        future.waitForFinished();
        QVERIFY(future.isValid() && !future.isCanceled());
        QVERIFY(!future.result().isValid());
    }

    void resultFailsWithOutput() {
        const auto transaction = Transaction::failed(u"nope"_s);
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        auto future = transaction->result();
        QVERIFY(finished.wait());
        try {
            future.waitForFinished();
            QFAIL("expected an exception");
        } catch (const std::runtime_error& e) {
            QCOMPARE(QString::fromUtf8(e.what()), u"nope"_s);
        }
    }

    void resultIsPendingUntilFinished() {
        const ProcessTransaction transaction(m_program, {}, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        auto future = transaction.result();
        QVERIFY(transaction.running());
        QVERIFY(!future.isFinished());
        QVERIFY(finished.wait());
        future.waitForFinished();
        QVERIFY(future.isFinished());
    }

    void resultTakenAfterFinishStillResolves() {
        const ProcessTransaction transaction(m_program, {}, env(u"0"_s), false);
        QSignalSpy finished(&transaction, &Transaction::finished);
        QVERIFY(finished.wait());
        const auto future = transaction.result();
        QVERIFY(future.isFinished());
        QVERIFY(future.isValid() && !future.isCanceled());
    }

    void failedFinishesAsynchronously() {
        const auto transaction = Transaction::failed(u"nope"_s);
        QSignalSpy finished(transaction.get(), &Transaction::finished);
        QVERIFY(transaction->running());
        QVERIFY(finished.wait());
        QVERIFY(!transaction->succeeded());
        QCOMPARE(transaction->output(), QStringList{ u"nope"_s });
    }
};

QTEST_GUILESS_MAIN(TestTransaction)
#include "transaction_test.moc"

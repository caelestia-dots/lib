#include <qfileinfo.h>
#include <qsignalspy.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

#include <memory>
#include <stdexcept>

#include "common.hpp"
#include "processtransaction.hpp"
#include "sequencetransaction.hpp"

using namespace caelestia::packages;
using Qt::StringLiterals::operator""_s;

namespace {

constexpr auto k_fakeProgram = R"(#!/bin/sh
echo "line one"
echo "line two" >&2
exit "${FAKE_EXIT:-0}"
)";

} // namespace

class TestSequence : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_root;
    QString m_program;

    [[nodiscard]] static QProcessEnvironment env(const QString& exit) {
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"FAKE_EXIT"_s, exit);
        return env;
    }

    [[nodiscard]] SequenceTransaction::Step step(const QString& exit) const {
        return [this, exit] {
            return std::make_unique<ProcessTransaction>(m_program, QStringList{}, env(exit), false);
        };
    }

private slots:

    void initTestCase() {
        QVERIFY(m_root.isValid());
        m_program = m_root.filePath(u"fake"_s);
        writeFile(m_program, k_fakeProgram);
        QVERIFY(::chmod(m_program.toUtf8().constData(), 0755) == 0);
    }

    void runsStepsInOrderAndCombines() {
        SequenceTransaction transaction({ step(u"0"_s), step(u"0"_s) }, [] {
            return QVariant(42);
        });
        const QSignalSpy lines(&transaction, &Transaction::outputLine);
        QSignalSpy finished(&transaction, &Transaction::finished);
        auto future = transaction.result();

        QVERIFY(finished.wait());
        QVERIFY(transaction.succeeded());
        QCOMPARE(lines.size(), 4);
        future.waitForFinished();
        QVERIFY(!future.isCanceled());
        QCOMPARE(future.result().toInt(), 42);
    }

    void stopsAtFirstFailure() {
        bool thirdCalled = false;
        const SequenceTransaction::Step third = [&thirdCalled] {
            thirdCalled = true;
            return std::unique_ptr<Transaction>();
        };
        SequenceTransaction transaction({
            step(u"0"_s),
            step(u"3"_s),
            third,
        });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QVERIFY(!thirdCalled);
        QCOMPARE(transaction.output().last(), u"line two"_s);
    }

    void throwingResultFailsTransaction() {
        SequenceTransaction transaction({ step(u"0"_s) }, []() -> QVariant {
            throw std::runtime_error("boom");
        });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QVERIFY(transaction.output().contains(u"boom"_s));
    }

    void forwardsChildOutput() {
        SequenceTransaction transaction({ step(u"0"_s) });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QCOMPARE(transaction.output(), (QStringList{ u"line one"_s, u"line two"_s }));
    }

    void keepsFailedChildReason() {
        const SequenceTransaction::Step failing = [] {
            return Transaction::failed(u"nope"_s);
        };
        SequenceTransaction transaction({ failing });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QCOMPARE(transaction.output(), QStringList{ u"nope"_s });
    }

    void failedStepKeepsItsLastLine() {
        const SequenceTransaction::Step boom = [] {
            return std::make_unique<ProcessTransaction>(u"sh"_s, QStringList{ u"-c"_s, u"echo boom; exit 1"_s },
                QProcessEnvironment::systemEnvironment(), false);
        };
        SequenceTransaction transaction({ boom });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output(), QStringList{ u"boom"_s });
    }

    void silentFailedStepIsNamed() {
        const SequenceTransaction::Step silent = [] {
            return std::make_unique<ProcessTransaction>(
                u"sh"_s, QStringList{ u"-c"_s, u"exit 1"_s }, QProcessEnvironment::systemEnvironment(), false);
        };
        SequenceTransaction transaction({ step(u"0"_s), silent });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output().last(), u"step 2 failed"_s);
    }

    void cancelStopsCurrentStep() {
        const auto marker = m_root.filePath(u"sleeping"_s);
        const SequenceTransaction::Step sleeper = [&marker] {
            return std::make_unique<ProcessTransaction>(u"sh"_s,
                QStringList{ u"-c"_s, u"touch '%1'; exec sleep 30"_s.arg(marker) },
                QProcessEnvironment::systemEnvironment(), false);
        };
        SequenceTransaction transaction({ sleeper });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QTRY_VERIFY(QFileInfo::exists(marker));
        transaction.cancel();
        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output(), (QStringList{ u"Process crashed"_s, u"cancelled"_s }));
    }

    void cancelBeforeNextStepSaysCancelled() {
        SequenceTransaction transaction({ step(u"0"_s) });
        QSignalSpy finished(&transaction, &Transaction::finished);

        transaction.cancel();
        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output(), QStringList{ u"cancelled"_s });
    }

    void nullStepFailsTransaction() {
        const SequenceTransaction::Step empty = [] {
            return std::unique_ptr<Transaction>();
        };
        SequenceTransaction transaction({ empty });
        QSignalSpy finished(&transaction, &Transaction::finished);

        QVERIFY(finished.wait());
        QVERIFY(!transaction.succeeded());
        QCOMPARE(transaction.output(), QStringList{ u"step 1 produced no transaction"_s });
    }
};

QTEST_GUILESS_MAIN(TestSequence)
#include "sequence_test.moc"

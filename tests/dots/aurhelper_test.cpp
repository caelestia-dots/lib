#include <qbytearray.h>
#include <qfile.h>
#include <qsignalspy.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>
#include <qtest.h>

#include <sys/stat.h>

#include "caelestia/packages/packages.hpp"
#include "aurhelper.hpp"
#include "common.hpp"
#include "fixture.hpp"

using caelestia::dots::buildAurHelper;
using caelestia::packages::Mode;
using Qt::StringLiterals::operator""_s;

class TestAurHelper : public QObject {
    Q_OBJECT

private:
    QTemporaryDir m_bin;
    QByteArray m_path;

    [[nodiscard]] QString logPath(const QString& name) const { return m_bin.filePath(name + u".log"_s); }

    void writeTool(const QString& name, const QString& body) {
        const QString path = m_bin.filePath(name);
        writeFile(path, "#!/bin/sh\n" + body.toUtf8());
        QVERIFY(::chmod(path.toUtf8().constData(), 0755) == 0);
    }

    void writeLoggingTool(const QString& name, const QString& extra = {}) {
        writeTool(name, u"%1\necho \"$*\" >> '%2'\n"_s.arg(extra, logPath(name)));
    }

    static QString publish(FixtureRepo& repo, const QString& name) {
        repo.commit({ { u"PKGBUILD"_s, "pkgname=x\n" } }, u"init"_s);
        if (!QDir().rename(repo.remote, repo.root.filePath(name + u".git"_s)))
            qFatal("cannot publish fixture repo");
        return repo.root.path() + u'/';
    }

private slots:

    void init() {
        QVERIFY(m_bin.isValid());
        m_path = qgetenv("PATH");
        qputenv("PATH", m_bin.path().toUtf8() + ':' + m_path);
        writeLoggingTool(u"makepkg"_s, u"[ -f PKGBUILD ] || exit 1"_s);
    }

    void cleanup() {
        qputenv("PATH", m_path);
        const auto entries = QDir(m_bin.path()).entryList(QDir::Files);
        for (const auto& entry : entries)
            QFile::remove(m_bin.filePath(entry));
    }

    void clonesBuildsAndRunsPostInstall() {
        FixtureRepo repo;
        const QString base = publish(repo, u"paru"_s);
        writeLoggingTool(u"paru"_s);

        const auto build = buildAurHelper(u"paru"_s, Mode::TerminalNoConfirm, base);
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(build->succeeded());
        QCOMPARE(readFile(logPath(u"makepkg"_s)), u"-si --noconfirm\n"_s);
        QCOMPARE(readFile(logPath(u"paru"_s)), u"--gendb\n"_s);
    }

    void cloneFailureFinishesFalse() {
        const QTemporaryDir empty;
        writeLoggingTool(u"paru"_s);

        const auto build = buildAurHelper(u"paru"_s, Mode::TerminalNoConfirm, empty.path() + u'/');
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(!build->succeeded());
        QVERIFY(!QFile::exists(logPath(u"makepkg"_s)));
        QVERIFY(!QFile::exists(logPath(u"paru"_s)));
    }

    void makepkgFailureSkipsPostInstall() {
        FixtureRepo repo;
        const QString base = publish(repo, u"paru"_s);
        writeTool(u"makepkg"_s, u"exit 5"_s);
        writeLoggingTool(u"paru"_s);

        const auto build = buildAurHelper(u"paru"_s, Mode::TerminalNoConfirm, base);
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(!build->succeeded());
        QVERIFY(!QFile::exists(logPath(u"paru"_s)));
    }

    void yayRunsBothPostInstallSteps() {
        FixtureRepo repo;
        const QString base = publish(repo, u"yay"_s);
        writeLoggingTool(u"yay"_s);

        const auto build = buildAurHelper(u"yay"_s, Mode::TerminalNoConfirm, base);
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(build->succeeded());
        QCOMPARE(readFile(logPath(u"yay"_s)), u"-Y --gendb\n-Y --devel --save\n"_s);
    }

    void postInstallFailureFinishesFalse() {
        FixtureRepo repo;
        const QString base = publish(repo, u"yay"_s);
        writeLoggingTool(
            u"yay"_s, u"[ \"$2\" = --gendb ] && { echo \"$*\" >> '%1'; exit 1; }"_s.arg(logPath(u"yay"_s)));

        const auto build = buildAurHelper(u"yay"_s, Mode::TerminalNoConfirm, base);
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(!build->succeeded());
        QCOMPARE(readFile(logPath(u"yay"_s)), u"-Y --gendb\n"_s);
    }

    void otherNameHasNoPostInstall() {
        FixtureRepo repo;
        const QString base = publish(repo, u"other"_s);
        writeLoggingTool(u"paru"_s);
        writeLoggingTool(u"yay"_s);

        const auto build = buildAurHelper(u"other"_s, Mode::TerminalNoConfirm, base);
        QSignalSpy finished(build.get(), &caelestia::packages::Transaction::finished);

        QVERIFY(finished.wait(20000));
        QVERIFY(build->succeeded());
        QVERIFY(QFile::exists(logPath(u"makepkg"_s)));
        QVERIFY(!QFile::exists(logPath(u"paru"_s)));
        QVERIFY(!QFile::exists(logPath(u"yay"_s)));
    }
};

QTEST_GUILESS_MAIN(TestAurHelper)
#include "aurhelper_test.moc"

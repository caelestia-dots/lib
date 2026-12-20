#include "hooks.hpp"

#include <qlist.h>
#include <qprocess.h>
#include <qstring.h>

#include <utility>

#include "processtransaction.hpp"
#include "sequencetransaction.hpp"

using Qt::StringLiterals::operator""_s;

namespace caelestia::dots {

namespace {

class HookStep final : public packages::Transaction {
    Q_OBJECT

public:
    HookStep(const QString& command, const QString& dotsDir, packages::Mode mode) {
        append(u"Running hook: %1"_s.arg(command));

        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(u"CAELESTIA_DOTS"_s, dotsDir);
        m_child = std::make_unique<packages::ProcessTransaction>(
            u"sh"_s, QStringList{ u"-c"_s, command }, env, mode != packages::Mode::Unattended);
        connect(m_child.get(), &Transaction::outputLine, this, &HookStep::append);
        connect(m_child.get(), &Transaction::finished, this, [this, command](bool ok) {
            m_child.release()->deleteLater();
            if (!ok)
                append(u"Hook failed: %1"_s.arg(command));
            finish(true);
        });
    }

    ~HookStep() override {
        if (m_child) {
            m_child->disconnect(this);
            m_child->cancel();
        }
    }

    void cancel() override {
        if (m_child)
            m_child->cancel();
    }

private:
    std::unique_ptr<packages::Transaction> m_child;
};

} // namespace

std::unique_ptr<packages::Transaction> hookTransaction(
    const QStringList& commands, const QString& dotsDir, packages::Mode mode) {
    QList<packages::SequenceTransaction::Step> steps;
    for (const auto& command : commands) {
        steps << [command, dotsDir, mode] {
            return std::make_unique<HookStep>(command, dotsDir, mode);
        };
    }
    return std::make_unique<packages::SequenceTransaction>(std::move(steps));
}

} // namespace caelestia::dots

#include "hooks.moc"

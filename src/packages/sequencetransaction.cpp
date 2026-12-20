#include "sequencetransaction.hpp"

#include <qmetaobject.h>

#include <exception>
#include <utility>

namespace caelestia::packages {

SequenceTransaction::SequenceTransaction(QList<Step> steps, Result result)
    : m_steps(std::move(steps))
    , m_result(std::move(result)) {
    QMetaObject::invokeMethod(this, &SequenceTransaction::next, Qt::QueuedConnection);
}

void SequenceTransaction::cancel() {
    m_cancelled = true;
    if (m_current)
        m_current->cancel();
}

void SequenceTransaction::next() {
    if (m_cancelled) {
        append(QStringLiteral("Cancelled"));
        finish(false);
        return;
    }

    if (m_index >= m_steps.size()) {
        try {
            finish(true, m_result ? m_result() : QVariant());
        } catch (const std::exception& e) {
            append(QString::fromUtf8(e.what()));
            finish(false);
        }
        return;
    }

    m_current = m_steps.at(m_index)();
    if (!m_current) {
        append(QStringLiteral("Step %1 produced no transaction").arg(m_index + 1));
        finish(false);
        return;
    }

    for (const auto& line : m_current->output())
        append(line);
    connect(m_current.get(), &Transaction::outputLine, this, &SequenceTransaction::append);
    connect(m_current.get(), &Transaction::finished, this, &SequenceTransaction::onStepFinished);
}

void SequenceTransaction::onStepFinished(bool ok) {
    const bool hadOutput = !m_current->output().isEmpty();
    m_current.release()->deleteLater();
    if (!ok) {
        if (m_cancelled)
            append(QStringLiteral("Cancelled"));
        else if (!hadOutput)
            append(QStringLiteral("Step %1 failed").arg(m_index + 1));
        finish(false);
        return;
    }

    ++m_index;
    next();
}

} // namespace caelestia::packages

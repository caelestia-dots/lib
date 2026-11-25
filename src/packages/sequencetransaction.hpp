#pragma once

#include <qlist.h>
#include <qvariant.h>

#include <functional>
#include <memory>

#include "caelestia/packages/packages.hpp"

namespace caelestia::packages {

class SequenceTransaction final : public Transaction {
    Q_OBJECT

public:
    using Step = std::function<std::unique_ptr<Transaction>()>;
    using Result = std::function<QVariant()>;

    explicit SequenceTransaction(QList<Step> steps, Result result = {});

    void cancel() override;

private:
    void next();
    void onStepFinished(bool ok);

    const QList<Step> m_steps;
    const Result m_result;
    std::unique_ptr<Transaction> m_current;
    qsizetype m_index = 0;
    bool m_cancelled = false;
};

} // namespace caelestia::packages

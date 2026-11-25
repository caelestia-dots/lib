#include <qmetaobject.h>
#include <qpromise.h>

#include <stdexcept>

#include "caelestia/packages/packages.hpp"

namespace caelestia::packages {

struct Transaction::Promise {
    QPromise<QVariant> promise;
};

Transaction::Transaction()
    : m_promise(std::make_unique<Promise>()) {
    m_promise->promise.start();
}

Transaction::~Transaction() = default;

std::unique_ptr<Transaction> Transaction::failed(const QString& reason) {
    auto transaction = std::make_unique<Transaction>();
    transaction->append(reason);
    QMetaObject::invokeMethod(
        transaction.get(),
        [raw = transaction.get()] {
            raw->finish(false);
        },
        Qt::QueuedConnection);
    return transaction;
}

bool Transaction::running() const {
    return m_running;
}

bool Transaction::succeeded() const {
    return m_succeeded;
}

const QStringList& Transaction::output() const {
    return m_output;
}

QFuture<QVariant> Transaction::result() const {
    return m_promise->promise.future();
}

void Transaction::append(const QString& line) {
    m_output.append(line);
    emit outputLine(line);
}

void Transaction::finish(bool ok, const QVariant& result) {
    if (!m_running)
        return;

    m_running = false;
    m_succeeded = ok;
    if (ok)
        m_promise->promise.addResult(result);
    else
        m_promise->promise.setException(
            std::make_exception_ptr(std::runtime_error(m_output.join(u'\n').toStdString())));
    m_promise->promise.finish();
    emit finished(ok);
}

} // namespace caelestia::packages

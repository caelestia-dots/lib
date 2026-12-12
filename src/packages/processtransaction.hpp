#pragma once

#include <qbytearray.h>
#include <qpointer.h>
#include <qprocess.h>
#include <qstring.h>
#include <qstringlist.h>

#include "caelestia/packages/packages.hpp"

namespace caelestia::packages {

class ProcessTransaction final : public Transaction {
    Q_OBJECT

public:
    ProcessTransaction(const QString& program, const QStringList& arguments, const QProcessEnvironment& environment,
        bool inheritStdio, const QString& workingDirectory = {});
    ~ProcessTransaction() override;

    void cancel() override;

private:
    void readOutput();
    void flush();

    const QPointer<QProcess> m_process;
    QByteArray m_pending;
    bool m_started = false;
    bool m_cancelled = false;
};

} // namespace caelestia::packages

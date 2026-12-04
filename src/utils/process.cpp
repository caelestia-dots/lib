#include "caelestia/utils/process.hpp"

#include <qprocess.h>

namespace caelestia::utils {

void isolateProcess(QProcess& proc) {
    proc.setStandardInputFile(QProcess::nullDevice());
    proc.setStandardOutputFile(QProcess::nullDevice());
    proc.setStandardErrorFile(QProcess::nullDevice());
    proc.setUnixProcessParameters(QProcess::UnixProcessFlag::CloseFileDescriptors);
}

bool execDetached(const QString& program, const QStringList& arguments, qint64* pid) {
    QProcess proc;
    proc.setProgram(program);
    proc.setArguments(arguments);
    isolateProcess(proc);
    return proc.startDetached(pid);
}

} // namespace caelestia::utils

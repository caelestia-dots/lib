#include "aurhelper.hpp"

#include <qlist.h>
#include <qprocess.h>
#include <qstring.h>
#include <qstringlist.h>
#include <qtemporarydir.h>

#include <memory>

#include "processtransaction.hpp"
#include "sequencetransaction.hpp"

using Qt::StringLiterals::operator""_s;

namespace caelestia::dots {

namespace {

QList<QStringList> postInstallArguments(const QString& name) {
    if (name == u"paru"_s)
        return { { u"--gendb"_s } };
    if (name == u"yay"_s)
        return { { u"-Y"_s, u"--gendb"_s }, { u"-Y"_s, u"--devel"_s, u"--save"_s } };
    return {};
}

} // namespace

std::unique_ptr<packages::Transaction> buildAurHelper(
    const QString& name, packages::Mode mode, const QString& aurUrlBase) {
    const auto dir = std::make_shared<QTemporaryDir>();
    if (!dir->isValid())
        return packages::Transaction::failed(u"Failed to create a temporary directory"_s);

    const bool inheritStdio = mode != packages::Mode::Unattended;
    const QString checkout = dir->filePath(name);
    const auto step = [dir, inheritStdio](const QString& program, const QStringList& arguments,
                          const QString& workingDirectory = {}) -> packages::SequenceTransaction::Step {
        return [dir, inheritStdio, program, arguments, workingDirectory] {
            return std::make_unique<packages::ProcessTransaction>(
                program, arguments, QProcessEnvironment::systemEnvironment(), inheritStdio, workingDirectory);
        };
    };

    auto makepkgArguments = QStringList{ u"-si"_s };
    if (mode == packages::Mode::TerminalNoConfirm)
        makepkgArguments << u"--noconfirm"_s;

    QList<packages::SequenceTransaction::Step> steps;
    steps << step(u"git"_s, { u"clone"_s, u"--quiet"_s, aurUrlBase + name + u".git"_s, checkout });
    steps << step(u"makepkg"_s, makepkgArguments, checkout);
    const auto postInstall = postInstallArguments(name);
    for (const auto& arguments : postInstall)
        steps << step(name, arguments);
    return std::make_unique<packages::SequenceTransaction>(std::move(steps));
}

} // namespace caelestia::dots

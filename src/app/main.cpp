#include "core/Types.h"
#include "security/ExtractionGuard.h"
#include "ui/themes/ThemeManager.h"
#include "ui/windows/MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QMetaType>
#include <QTimer>

int main(int argc, char* argv[]) {
    catorar::ExtractionGuard::hardenProcessDllSearchOrder();

    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    app.setApplicationName(catorar::kAppName);
    app.setOrganizationName(catorar::kAppDeveloper);
    app.setApplicationVersion(catorar::kAppVersion);
    app.setWindowIcon(catorar::ui::ThemeManager::logoIcon());

    qRegisterMetaType<catorar::ProgressSnapshot>("catorar::ProgressSnapshot");
    qRegisterMetaType<catorar::Error>("catorar::Error");

    QStringList args = app.arguments().mid(1);
    bool smokeQuit = false;
    if (args.contains("--smoke-test")) {
        smokeQuit = true;
        args.removeAll("--smoke-test");
    }

    catorar::ui::MainWindow win(args);
    win.show();

    if (smokeQuit) {
        QTimer::singleShot(1200, &app, &QApplication::quit);
    }
    return app.exec();
}

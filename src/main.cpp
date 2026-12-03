#include "ui/main_window.h"

#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QStandardPaths>

int main(int argc, char* argv[]) {
    QApplication application(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("Syntropic"));
    QCoreApplication::setApplicationName(QStringLiteral("Syntropic System Monitor"));
    QCoreApplication::setApplicationVersion(QStringLiteral("0.1.0"));

    const QString dataDirectory = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dataDirectory.isEmpty() || !QDir().mkpath(dataDirectory)) {
        QMessageBox::critical(nullptr, QStringLiteral("Startup failed"),
                              QStringLiteral("Could not create the application data directory."));
        return 1;
    }

    ssm::MainWindow window(QDir(dataDirectory).filePath(QStringLiteral("history.sqlite")));
    window.show();
    return application.exec();
}

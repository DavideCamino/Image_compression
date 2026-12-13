#include "localization.h"
#include "mainwindow.h"

#include <QApplication>
#include <QComboBox>
#include <QTimer>
#ifdef Q_OS_WIN
#include <QSslSocket>
#endif

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Image Compression"));
    app.setOrganizationName(QStringLiteral("ImageCompression"));
    app.setApplicationVersion(QStringLiteral(IMAGE_COMPRESSION_VERSION));
    app.setDesktopFileName(QStringLiteral("io.github.imagecompression.ImageCompression"));

    constexpr int restartForLanguage = 23;
    int result = 0;
    do {
        // Recreate the UI and worker with the new translator without launching
        // another process, which also works inside the Flatpak sandbox.
        const auto translator = localization::load(localization::preferredLanguage());
        if (translator)
            app.installTranslator(translator.get());

        MainWindow window;
        QObject::connect(&window, &MainWindow::restartRequested, &app, [&app] { app.exit(restartForLanguage); });
        if (app.arguments().contains(QStringLiteral("--smoke-test"))) {
            const auto *preset = window.findChild<QComboBox *>(QStringLiteral("sizePreset"));
            bool ready = preset && preset->currentData().toULongLong() == 1'000'000;
#ifdef Q_OS_WIN
            // Also exercise the TLS plugin in the staged installer, without contacting GitHub.
            ready = ready && QSslSocket::setActiveBackend(QStringLiteral("schannel")) && QSslSocket::supportsSsl();
#endif
            QTimer::singleShot(0, &app, [&app, ready] { app.exit(ready ? 0 : 1); });
        } else {
            window.startUpdateChecks();
        }
        window.show();
        result = app.exec();
    } while (result == restartForLanguage);
    return result;
}

#include "mainwindow.h"

#include <QApplication>
#include <QComboBox>
#include <QTimer>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Image Compression"));
    app.setDesktopFileName(QStringLiteral("io.github.imagecompression.ImageCompression"));

    MainWindow window;
    window.show();
    if (app.arguments().contains(QStringLiteral("--smoke-test"))) {
        const auto *preset = window.findChild<QComboBox *>(QStringLiteral("sizePreset"));
        const bool ready = preset && preset->currentData().toULongLong() == 1'000'000;
        QTimer::singleShot(0, &app, [&app, ready] { app.exit(ready ? 0 : 1); });
    }
    return app.exec();
}

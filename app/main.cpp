#include "image-compression-bridge/src/lib.rs.h"

#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTemporaryFile>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

namespace {
void verifyDestination(QWidget *parent)
{
    const auto selected = QFileDialog::getExistingDirectory(
        parent, QObject::tr("Choose a directory for the packaging check"));
    if (selected.isEmpty())
        return;

    const QDir destination(selected);
    const auto output = destination.filePath(QStringLiteral("Compress"));
    if (!destination.mkpath(QStringLiteral("Compress"))) {
        QMessageBox::warning(parent, QObject::tr("Directory check failed"),
                             QObject::tr("Could not create or access %1.").arg(output));
        return;
    }

    // A unique temporary file also verifies that a reused folder is writable.
    bool writable;
    {
        QTemporaryFile probe(QDir(output).filePath(QStringLiteral(".phase1-XXXXXX")));
        writable = probe.open() && probe.write("ok", 2) == 2 && probe.flush();
    }
    if (!writable) {
        QMessageBox::warning(parent, QObject::tr("Directory check failed"),
                             QObject::tr("Could not write inside %1.").arg(output));
        return;
    }

    QMessageBox::information(parent, QObject::tr("Directory check passed"),
                             QObject::tr("Created or reused %1 and verified write access.").arg(output));
}
} // namespace

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Image Compression"));
    app.setDesktopFileName(QStringLiteral("io.github.imagecompression.ImageCompression"));

    const auto target = image_compression::default_target_bytes();
    QWidget window;
    window.setWindowTitle(app.applicationName());
    auto *layout = new QVBoxLayout(&window);
    layout->addWidget(new QLabel(QObject::tr("Phase 1: packaging prototype"), &window));
    layout->addWidget(new QLabel(QObject::tr("Default target from Rust: %1 bytes").arg(target), &window));
    auto *verify = new QPushButton(QObject::tr("Check destination access…"), &window);
    QObject::connect(verify, &QPushButton::clicked, &window, [&window] { verifyDestination(&window); });
    layout->addWidget(verify);
    window.show();

    if (app.arguments().contains(QStringLiteral("--smoke-test"))) {
        QTimer::singleShot(0, &app, [&app, target] { app.exit(target == 1'000'000 ? 0 : 1); });
    }
    return app.exec();
}

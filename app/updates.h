#pragma once

#include <QObject>
#include <QUrl>
#include <QVersionNumber>

#include <functional>
#include <optional>

class QAction;
class QMainWindow;
class QMenu;
class QNetworkAccessManager;

namespace updates {

struct Release {
    QVersionNumber version;
    QUrl page;
    QUrl installer;
    QByteArray sha256;
};

// A valid stable release can still have no verified Windows installer attached.
std::optional<Release> parseRelease(const QByteArray &json);

class Controller final : public QObject {
public:
    Controller(QMainWindow &window, QMenu &settings, std::function<bool()> canInstall);

private:
    void check(bool manual);
    void showRelease(const Release &release);
#ifdef Q_OS_WIN
    void install(const Release &release);
#endif

    QMainWindow &window_;
    std::function<bool()> canInstall_;
    QNetworkAccessManager *network_;
    QAction *automatic_;
    QAction *check_;
};

} // namespace updates

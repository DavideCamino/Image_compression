#include "updates.h"

#include <QAction>
#include <QCoreApplication>
#include <QDateTime>
#include <QDesktopServices>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QTimer>

#include <memory>
#include <utility>

#ifdef Q_OS_WIN
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QProgressDialog>
#include <QTemporaryDir>
#include <qt_windows.h>
#include <shellapi.h>
#endif

namespace updates {
namespace {
constexpr auto automaticKey = "updates/automatic";
constexpr auto lastCheckKey = "updates/lastSuccessfulCheck";
constexpr auto repo = "https://github.com/DavideCamino/Image_compression";
constexpr auto latest = "https://api.github.com/repos/DavideCamino/Image_compression/releases/latest";
constexpr qint64 metadataLimit = 1024 * 1024;

QNetworkRequest request(const QUrl &url)
{
    QNetworkRequest request(url);
    request.setRawHeader("User-Agent", "Image-Compression/" + QCoreApplication::applicationVersion().toLatin1());
    request.setTransferTimeout(15'000);
    return request;
}
} // namespace

std::optional<Release> parseRelease(const QByteArray &json)
{
    const auto data = QJsonDocument::fromJson(json).object();
    if (data.value("draft").toBool(true) || data.value("prerelease").toBool(true))
        return std::nullopt;
    const auto tag = data.value("tag_name").toString();
    static const QRegularExpression stable(QStringLiteral("\\Av?((?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*)\\.(?:0|[1-9][0-9]*))\\z"));
    const auto match = stable.match(tag);
    if (!match.hasMatch())
        return std::nullopt;
    const auto version = QVersionNumber::fromString(match.captured(1));
    if (version.toString() != match.captured(1))
        return std::nullopt;

    const auto base = QString::fromLatin1(repo);
    Release release{version, QUrl(base + "/releases/tag/" + tag), {}, {}};
    const auto name = QStringLiteral("ImageCompression-Setup-%1-x64.exe").arg(version.toString());
    const auto download = base + "/releases/download/" + tag + "/" + name;
    static const QRegularExpression checksum(QStringLiteral("\\Asha256:([a-fA-F0-9]{64})\\z"));
    const auto assets = data.value("assets").toArray();
    for (const auto &entry : assets) {
        const auto asset = entry.toObject();
        if (asset.value("name").toString() != name || asset.value("state").toString() != "uploaded"
            || asset.value("browser_download_url").toString() != download)
            continue;
        const auto digest = checksum.match(asset.value("digest").toString());
        if (digest.hasMatch()) {
            release.installer = QUrl(download);
            release.sha256 = QByteArray::fromHex(digest.captured(1).toLatin1());
            break;
        }
    }
    return release;
}

Controller::Controller(QMainWindow &window, std::function<bool()> canInstall)
    : QObject(&window), window_(window), canInstall_(std::move(canInstall)),
      network_(new QNetworkAccessManager(this)),
      automatic_(window.menuBar()->addMenu(tr("&Settings"))->addAction(tr("Automatically check for updates"))),
      check_(window.menuBar()->addMenu(tr("&Help"))->addAction(tr("Check for &Updates…")))
{
    automatic_->setObjectName(QStringLiteral("automaticUpdates"));
    check_->setObjectName(QStringLiteral("checkForUpdates"));
    automatic_->setCheckable(true);
    automatic_->setChecked(QSettings().value(automaticKey, true).toBool());
    connect(automatic_, &QAction::toggled, this, [this](bool enabled) {
        QSettings().setValue(automaticKey, enabled);
        if (enabled)
            check(false);
    });
    connect(check_, &QAction::triggered, this, [this] { check(true); });
    QTimer::singleShot(1500, this, [this] { check(false); });
}

void Controller::check(bool manual)
{
    if (!check_->isEnabled())
        return;
    if (!manual) {
        if (!automatic_->isChecked())
            return;
        const auto last = QSettings().value(lastCheckKey).toDateTime();
        const auto elapsed = last.secsTo(QDateTime::currentDateTimeUtc());
        if (last.isValid() && elapsed >= 0 && elapsed < 24 * 60 * 60)
            return;
    }
    check_->setEnabled(false);
    auto req = request(QUrl(QString::fromLatin1(latest)));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    auto *reply = network_->get(req);
    reply->setReadBufferSize(metadataLimit + 1);
    const auto body = std::make_shared<QByteArray>();
    connect(reply, &QNetworkReply::readyRead, this, [reply, body] {
        body->append(reply->readAll());
        if (body->size() > metadataLimit)
            reply->abort();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, body, manual] {
        const auto status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool ok = status == 200 && reply->error() == QNetworkReply::NoError;
        reply->deleteLater();
        check_->setEnabled(true);
        if (!manual && !automatic_->isChecked())
            return;
        const auto release = ok ? parseRelease(*body) : std::nullopt;
        if (!release && status != 404) {
            if (manual)
                QMessageBox::warning(&window_, tr("Check for Updates"), tr("Could not check for updates. Please try again later."));
            return;
        }
        QSettings().setValue(lastCheckKey, QDateTime::currentDateTimeUtc());
        if (release && release->version > QVersionNumber::fromString(QCoreApplication::applicationVersion())) {
            showRelease(*release);
        } else if (manual) {
            QMessageBox::information(&window_, tr("Check for Updates"), tr("No newer stable release is available."));
        }
    });
}

void Controller::showRelease(const Release &release)
{
    QMessageBox dialog(QMessageBox::Information, tr("Update available"),
        tr("Image Compression %1 is available.").arg(release.version.toString()), QMessageBox::NoButton, &window_);
    auto *page = dialog.addButton(tr("Open Download Page"), QMessageBox::ActionRole);
    dialog.addButton(tr("Later"), QMessageBox::RejectRole);
#ifdef Q_OS_WIN
    QPushButton *download = nullptr;
    if (!release.installer.isEmpty()) {
        download = dialog.addButton(tr("Install Update"), QMessageBox::AcceptRole);
        dialog.setInformativeText(tr("This downloads the Windows installer and closes the app to run it."));
    }
#endif
    dialog.exec();
    if (dialog.clickedButton() == page)
        QDesktopServices::openUrl(release.page);
#ifdef Q_OS_WIN
    else if (download && dialog.clickedButton() == download)
        install(release);
#endif
}

#ifdef Q_OS_WIN
void Controller::install(const Release &release)
{
    if (!canInstall_()) {
        QMessageBox::information(&window_, tr("Install Update"),
            tr("Finish the current operation and save any prepared JPEGs first. Then check for updates again."));
        return;
    }
    struct Download {
        QTemporaryDir directory{QDir::temp().filePath(QStringLiteral("image-compression-update-XXXXXX"))};
        QFile file{directory.filePath(QStringLiteral("ImageCompression-Setup.exe"))};
        QCryptographicHash hash{QCryptographicHash::Sha256};
        bool failed = false;
        bool canceled = false;
    };
    const auto download = std::make_shared<Download>();
    if (!download->directory.isValid() || !download->file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(&window_, tr("Install Update"), tr("Could not prepare the installer download."));
        return;
    }
    auto req = request(release.installer);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    auto *reply = network_->get(req);
    reply->setReadBufferSize(128 * 1024);
    auto *progress = new QProgressDialog(tr("Downloading the Windows installer…"), tr("Cancel"), 0, 0, &window_);
    progress->setWindowModality(Qt::WindowModal);
    progress->setAutoClose(false);
    progress->setAutoReset(false);
    progress->show();
    check_->setEnabled(false);
    connect(progress, &QProgressDialog::canceled, this, [download, reply] {
        download->canceled = true;
        reply->abort();
    });
    connect(reply, &QNetworkReply::readyRead, this, [reply, download] {
        constexpr qint64 installerLimit = 256 * 1024 * 1024;
        const auto bytes = reply->readAll();
        if (download->file.pos() + bytes.size() > installerLimit || download->file.write(bytes) != bytes.size()) {
            download->failed = true;
            reply->abort();
        } else {
            download->hash.addData(bytes);
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, download, progress, release] {
        progress->hide();
        progress->deleteLater();
        reply->deleteLater();
        check_->setEnabled(true);
        if (download->canceled)
            return;
        const bool verified = !download->failed && reply->error() == QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 200
            && download->hash.result() == release.sha256 && download->file.flush();
        download->file.close();
        if (!verified) {
            QMessageBox::warning(&window_, tr("Install Update"),
                tr("The installer could not be downloaded or verified. You can try again or use the release page."));
            return;
        }
        const auto path = QDir::toNativeSeparators(download->file.fileName());
        // Treat this like an Internet download so Windows can apply its normal security checks.
        QFile zone(path + QStringLiteral(":Zone.Identifier"));
        const QByteArray mark("[ZoneTransfer]\r\nZoneId=3\r\n");
        if (!zone.open(QIODevice::WriteOnly) || zone.write(mark) != mark.size() || !zone.flush()) {
            QMessageBox::warning(&window_, tr("Install Update"), tr("Could not mark the installer as an Internet download. Use the release page instead."));
            return;
        }
        zone.close();
        const auto nativePath = path.toStdWString();
        const auto result = ShellExecuteW(reinterpret_cast<HWND>(window_.winId()), L"open", nativePath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        if (reinterpret_cast<INT_PTR>(result) <= 32) {
            QMessageBox::warning(&window_, tr("Install Update"), tr("Windows did not launch the installer. You can try again or use the release page."));
            return;
        }
        // The installer runs independently and still needs the file after we exit.
        download->directory.setAutoRemove(false);
        window_.close();
    });
}
#endif

} // namespace updates

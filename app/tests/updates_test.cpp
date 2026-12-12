#include "updates.h"

#include <QAction>
#include <QDateTime>
#include <QMainWindow>
#include <QSettings>
#include <QTemporaryDir>
#include <QtTest>

namespace {
const QByteArray releaseJson =
    "{\"tag_name\": \"v1.10.0\", \"draft\": false, \"prerelease\": false, \"assets\": [{"
    "\"name\": \"ImageCompression-Setup-1.10.0-x64.exe\", \"state\": \"uploaded\","
    "\"browser_download_url\": \"https://github.com/DavideCamino/Image_compression/releases/download/"
    "v1.10.0/ImageCompression-Setup-1.10.0-x64.exe\","
    "\"digest\": \"sha256:0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\"}]}";
} // namespace

class UpdatesTest final : public QObject {
    Q_OBJECT

private slots:
    void readsStableReleaseAndWindowsAsset()
    {
        const auto release = updates::parseRelease(releaseJson);
        QVERIFY(release);
        QVERIFY(release->version > QVersionNumber(1, 9, 0));
        QCOMPARE(release->page.toString(), QStringLiteral("https://github.com/DavideCamino/Image_compression/releases/tag/v1.10.0"));
        QVERIFY(!release->installer.isEmpty());
        QCOMPARE(release->sha256.size(), 32);
    }

    void rejectsNonStableOrMalformedReleases()
    {
        QVERIFY(!updates::parseRelease("invalid JSON"));
        QVERIFY(!updates::parseRelease(QByteArray(releaseJson).replace("\"draft\": false", "\"draft\": true")));
        QVERIFY(!updates::parseRelease(QByteArray(releaseJson).replace("\"prerelease\": false", "\"prerelease\": true")));
        QVERIFY(!updates::parseRelease(QByteArray(releaseJson).replace("v1.10.0", "v1.10.0-rc.1")));
    }

    void leavesDownloadPageAvailableWithoutVerifiedInstaller()
    {
        for (const auto &json : {
                 QByteArray(releaseJson).replace("sha256:", "bad:"),
                 QByteArray(releaseJson).replace("github.com", "example.test"),
                 QByteArray(releaseJson).replace("uploaded", "new"),
                 QByteArray(releaseJson).replace("x64.exe", "arm64.exe"),
             }) {
            const auto release = updates::parseRelease(json);
            QVERIFY(release);
            QVERIFY(!release->page.isEmpty());
            QVERIFY(release->installer.isEmpty());
        }
    }

    void remembersAutomaticPreferenceAndKeepsManualCheckAvailable()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("ImageCompressionUpdateTests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, directory.path());
        // No live network calls, even when toggling automatic checks back on.
        QSettings().setValue("updates/lastSuccessfulCheck", QDateTime::currentDateTimeUtc());
        {
            QMainWindow window;
            new updates::Controller(window, [] { return true; });
            auto *automatic = window.findChild<QAction *>(QStringLiteral("automaticUpdates"));
            QVERIFY(automatic);
            QVERIFY(automatic->isChecked());
            automatic->trigger();
            QVERIFY(!automatic->isChecked());
        }
        {
            QMainWindow window;
            new updates::Controller(window, [] { return true; });
            auto *automatic = window.findChild<QAction *>(QStringLiteral("automaticUpdates"));
            auto *manual = window.findChild<QAction *>(QStringLiteral("checkForUpdates"));
            QVERIFY(automatic && manual);
            QVERIFY(!automatic->isChecked());
            QVERIFY(manual->isEnabled());
            automatic->trigger();
            QVERIFY(QSettings().value("updates/automatic").toBool());
        }
    }
};

QTEST_MAIN(UpdatesTest)
#include "updates_test.moc"

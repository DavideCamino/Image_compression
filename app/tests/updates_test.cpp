#include "localization.h"
#include "mainwindow.h"
#include "updates.h"

#include <QAction>
#include <QDateTime>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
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
            MainWindow window;
            window.startUpdateChecks();
            auto *automatic = window.findChild<QAction *>(QStringLiteral("automaticUpdates"));
            QVERIFY(automatic);
            QVERIFY(automatic->isChecked());
            automatic->trigger();
            QVERIFY(!automatic->isChecked());
        }
        {
            MainWindow window;
            window.startUpdateChecks();
            auto *automatic = window.findChild<QAction *>(QStringLiteral("automaticUpdates"));
            auto *manual = window.findChild<QAction *>(QStringLiteral("checkForUpdates"));
            QVERIFY(automatic && manual);
            auto *settings = window.findChild<QMenu *>(QStringLiteral("settingsMenu"));
            QVERIFY(settings && settings->actions().contains(automatic) && settings->actions().contains(manual));
            QVERIFY(!automatic->isChecked());
            QVERIFY(manual->isEnabled());
            automatic->trigger();
            QVERIFY(QSettings().value("updates/automatic").toBool());
        }
    }

    void languageMenuSavesOnlyEnglishOrItalian()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        QCoreApplication::setOrganizationName(QStringLiteral("ImageCompressionUpdateTests"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, directory.path());
        MainWindow window;
        auto *menu = window.findChild<QMenu *>(QStringLiteral("languageMenu"));
        QVERIFY(menu);
        const auto actions = menu->actions();
        QCOMPARE(actions.size(), 2);
        QCOMPARE(actions[0]->text(), QStringLiteral("English"));
        QCOMPARE(actions[1]->text(), QStringLiteral("Italiano"));
        QVERIFY(actions[0]->isChecked());
        QSignalSpy restarted(&window, &MainWindow::restartRequested);
        QTimer::singleShot(0, &window, [&window] {
            if (auto *popup = window.findChild<QMessageBox *>()) {
                auto *later = popup->findChild<QPushButton *>(QStringLiteral("restartLanguageLater"));
                if (later)
                    later->click();
                else
                    popup->reject();
            }
        });
        actions[1]->trigger();
        QCOMPARE(localization::preferredLanguage(), QStringLiteral("it"));
        QCOMPARE(restarted.count(), 0);
        QTimer::singleShot(0, &window, [&window] {
            if (auto *popup = window.findChild<QMessageBox *>()) {
                auto *now = popup->findChild<QPushButton *>(QStringLiteral("restartLanguageNow"));
                if (now && now->isEnabled())
                    now->click();
                else
                    popup->reject();
            }
        });
        actions[1]->trigger();
        QCOMPARE(restarted.count(), 1);
        const auto translator = localization::load(localization::preferredLanguage());
        QVERIFY(translator && QCoreApplication::installTranslator(translator.get()));
        QSettings().setValue("updates/automatic", false);
        MainWindow nextWindow;
        nextWindow.startUpdateChecks();
        const auto *italianMenu = nextWindow.findChild<QMenu *>(QStringLiteral("languageMenu"));
        QVERIFY(italianMenu);
        QCOMPARE(italianMenu->title(), QStringLiteral("&Lingua"));
        QVERIFY(italianMenu->actions()[1]->isChecked());
        const auto *updates = nextWindow.findChild<QAction *>(QStringLiteral("checkForUpdates"));
        QVERIFY(updates);
        QCOMPARE(updates->text(), QStringLiteral("Cerca &aggiornamenti…"));
        QTimer::singleShot(0, &nextWindow, [&nextWindow] {
            if (auto *popup = nextWindow.findChild<QMessageBox *>())
                popup->accept();
        });
        italianMenu->actions()[0]->trigger();
        QCOMPARE(localization::preferredLanguage(), QStringLiteral("en"));
        QVERIFY(!localization::load(localization::preferredLanguage()));
    }

    void aboutShowsDeveloperVersionAndLicenseStatus()
    {
        QCoreApplication::setApplicationVersion(QStringLiteral("9.8.7"));
        MainWindow window;
        auto *about = window.findChild<QAction *>(QStringLiteral("aboutAction"));
        QVERIFY(about);
        QString displayed;
        QTimer::singleShot(0, &window, [&] {
            if (auto *popup = window.findChild<QMessageBox *>()) {
                displayed = popup->text();
                popup->accept();
            }
        });
        about->trigger();
        QVERIFY(displayed.contains(QStringLiteral("9.8.7")));
        QVERIFY(displayed.contains(QStringLiteral("Davide Camino")));
        QVERIFY(displayed.contains(QStringLiteral("License: GPLv3")));
    }
};

QTEST_MAIN(UpdatesTest)
#include "updates_test.moc"

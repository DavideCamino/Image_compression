#include "localization.h"

#include <QActionGroup>
#include <QCoreApplication>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QResource>
#include <QSettings>

#include <utility>

// The catalog is embedded in the static UI library; reference the resource so
// the linker retains it in the application and test binaries.
static void initTranslations()
{
    Q_INIT_RESOURCE(translations);
}

namespace localization {
namespace {
constexpr auto languageKey = "ui/language";

QString text(const char *source)
{
    return QCoreApplication::translate("LanguageMenu", source);
}

class ItalianTranslator final : public QTranslator {
public:
    explicit ItalianTranslator(QJsonObject entries) : entries_(std::move(entries)) {}
    bool isEmpty() const override { return entries_.isEmpty(); }

    QString translate(const char *context, const char *source, const char *, int) const override
    {
        if (!context || !source)
            return {};
        const auto group = QByteArrayView(context);
        if (group == "MainWindow" || group == "BatchWorker" || group == "QObject"
            || group == "LanguageMenu" || group == "QLabel") {
            return entries_.value(QString::fromUtf8(source)).toString();
        }
        // Qt supplies standard dialog button captions through this context.
        if (group == "QPlatformTheme") {
            if (QByteArrayView(source) == "&Yes")
                return QStringLiteral("&Sì");
            if (QByteArrayView(source) == "Yes")
                return QStringLiteral("Sì");
            if (QByteArrayView(source) == "Cancel")
                return QStringLiteral("Annulla");
            if (QByteArrayView(source) == "&Open")
                return QStringLiteral("&Apri");
            if (QByteArrayView(source) == "&Save")
                return QStringLiteral("&Salva");
            if (QByteArrayView(source) == "Close")
                return QStringLiteral("Chiudi");
        }
        return {};
    }

private:
    QJsonObject entries_;
};
} // namespace

QString preferredLanguage()
{
    return QSettings().value(languageKey).toString() == QStringLiteral("it")
        ? QStringLiteral("it") : QStringLiteral("en");
}

std::unique_ptr<QTranslator> load(const QString &language)
{
    if (language != QStringLiteral("it"))
        return {};
    static const bool initialized = [] { initTranslations(); return true; }();
    Q_UNUSED(initialized);
    QFile catalog(QStringLiteral(":/i18n/it.json"));
    if (!catalog.open(QIODevice::ReadOnly))
        return {};
    auto entries = QJsonDocument::fromJson(catalog.readAll()).object();
    if (entries.isEmpty())
        return {};
    return std::make_unique<ItalianTranslator>(std::move(entries));
}

void addLanguageMenu(QMenu &settings, std::function<bool()> canRestart, std::function<void()> restart)
{
    auto *menu = settings.addMenu(text("&Language"));
    menu->setObjectName(QStringLiteral("languageMenu"));
    auto *group = new QActionGroup(menu);
    auto *english = menu->addAction(QStringLiteral("English"));
    auto *italian = menu->addAction(QStringLiteral("Italiano"));
    english->setData(QStringLiteral("en"));
    italian->setData(QStringLiteral("it"));
    const auto selected = preferredLanguage();
    for (auto *action : {english, italian}) {
        group->addAction(action);
        action->setCheckable(true);
        action->setChecked(action->data().toString() == selected);
    }
    auto *window = settings.parentWidget() ? settings.parentWidget()->window() : nullptr;
    QObject::connect(group, &QActionGroup::triggered, menu,
        [window, activeLanguage = selected, canRestart = std::move(canRestart), restart = std::move(restart)](QAction *action) {
            const auto chosen = action->data().toString();
            QSettings().setValue(languageKey, chosen);
            if (chosen == activeLanguage)
                return;

            const bool ready = canRestart();
            QMessageBox dialog(QMessageBox::Information, text("Language"),
                text("Restart Image Compression to apply the selected language."), QMessageBox::NoButton, window);
            dialog.setInformativeText(ready
                ? text("Restarting clears the current list. It does not delete any files.")
                : text("Finish the current operation and save any prepared JPEGs before restarting."));
            auto *now = dialog.addButton(text("Restart Now"), QMessageBox::AcceptRole);
            now->setObjectName(QStringLiteral("restartLanguageNow"));
            now->setEnabled(ready);
            auto *later = dialog.addButton(text("Later"), QMessageBox::RejectRole);
            later->setObjectName(QStringLiteral("restartLanguageLater"));
            dialog.setDefaultButton(later);
            dialog.exec();
            if (dialog.clickedButton() == now && canRestart())
                restart();
        });
}
} // namespace localization

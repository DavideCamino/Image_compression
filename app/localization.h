#pragma once

#include <QString>
#include <QTranslator>

#include <functional>
#include <memory>

class QMenu;

namespace localization {
// English is the built-in source language; it does not need a translator.
QString preferredLanguage();
std::unique_ptr<QTranslator> load(const QString &language);
void addLanguageMenu(QMenu &settings, std::function<bool()> canRestart, std::function<void()> restart);
} // namespace localization

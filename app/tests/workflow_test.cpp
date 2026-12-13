#include "localization.h"
#include "mainwindow.h"

#include <QAction>
#include <QComboBox>
#include <QDir>
#include <QDragEnterEvent>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QSettings>
#include <QSplitter>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QtTest>

#include <memory>

namespace {

class FakeDialogs final : public Dialogs {
public:
    QStringList inputs;
    QStringList destinations;
    QStringList calls;
    QStringList warnings;
    QStringList saveErrors;
    QList<int> clearCounts;
    bool clearSaved = false;

    QStringList chooseInputs(QWidget *) override
    {
        calls << "add";
        return inputs;
    }

    QString chooseDestination(QWidget *) override
    {
        calls << "destination";
        return destinations.isEmpty() ? QString{} : destinations.takeFirst();
    }

    void showWarnings(QWidget *, const QStringList &messages) override
    {
        calls << "warnings";
        warnings = messages;
    }

    void showSaveErrors(QWidget *, const QStringList &messages) override
    {
        calls << "save errors";
        saveErrors = messages;
    }

    bool askClearSaved(QWidget *, int count) override
    {
        calls << "clear";
        clearCounts << count;
        return clearSaved;
    }
};

QString fixture(const QString &name)
{
    return QDir(QString::fromUtf8(IMAGE_COMPRESSION_FIXTURES)).filePath(name);
}

QByteArray readBytes(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray{};
}

bool writeBytes(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly | QIODevice::Truncate)
        && file.write(bytes) == bytes.size() && file.flush();
}

bool cellContains(QTableWidget *table, int row, int column, const QString &text)
{
    const auto *item = table->item(row, column);
    return item && item->text().contains(text, Qt::CaseInsensitive);
}

} // namespace

class WorkflowTest final : public QObject {
    Q_OBJECT

private slots:
    void init();
    void cleanup();
    void combinedWarningsPrecedeDestination();
    void cancelledDestinationCanRetryWithoutSource();
    void clearingMixedBatchKeepsFailedRows();
    void cleanBatchSkipsWarnings();
    void italianWorkflowShowsTranslatedNotices();
    void languageRestartKeepsPreparedJpegs();
    void localDropAndCustomTarget();
    void destinationFailureIsReportedSeparately();
    void removeMultipleSelectedRows();
    void previewTracksMostRecentSelection();
    void previewResizesAndClears();
    void invalidCustomSizeDisablesConversion_data();
    void invalidCustomSizeDisablesConversion();

private:
    void addInputs(const QStringList &paths)
    {
        dialogs.inputs = paths;
        addButton->click();
    }

    FakeDialogs dialogs;
    std::unique_ptr<MainWindow> window;
    QPushButton *addButton = nullptr;
    QPushButton *removeButton = nullptr;
    QPushButton *convertButton = nullptr;
    QPushButton *saveButton = nullptr;
    QTableWidget *fileTable = nullptr;
    QComboBox *sizePreset = nullptr;
    QLineEdit *customSize = nullptr;
    QComboBox *customUnit = nullptr;
};

void WorkflowTest::init()
{
    dialogs = FakeDialogs{};
    window = std::make_unique<MainWindow>(dialogs);
    addButton = window->findChild<QPushButton *>("addButton");
    removeButton = window->findChild<QPushButton *>("removeButton");
    convertButton = window->findChild<QPushButton *>("convertButton");
    saveButton = window->findChild<QPushButton *>("saveButton");
    fileTable = window->findChild<QTableWidget *>("fileTable");
    sizePreset = window->findChild<QComboBox *>("sizePreset");
    customSize = window->findChild<QLineEdit *>("customSize");
    customUnit = window->findChild<QComboBox *>("customUnit");
    QVERIFY(addButton && removeButton && convertButton && saveButton);
    QVERIFY(fileTable && sizePreset && customSize && customUnit);
    QCOMPARE(fileTable->columnCount(), 2);
    window->show();
}

void WorkflowTest::cleanup()
{
    window.reset();
}

void WorkflowTest::combinedWarningsPrecedeDestination()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const QString broken = directory.filePath("broken.jpg");
    QVERIFY(writeBytes(broken, "not an image"));
    const QString animated = fixture("two-frames.webp");
    const QString multipage = fixture("two-pages.tiff");
    QVERIFY(QFileInfo::exists(animated));
    QVERIFY(QFileInfo::exists(multipage));
    addInputs({animated, broken, multipage});
    QTRY_COMPARE(fileTable->rowCount(), 3);
    QVERIFY(convertButton->isEnabled());

    // No destination is queued, so the first picker is cancelled.
    convertButton->click();
    QTRY_VERIFY(saveButton->isEnabled());
    QCOMPARE(dialogs.calls, (QStringList{"add", "warnings", "destination"}));
    const QString warning = dialogs.warnings.join('\n');
    const qsizetype frame = warning.indexOf("two-frames.webp");
    const qsizetype failure = warning.indexOf("broken.jpg");
    const qsizetype page = warning.indexOf("two-pages.tiff");
    QVERIFY2(frame >= 0 && frame < failure && failure < page, qPrintable(warning));
    QVERIFY(cellContains(fileTable, 0, 1, "Ready"));
    QVERIFY(cellContains(fileTable, 1, 1, "Failed"));
    QVERIFY(cellContains(fileTable, 2, 1, "Ready"));
}

void WorkflowTest::cancelledDestinationCanRetryWithoutSource()
{
    QTemporaryDir inputs;
    QTemporaryDir destination;
    QVERIFY(inputs.isValid() && destination.isValid());
    const QString source = inputs.filePath("staged.jpg");
    const QString compress = destination.filePath("Compress");
    const QString output = QDir(compress).filePath("staged.jpg");
    const QByteArray original = readBytes(fixture("orientation-6.jpg"));
    QVERIFY(!original.isEmpty());
    QVERIFY(writeBytes(source, original));
    dialogs.destinations = {QString{}, destination.path()};
    addInputs({source});
    QTRY_VERIFY(convertButton->isEnabled());

    convertButton->click();
    QTRY_VERIFY(saveButton->isEnabled());
    QCOMPARE(dialogs.calls, (QStringList{"add", "destination"}));
    QVERIFY(!QFileInfo::exists(compress));
    QCOMPARE(readBytes(source), original);
    QVERIFY(cellContains(fileTable, 0, 1, "Ready"));

    // A second source read could not succeed after this point.
    QVERIFY(QFile::remove(source));
    saveButton->click();
    QTRY_VERIFY(cellContains(fileTable, 0, 1, "Saved") && !dialogs.clearCounts.isEmpty());
    QCOMPARE(dialogs.calls, (QStringList{"add", "destination", "destination", "clear"}));
    QCOMPARE(dialogs.clearCounts, QList<int>{1});
    QCOMPARE(readBytes(output), original);
    QCOMPARE(QDir(compress).entryList(QDir::Files), QStringList{"staged.jpg"});
}

void WorkflowTest::clearingMixedBatchKeepsFailedRows()
{
    QTemporaryDir inputs;
    QTemporaryDir destination;
    QVERIFY(inputs.isValid() && destination.isValid());
    const QString broken = inputs.filePath("broken.jpg");
    const QByteArray corrupt = "not an image";
    QVERIFY(writeBytes(broken, corrupt));
    const QString animated = inputs.filePath("two-frames.webp");
    const QByteArray webp = readBytes(fixture("two-frames.webp"));
    QVERIFY(!webp.isEmpty());
    QVERIFY(writeBytes(animated, webp));
    addInputs({animated, broken});
    QTRY_COMPARE(fileTable->rowCount(), 2);
    dialogs.destinations = {destination.path()};
    dialogs.clearSaved = true;

    convertButton->click();
    QTRY_COMPARE(fileTable->rowCount(), 1);
    QCOMPARE(dialogs.calls, (QStringList{"add", "warnings", "destination", "clear"}));
    QCOMPARE(dialogs.clearCounts, QList<int>{1});
    QVERIFY(cellContains(fileTable, 0, 0, "broken.jpg"));
    QVERIFY(cellContains(fileTable, 0, 1, "Failed"));
    QCOMPARE(QDir(destination.filePath("Compress")).entryList(QDir::Files),
             QStringList{"two-frames.jpg"});
    QVERIFY(readBytes(destination.filePath("Compress/two-frames.jpg")).startsWith("\xff\xd8"));
    QCOMPARE(readBytes(animated), webp);
    QCOMPARE(readBytes(broken), corrupt);
}

void WorkflowTest::cleanBatchSkipsWarnings()
{
    QTemporaryDir destination;
    QVERIFY(destination.isValid());
    const QString source = fixture("alpha.png");
    QVERIFY(QFileInfo::exists(source));
    addInputs({source});
    QTRY_VERIFY(convertButton->isEnabled());
    dialogs.destinations = {destination.path()};

    convertButton->click();
    QTRY_VERIFY(cellContains(fileTable, 0, 1, "Saved") && !dialogs.clearCounts.isEmpty());
    QCOMPARE(dialogs.calls, (QStringList{"add", "destination", "clear"}));
    QCOMPARE(dialogs.clearCounts, QList<int>{1});
    QCOMPARE(fileTable->rowCount(), 1); // The fake declined the clear prompt.
    QVERIFY(readBytes(destination.filePath("Compress/alpha.jpg")).startsWith("\xff\xd8"));
}

void WorkflowTest::italianWorkflowShowsTranslatedNotices()
{
    const auto translator = localization::load(QStringLiteral("it"));
    QVERIFY(translator && QCoreApplication::installTranslator(translator.get()));
    FakeDialogs italianDialogs;
    MainWindow translated(italianDialogs);
    translated.show();
    auto *add = translated.findChild<QPushButton *>(QStringLiteral("addButton"));
    auto *convert = translated.findChild<QPushButton *>(QStringLiteral("convertButton"));
    auto *table = translated.findChild<QTableWidget *>(QStringLiteral("fileTable"));
    auto *preview = translated.findChild<QLabel *>(QStringLiteral("imagePreview"));
    QVERIFY(add && convert && table && preview);
    QCOMPARE(add->text(), QStringLiteral("&Aggiungi…"));
    QCOMPARE(preview->accessibleName(), QStringLiteral("Anteprima dell’immagine originale"));
    italianDialogs.inputs = {fixture("two-frames.webp")};
    add->click();
    QTRY_VERIFY(convert->isEnabled());
    QCOMPARE(table->item(0, 1)->text(), QStringLiteral("In coda"));
    convert->click();
    QTRY_COMPARE(italianDialogs.calls, (QStringList{"add", "warnings", "destination"}));
    QCOMPARE(table->item(0, 1)->text(), QStringLiteral("Pronto (con avviso)"));
    QVERIFY(italianDialogs.warnings.join(u'\n').contains(QStringLiteral("primo fotogramma")));
}

void WorkflowTest::languageRestartKeepsPreparedJpegs()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory.path());
    QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, directory.path());
    addInputs({fixture("alpha.png")});
    QTRY_VERIFY(convertButton->isEnabled());
    convertButton->click();
    // The destination chooser was canceled, leaving a staged JPEG.
    QTRY_VERIFY(saveButton->isEnabled());
    auto *menu = window->findChild<QMenu *>(QStringLiteral("languageMenu"));
    QVERIFY(menu);
    QSignalSpy restarted(window.get(), &MainWindow::restartRequested);
    bool blocked = false;
    QTimer::singleShot(0, window.get(), [&] {
        if (auto *popup = window->findChild<QMessageBox *>()) {
            const auto *now = popup->findChild<QPushButton *>(QStringLiteral("restartLanguageNow"));
            blocked = now && !now->isEnabled();
            popup->reject();
        }
    });
    menu->actions()[1]->trigger();
    QVERIFY(blocked);
    QCOMPARE(restarted.count(), 0);
    QVERIFY(saveButton->isEnabled());
}

void WorkflowTest::localDropAndCustomTarget()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto source = directory.filePath(QStringLiteral("caf\u00e9 photo.png"));
    QVERIFY(QFile::copy(fixture("alpha.png"), source));

    QMimeData mime;
    mime.setUrls({QUrl::fromLocalFile(source), QUrl(QStringLiteral("https://example.test/no.png"))});
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    QDragEnterEvent enter(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
#else
    QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
#endif
    QApplication::sendEvent(window.get(), &enter);
    QVERIFY(enter.isAccepted());
    QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(window.get(), &drop);
    QVERIFY(drop.isAccepted());
    QTRY_COMPARE(fileTable->rowCount(), 1);
    QCOMPARE(fileTable->item(0, 0)->text(), source);

    sizePreset->setCurrentIndex(sizePreset->count() - 1);
    customSize->setText(QStringLiteral("0.001")); // 0.001 KB = one byte.
    QVERIFY(convertButton->isEnabled());
    dialogs.destinations = {directory.path()};
    convertButton->click();
    QTRY_VERIFY(cellContains(fileTable, 0, 1, "Saved") && !dialogs.clearCounts.isEmpty());
    QCOMPARE(dialogs.calls, (QStringList{"warnings", "destination", "clear"}));
    QCOMPARE(dialogs.warnings.size(), 1);
    const auto output = directory.filePath(QStringLiteral("Compress/caf\u00e9 photo.jpg"));
    QVERIFY(readBytes(output).startsWith("\xff\xd8"));
}

void WorkflowTest::destinationFailureIsReportedSeparately()
{
    QTemporaryDir destination;
    QVERIFY(destination.isValid());
    const QString blocked = destination.filePath("Compress");
    const QByteArray existing = "not a directory";
    QVERIFY(writeBytes(blocked, existing));
    const QString source = fixture("alpha.png");
    QVERIFY(QFileInfo::exists(source));
    addInputs({source});
    QTRY_VERIFY(convertButton->isEnabled());
    dialogs.destinations = {destination.path()};

    convertButton->click();
    QTRY_VERIFY(!dialogs.saveErrors.isEmpty() && saveButton->isEnabled());
    QCOMPARE(dialogs.calls, (QStringList{"add", "destination", "save errors"}));
    QCOMPARE(fileTable->rowCount(), 1);
    QVERIFY(cellContains(fileTable, 0, 1, "Failed"));
    QCOMPARE(readBytes(blocked), existing);
}

void WorkflowTest::removeMultipleSelectedRows()
{
    QTemporaryDir inputs;
    QVERIFY(inputs.isValid());
    const QStringList names{"first.png", "keep.png", "last.png"};
    const QByteArray png = readBytes(fixture("alpha.png"));
    QVERIFY(!png.isEmpty());
    QStringList paths;
    for (const QString &name : names) {
        const QString path = inputs.filePath(name);
        QVERIFY(writeBytes(path, png));
        paths << path;
    }
    addInputs(paths);
    QTRY_COMPARE(fileTable->rowCount(), 3);

    QTest::mouseClick(fileTable->viewport(), Qt::LeftButton, Qt::NoModifier,
                      fileTable->visualItemRect(fileTable->item(0, 0)).center());
    QTest::mouseClick(fileTable->viewport(), Qt::LeftButton, Qt::ControlModifier,
                      fileTable->visualItemRect(fileTable->item(2, 0)).center());
    QVERIFY(removeButton->isEnabled());
    removeButton->click();

    QTRY_COMPARE(fileTable->rowCount(), 1);
    QVERIFY(cellContains(fileTable, 0, 0, "keep.png"));
    for (const QString &path : paths)
        QCOMPARE(readBytes(path), png);
    QCOMPARE(dialogs.calls, QStringList{"add"});
}

void WorkflowTest::previewTracksMostRecentSelection()
{
    auto *preview = window->findChild<QLabel *>("imagePreview");
    QVERIFY(preview);
    addInputs({fixture("two-frames.webp"), fixture("two-pages.tiff"), fixture("alpha.png")});
    QTRY_COMPARE(fileTable->rowCount(), 3);
    QTRY_VERIFY(addButton->isEnabled());

    const auto clickRow = [this](int row, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        QTest::mouseClick(fileTable->viewport(), Qt::LeftButton, modifiers,
                          fileTable->visualItemRect(fileTable->item(row, 0)).center());
    };
    const auto previewColor = [preview] {
        const auto image = preview->pixmap().toImage();
        return image.isNull() ? QColor{} : image.pixelColor(image.width() / 2, image.height() / 2);
    };
    clickRow(1);
    QTRY_COMPARE(previewColor(), QColor(32, 192, 48)); // TIFF first page.
    clickRow(0, Qt::ControlModifier);
    QCOMPARE(fileTable->selectionModel()->selectedRows().size(), 2);
    QTRY_COMPARE(previewColor(), QColor(32, 48, 224)); // WebP first frame, even though row 0 is above row 1.
    clickRow(0, Qt::ControlModifier);
    QTRY_COMPARE(previewColor(), QColor(32, 192, 48)); // Falls back to the remaining TIFF.

    // Rapid replacement selections must finish on the last row, not an earlier decode.
    clickRow(0);
    clickRow(2);
    clickRow(1);
    QTRY_COMPARE(previewColor(), QColor(32, 192, 48));
    addInputs({fixture("orientation-6.jpg")});
    QTRY_COMPARE(fileTable->rowCount(), 4);
    QCOMPARE(fileTable->selectionModel()->selectedRows().size(), 1);
    QCOMPARE(previewColor(), QColor(32, 192, 48));

    // A range selection should preview its newly selected endpoint.
    clickRow(3, Qt::ShiftModifier);
    QTRY_VERIFY(preview->pixmap().height() > preview->pixmap().width());
}

void WorkflowTest::previewResizesAndClears()
{
    auto *preview = window->findChild<QLabel *>("imagePreview");
    auto *splitter = window->findChild<QSplitter *>("previewSplitter");
    QVERIFY(preview && splitter);
    QCOMPARE(splitter->indexOf(fileTable), 0);
    QCOMPARE(splitter->indexOf(preview), 1);
    QVERIFY(!preview->text().isEmpty());

    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto invalid = directory.filePath("invalid.jpg");
    QVERIFY(writeBytes(invalid, "not an image"));
    addInputs({fixture("alpha.png"), invalid});
    QTRY_COMPARE(fileTable->rowCount(), 2);
    QTRY_VERIFY(addButton->isEnabled());
    const auto selectRow = [this](int row) {
        fileTable->selectionModel()->setCurrentIndex(fileTable->model()->index(row, 0),
            QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    };
    selectRow(0);
    QCOMPARE(fileTable->selectionModel()->selectedRows().size(), 1);
    QTRY_VERIFY2(!preview->pixmap().isNull(), qPrintable(preview->text() + " " + preview->toolTip()));
    splitter->setSizes({550, 150});
    const auto narrow = preview->pixmap().deviceIndependentSize();
    const auto tableWide = fileTable->width();
    splitter->setSizes({300, 400});
    const auto wide = preview->pixmap().deviceIndependentSize();
    QVERIFY(wide.width() > narrow.width());
    QVERIFY(fileTable->width() < tableWide);
    QVERIFY(wide.width() <= preview->width());
    QVERIFY(wide.height() <= preview->height());
    QVERIFY(qAbs(wide.width() - 3 * wide.height()) <= 3);

    selectRow(1);
    QTRY_COMPARE(preview->text(), QStringLiteral("Preview unavailable."));
    QVERIFY(!preview->toolTip().isEmpty());
    QVERIFY(convertButton->isEnabled());
    QCOMPARE(dialogs.calls, QStringList({"add"}));
    removeButton->click();
    QTRY_COMPARE(fileTable->rowCount(), 1);
    QCOMPARE(preview->text(), QStringLiteral("Select an image to preview."));
    QVERIFY(preview->pixmap().isNull());
}

void WorkflowTest::invalidCustomSizeDisablesConversion_data()
{
    QTest::addColumn<QString>("input");
    QTest::newRow("empty") << QString{};
    QTest::newRow("zero") << QStringLiteral("0");
    QTest::newRow("not numeric") << QStringLiteral("abc");
    QTest::newRow("overflow") << QStringLiteral("999999999999999999999999999999");
}

void WorkflowTest::invalidCustomSizeDisablesConversion()
{
    QFETCH(QString, input);
    const QString source = fixture("alpha.png");
    QVERIFY(QFileInfo::exists(source));
    QVERIFY(!convertButton->isEnabled());
    addInputs({source});
    QTRY_VERIFY(convertButton->isEnabled());
    QCOMPARE(fileTable->rowCount(), 1);

    sizePreset->setCurrentIndex(sizePreset->count() - 1);
    QVERIFY(customSize->isVisible() && customUnit->isVisible());
    customSize->setText("50");
    QVERIFY(convertButton->isEnabled());
    customSize->setText(input);
    QVERIFY(!convertButton->isEnabled());
    QVERIFY(!saveButton->isEnabled());
    QCOMPARE(fileTable->rowCount(), 1);
    QCOMPARE(dialogs.calls, QStringList{"add"});

    customSize->setText("50");
    QVERIFY(convertButton->isEnabled());
}

QTEST_MAIN(WorkflowTest)
#include "workflow_test.moc"

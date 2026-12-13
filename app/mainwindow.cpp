#include "mainwindow.h"

#include "batchworker.h"
#include "localization.h"
#include "updates.h"
#include "image-compression-bridge/src/lib.rs.h"
#include <rust/cxx.h>

#include <QAction>
#include <QCloseEvent>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QPixmap>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QSet>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace core = image_compression;

class PreviewPane final : public QLabel {
public:
    explicit PreviewPane(QWidget *parent) : QLabel(parent)
    {
        setObjectName(QStringLiteral("imagePreview"));
        setAccessibleName(tr("Source image preview"));
        setAlignment(Qt::AlignCenter);
        setTextFormat(Qt::PlainText);
        setWordWrap(true);
        setFrameShape(QFrame::StyledPanel);
        setMargin(8);
        setMinimumSize(120, 100);
        setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
    }

    void showMessage(const QString &message, const QString &detail = {})
    {
        thumbnail_ = {};
        setToolTip(detail);
        setText(message);
    }

    void showImage(const QImage &image)
    {
        thumbnail_ = QPixmap::fromImage(image);
        setToolTip({});
        fitImage();
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QLabel::resizeEvent(event);
        fitImage();
    }

private:
    void fitImage()
    {
        if (thumbnail_.isNull())
            return;
        const auto size = contentsRect().marginsRemoved(QMargins(margin(), margin(), margin(), margin())).size();
        if (size.isEmpty())
            return;
        const auto dpr = devicePixelRatioF();
        auto scaled = thumbnail_.scaled(size * dpr, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        scaled.setDevicePixelRatio(dpr);
        setPixmap(scaled);
    }

    QPixmap thumbnail_;
};

namespace {
constexpr auto idRole = Qt::UserRole;

class NativeDialogs final : public Dialogs {
public:
    QStringList chooseInputs(QWidget *parent) override
    {
        return QFileDialog::getOpenFileNames(parent, QObject::tr("Add images"), {},
            QObject::tr("Images (*.png *.jpg *.jpeg *.webp *.tif *.tiff *.PNG *.JPG *.JPEG *.WEBP *.TIF *.TIFF);;All files (*)"));
    }

    QString chooseDestination(QWidget *parent) override
    {
        return QFileDialog::getExistingDirectory(parent,
            QObject::tr("Choose where to create or reuse the Compress folder"));
    }

    void showWarnings(QWidget *parent, const QStringList &messages) override
    {
        showMessages(parent, QObject::tr("Conversion warnings"),
                     QObject::tr("Review these messages before saving. Any JPEGs that were produced can still be saved."),
                     messages);
    }

    void showSaveErrors(QWidget *parent, const QStringList &messages) override
    {
        showMessages(parent, QObject::tr("Some results could not be saved"),
                     QObject::tr("Unsaved results remain ready to retry."), messages);
    }

    bool askClearSaved(QWidget *parent, int count) override
    {
        const auto text = count == 1
            ? QObject::tr("Remove the saved entry from the list? No files will be deleted.")
            : QObject::tr("Remove the %1 saved entries from the list? No files will be deleted.").arg(count);
        return QMessageBox::question(parent, QObject::tr("Clear saved entries?"), text,
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
    }

private:
    static void showMessages(QWidget *parent, const QString &title, const QString &summary,
                             const QStringList &messages)
    {
        QDialog dialog(parent);
        dialog.setWindowTitle(title);
        auto *layout = new QVBoxLayout(&dialog);
        auto *label = new QLabel(summary, &dialog);
        label->setWordWrap(true);
        layout->addWidget(label);
        auto *text = new QPlainTextEdit(messages.join(u'\n'), &dialog);
        text->setReadOnly(true);
        layout->addWidget(text);
        auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok, &dialog);
        QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
        layout->addWidget(buttons);
        dialog.resize(640, 280);
        dialog.exec();
    }
};

Dialogs &nativeDialogs()
{
    static NativeDialogs dialogs;
    return dialogs;
}

QStringList localDropPaths(const QMimeData *data)
{
    QStringList files;
    for (const auto &url : data->urls()) {
        if (url.isLocalFile() && !url.toLocalFile().isEmpty())
            files.append(url.toLocalFile());
    }
    return files;
}

QString statusText(const RowView &row)
{
    switch (row.status) {
    case RowStatus::Queued: return QObject::tr("Queued");
    case RowStatus::Ready: return row.warned ? QObject::tr("Ready (warning)") : QObject::tr("Ready");
    case RowStatus::ConversionFailed: return QObject::tr("Conversion Failed");
    case RowStatus::Saved: return row.warned ? QObject::tr("Saved (warning)") : QObject::tr("Saved");
    case RowStatus::SaveFailed: return QObject::tr("Save Failed (retry available)");
    }
    Q_UNREACHABLE();
}
} // namespace

MainWindow::MainWindow(QWidget *parent) : MainWindow(nativeDialogs(), parent) {}

MainWindow::MainWindow(Dialogs &dialogs, QWidget *parent)
    : QMainWindow(parent), dialogs_(dialogs), worker_(new BatchWorker)
{
    buildUi();
    worker_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, worker_, &QObject::deleteLater);
    connect(worker_, &BatchWorker::completed, this, &MainWindow::finished, Qt::QueuedConnection);
    connect(worker_, &BatchWorker::previewReady, this, &MainWindow::showPreview, Qt::QueuedConnection);
    connect(worker_, &BatchWorker::progress, this,
        [this](int index, int total, const QString &source) {
            if (work_ != Work::Convert)
                return;
            progress_->setRange(0, total);
            progress_->setValue(index - 1);
            status_->setText(tr("Converting %1 of %2: %3").arg(index).arg(total).arg(QFileInfo(source).fileName()));
            status_->setToolTip(source);
        }, Qt::QueuedConnection);
    thread_.start();
    setWork(Work::Idle, tr("Add image files or drop them here to get started."));
}

MainWindow::~MainWindow()
{
    thread_.quit();
    thread_.wait();
}

void MainWindow::startUpdateChecks()
{
    new updates::Controller(*this, *settingsMenu_, [this] { return work_ == Work::Idle && !pendingSaves_; });
}

void MainWindow::buildUi()
{
    setWindowTitle(tr("Image Compression"));
    resize(760, 460);
    setAcceptDrops(true);

    settingsMenu_ = menuBar()->addMenu(tr("&Settings"));
    settingsMenu_->setObjectName(QStringLiteral("settingsMenu"));
    localization::addLanguageMenu(*settingsMenu_, [this] { return work_ == Work::Idle && !pendingSaves_; },
        [this] { emit restartRequested(); });
    auto *about = menuBar()->addAction(tr("&About"));
    about->setObjectName(QStringLiteral("aboutAction"));
    connect(about, &QAction::triggered, this, [this] {
        QMessageBox::information(this, tr("About Image Compression"),
            tr("Image Compression\nVersion: %1\nDeveloper: %2\nLicense: GPLv3")
                .arg(QCoreApplication::applicationVersion(), QStringLiteral("Davide Camino")));
    });

    auto *panel = new QWidget(this);
    auto *layout = new QVBoxLayout(panel);
    auto *fileActions = new QHBoxLayout;
    addButton_ = new QPushButton(tr("&Add…"), panel);
    removeButton_ = new QPushButton(tr("&Remove selected"), panel);
    addButton_->setObjectName(QStringLiteral("addButton"));
    removeButton_->setObjectName(QStringLiteral("removeButton"));
    fileActions->addWidget(addButton_);
    fileActions->addWidget(removeButton_);
    fileActions->addStretch();
    layout->addLayout(fileActions);

    auto *splitter = new QSplitter(Qt::Horizontal, panel);
    splitter->setObjectName(QStringLiteral("previewSplitter"));
    splitter->setChildrenCollapsible(false);
    preview_ = new PreviewPane(splitter);
    preview_->showMessage(tr("Select an image to preview."));
    fileTable_ = new QTableWidget(0, 2, splitter);
    fileTable_->setObjectName(QStringLiteral("fileTable"));
    fileTable_->setHorizontalHeaderLabels({tr("Source image"), tr("Status")});
    fileTable_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    fileTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    fileTable_->verticalHeader()->hide();
    fileTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fileTable_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    fileTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fileTable_->setAcceptDrops(false);
    fileTable_->viewport()->setAcceptDrops(false);
    splitter->addWidget(fileTable_);
    splitter->addWidget(preview_);
    splitter->setSizes({500, 250});
    layout->addWidget(splitter, 1);

    auto *settings = new QHBoxLayout;
    auto *sizeLabel = new QLabel(tr("Target per image:"), panel);
    sizePreset_ = new QComboBox(panel);
    sizePreset_->setObjectName(QStringLiteral("sizePreset"));
    sizeLabel->setBuddy(sizePreset_);
    sizePreset_->addItem(tr("100 KB"), 100'000);
    sizePreset_->addItem(tr("250 KB"), 250'000);
    sizePreset_->addItem(tr("500 KB"), 500'000);
    sizePreset_->addItem(tr("1 MB"), 1'000'000);
    sizePreset_->addItem(tr("2 MB"), 2'000'000);
    sizePreset_->addItem(tr("Custom"), 0);
    sizePreset_->setCurrentIndex(sizePreset_->findData(static_cast<int>(core::default_target_bytes())));
    customSize_ = new QLineEdit(panel);
    customSize_->setObjectName(QStringLiteral("customSize"));
    customSize_->setAccessibleName(tr("Custom target size"));
    customSize_->setPlaceholderText(tr("e.g. 1.5"));
    customSize_->setMaxLength(40);
    customSize_->setMaximumWidth(145);
    customUnit_ = new QComboBox(panel);
    customUnit_->setObjectName(QStringLiteral("customUnit"));
    customUnit_->setAccessibleName(tr("Custom target size unit"));
    customUnit_->addItem(tr("KB"), false);
    customUnit_->addItem(tr("MB"), true);
    convertButton_ = new QPushButton(tr("&Convert"), panel);
    convertButton_->setObjectName(QStringLiteral("convertButton"));
    saveButton_ = new QPushButton(tr("&Save…"), panel);
    saveButton_->setObjectName(QStringLiteral("saveButton"));
    settings->addWidget(sizeLabel);
    settings->addWidget(sizePreset_);
    settings->addWidget(customSize_);
    settings->addWidget(customUnit_);
    settings->addStretch();
    settings->addWidget(convertButton_);
    settings->addWidget(saveButton_);
    layout->addLayout(settings);
    sizeError_ = new QLabel(tr("Enter a positive decimal size that equals a whole number of bytes."), panel);
    sizeError_->setWordWrap(true);
    layout->addWidget(sizeError_);

    progress_ = new QProgressBar(panel);
    progress_->setAccessibleName(tr("Batch progress"));
    layout->addWidget(progress_);
    status_ = new QLabel(panel);
    status_->setTextFormat(Qt::PlainText);
    status_->setWordWrap(true);
    layout->addWidget(status_);
    setCentralWidget(panel);

    connect(addButton_, &QPushButton::clicked, this, [this] { addFiles(dialogs_.chooseInputs(this)); });
    connect(removeButton_, &QPushButton::clicked, this, &MainWindow::removeSelected);
    connect(convertButton_, &QPushButton::clicked, this, &MainWindow::convert);
    connect(saveButton_, &QPushButton::clicked, this, [this] { chooseAndSave(); });
    connect(fileTable_, &QTableWidget::itemSelectionChanged, this, [this] {
        selectionChanged();
        updateControls();
    });
    connect(sizePreset_, &QComboBox::currentIndexChanged, this, &MainWindow::updateControls);
    connect(customSize_, &QLineEdit::textChanged, this, &MainWindow::updateControls);
    connect(customUnit_, &QComboBox::currentIndexChanged, this, &MainWindow::updateControls);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (work_ != Work::Idle) {
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event)
{
    if (work_ == Work::Idle && !localDropPaths(event->mimeData()).isEmpty())
        event->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *event)
{
    const auto files = localDropPaths(event->mimeData());
    if (work_ == Work::Idle && !files.isEmpty()) {
        event->acceptProposedAction();
        addFiles(files);
    }
}

void MainWindow::addFiles(const QStringList &files)
{
    if (work_ != Work::Idle || files.isEmpty())
        return;
    setWork(Work::Add, tr("Adding files…"));
    QMetaObject::invokeMethod(worker_, [worker = worker_, files] { worker->add(files); }, Qt::QueuedConnection);
}

QList<quint64> MainWindow::selectedIds() const
{
    QList<quint64> ids;
    for (const auto &index : fileTable_->selectionModel()->selectedRows(0))
        ids.append(index.data(idRole).toULongLong());
    return ids;
}

void MainWindow::selectionChanged()
{
    const auto selected = selectedIds();
    const QSet<quint64> selectedSet(selected.begin(), selected.end());
    selectionHistory_.removeIf([&](quint64 id) { return !selectedSet.contains(id); });
    const QSet<quint64> previous(selectionHistory_.begin(), selectionHistory_.end());
    const auto *current = fileTable_->item(fileTable_->currentRow(), 0);
    const auto focus = current ? std::optional<quint64>(current->data(idRole).toULongLong()) : std::nullopt;
    for (const auto id : selected) {
        if (id != focus && !previous.contains(id))
            selectionHistory_.append(id);
    }
    // For range selection, prefer the newly selected current row over the other new rows.
    if (focus && selectedSet.contains(*focus) && !previous.contains(*focus))
        selectionHistory_.append(*focus);

    const auto desired = selectionHistory_.isEmpty()
        ? std::nullopt : std::optional<quint64>(selectionHistory_.last());
    if (previewId_ != desired) {
        previewId_ = desired;
        previewNeedsLoad_ = desired.has_value();
        preview_->showMessage(desired ? tr("Loading preview…") : tr("Select an image to preview."));
        requestPreview();
    }
}

void MainWindow::requestPreview()
{
    // Keep at most one decode queued so rapid selection changes cannot build a backlog.
    if (previewInFlight_ || !previewNeedsLoad_ || !previewId_ || work_ != Work::Idle)
        return;
    previewInFlight_ = true;
    QMetaObject::invokeMethod(worker_, [worker = worker_, id = *previewId_] {
        worker->preview(id);
    }, Qt::QueuedConnection);
}

void MainWindow::showPreview(quint64 id, const QImage &image, const QString &error)
{
    previewInFlight_ = false;
    if (id != previewId_) {
        requestPreview();
        return;
    }
    previewNeedsLoad_ = false;
    if (image.isNull()) {
        preview_->showMessage(tr("Preview unavailable."), error);
    } else {
        preview_->showImage(image);
    }
}

void MainWindow::removeSelected()
{
    const auto ids = selectedIds();
    if (work_ != Work::Idle || ids.isEmpty())
        return;
    setWork(Work::Remove, tr("Removing selected entries…"));
    QMetaObject::invokeMethod(worker_, [worker = worker_, ids] { worker->remove(ids); }, Qt::QueuedConnection);
}

std::optional<quint64> MainWindow::targetBytes() const
{
    if (const auto preset = sizePreset_->currentData().toULongLong(); preset != 0)
        return preset;
    const auto text = customSize_->text().toUtf8();
    try {
        return core::parse_target(rust::Str(text.constData(), static_cast<std::size_t>(text.size())),
                                  customUnit_->currentData().toBool());
    } catch (const rust::Error &) {
        return std::nullopt;
    }
}

void MainWindow::convert()
{
    const auto target = targetBytes();
    if (work_ != Work::Idle || !hasConvertibleRows_ || !target)
        return;
    setWork(Work::Convert, tr("Preparing JPEGs…"));
    QMetaObject::invokeMethod(worker_, [worker = worker_, target = *target] { worker->convert(target); }, Qt::QueuedConnection);
}

bool MainWindow::chooseAndSave()
{
    if (!pendingSaves_ || (work_ != Work::Idle && work_ != Work::Convert))
        return false;
    setWork(Work::Save, tr("Waiting for a destination…"));
    const auto destination = dialogs_.chooseDestination(this);
    if (destination.isEmpty()) {
        setWork(Work::Idle, tr("Destination canceled. Click Save to use the prepared JPEGs."));
        return false;
    }
    setWork(Work::Save, tr("Saving JPEGs…"));
    QMetaObject::invokeMethod(worker_, [worker = worker_, destination] { worker->save(destination); }, Qt::QueuedConnection);
    return true;
}

void MainWindow::finished(const BatchReply &reply)
{
    const auto action = work_;
    const auto previouslySaved = savedRows_;
    refreshRows(reply);
    progress_->hide();

    if (action == Work::Save) {
        QStringList errors;
        for (const auto &row : reply.rows) {
            if (row.status == RowStatus::SaveFailed)
                errors.append(tr("%1: %2").arg(row.source, row.detail));
        }
        if (errors.isEmpty() && !reply.error.isEmpty())
            errors.append(reply.error);
        if (!errors.isEmpty())
            dialogs_.showSaveErrors(this, errors);
        const auto newlySaved = savedRows_ - previouslySaved;
        if (newlySaved > 0 && dialogs_.askClearSaved(this, savedRows_)) {
            setWork(Work::Clear, tr("Clearing saved entries…"));
            QMetaObject::invokeMethod(worker_, [worker = worker_] { worker->clearSaved(); }, Qt::QueuedConnection);
            return;
        }
        const auto status = newlySaved == 0 ? tr("No new images were saved.")
            : newlySaved == 1 ? tr("Saved one image.") : tr("Saved %1 images.").arg(newlySaved);
        setWork(Work::Idle, status);
        return;
    }

    auto warnings = reply.warnings;
    if (!reply.error.isEmpty())
        warnings.append(reply.error);
    if (!warnings.isEmpty())
        dialogs_.showWarnings(this, warnings);
    if (action == Work::Convert) {
        if (pendingSaves_)
            chooseAndSave();
        else
            setWork(Work::Idle, tr("No JPEGs are ready to save."));
    } else if (action == Work::Clear) {
        setWork(Work::Idle, tr("Cleared the saved entries. Files on disk are unchanged."));
    } else {
        setWork(Work::Idle, tr("Add more files or choose a target and convert."));
    }
}

void MainWindow::refreshRows(const BatchReply &reply)
{
    const auto ids = selectedIds();
    const QSet<quint64> selected(ids.begin(), ids.end());
    const QSignalBlocker block(fileTable_);
    pendingSaves_ = reply.pendingSaves;
    hasConvertibleRows_ = false;
    savedRows_ = 0;
    fileTable_->clearContents();
    fileTable_->setRowCount(static_cast<int>(reply.rows.size()));
    int index = 0;
    for (const auto &row : reply.rows) {
        auto *source = new QTableWidgetItem(row.source);
        source->setData(idRole, QVariant::fromValue<qulonglong>(row.id));
        source->setToolTip(row.source);
        auto *state = new QTableWidgetItem(statusText(row));
        state->setToolTip(row.detail.isEmpty() ? state->text() : row.detail);
        fileTable_->setItem(index, 0, source);
        fileTable_->setItem(index++, 1, state);
        if (selected.contains(row.id)) {
            source->setSelected(true);
            state->setSelected(true);
        }
        if (row.status == RowStatus::Saved)
            ++savedRows_;
        else
            hasConvertibleRows_ = true;
    }
    selectionChanged();
}

void MainWindow::setWork(Work work, const QString &status)
{
    work_ = work;
    requestPreview();
    status_->setText(status);
    status_->setToolTip({});
    const bool running = work == Work::Convert || work == Work::Save;
    if (running)
        progress_->setRange(0, 0);
    progress_->setVisible(running);
    updateControls();
}

void MainWindow::updateControls()
{
    const bool idle = work_ == Work::Idle;
    const bool custom = sizePreset_->currentData().toULongLong() == 0;
    const bool valid = targetBytes().has_value();
    addButton_->setEnabled(idle);
    removeButton_->setEnabled(idle && !selectedIds().isEmpty());
    fileTable_->setEnabled(idle);
    sizePreset_->setEnabled(idle);
    customSize_->setEnabled(idle);
    customUnit_->setEnabled(idle);
    customSize_->setVisible(custom);
    customUnit_->setVisible(custom);
    sizeError_->setVisible(custom && !valid);
    convertButton_->setEnabled(idle && hasConvertibleRows_ && valid);
    saveButton_->setEnabled(idle && pendingSaves_);
}

#pragma once

#include <QMainWindow>
#include <QStringList>
#include <QThread>

#include <optional>

class BatchWorker;
struct BatchReply;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QTableWidget;

// Native in production; tests can supply deterministic, non-modal responses.
class Dialogs {
public:
    virtual ~Dialogs() = default;
    virtual QStringList chooseInputs(QWidget *parent) = 0;
    virtual QString chooseDestination(QWidget *parent) = 0;
    virtual void showWarnings(QWidget *parent, const QStringList &messages) = 0;
    virtual void showSaveErrors(QWidget *parent, const QStringList &messages) = 0;
    virtual bool askClearSaved(QWidget *parent, int count) = 0;
};

class MainWindow final : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    explicit MainWindow(Dialogs &dialogs, QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    void closeEvent(QCloseEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    enum class Work { Idle, Add, Remove, Convert, Save, Clear };

    void buildUi();
    void addFiles(const QStringList &files);
    void removeSelected();
    void convert();
    bool chooseAndSave();
    void finished(const BatchReply &reply);
    void setWork(Work work, const QString &status);
    void updateControls();
    void refreshRows(const BatchReply &reply);
    std::optional<quint64> targetBytes() const;
    QList<quint64> selectedIds() const;

    Dialogs &dialogs_;
    QThread thread_;
    BatchWorker *worker_;
    Work work_ = Work::Idle;
    bool pendingSaves_ = false;
    bool hasConvertibleRows_ = false;
    int savedRows_ = 0;

    QTableWidget *fileTable_ = nullptr;
    QComboBox *sizePreset_ = nullptr;
    QLineEdit *customSize_ = nullptr;
    QComboBox *customUnit_ = nullptr;
    QLabel *sizeError_ = nullptr;
    QLabel *status_ = nullptr;
    QProgressBar *progress_ = nullptr;
    QPushButton *addButton_ = nullptr;
    QPushButton *removeButton_ = nullptr;
    QPushButton *convertButton_ = nullptr;
    QPushButton *saveButton_ = nullptr;
};

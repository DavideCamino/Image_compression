#pragma once

#include <QImage>
#include <QList>
#include <QObject>
#include <QStringList>

#include <functional>
#include <memory>

namespace image_compression {
struct DesktopBatch;
}

enum class RowStatus { Queued, Ready, ConversionFailed, Saved, SaveFailed };

struct RowView {
    quint64 id;
    QString source;
    RowStatus status;
    QString detail;
    bool warned;
};

struct BatchReply {
    QList<RowView> rows;
    QStringList warnings;
    QString error;
    bool pendingSaves = false;
};

class BatchWorker final : public QObject {
    Q_OBJECT

public:
    BatchWorker();
    ~BatchWorker() override;

    void add(const QStringList &paths);
    void remove(const QList<quint64> &ids);
    void convert(quint64 target);
    void save(const QString &destination);
    void clearSaved();
    void preview(quint64 id);

signals:
    void progress(int index, int total, const QString &source);
    void completed(const BatchReply &reply);
    void previewReady(quint64 id, const QImage &image, const QString &error);

private:
    using Task = std::function<void(image_compression::DesktopBatch &, BatchReply &)>;
    void perform(const Task &task);

    struct Session;
    std::unique_ptr<Session> session_;
};

Q_DECLARE_METATYPE(BatchReply)

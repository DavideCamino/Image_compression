#include "batchworker.h"

#include "image-compression-bridge/src/lib.rs.h"
#include <rust/cxx.h>

#include <QFile>

#include <algorithm>
#include <cstring>
#include <utility>

namespace core = image_compression;

namespace {
QString fromRust(const rust::String &text)
{
    return QString::fromUtf8(text.data(), static_cast<qsizetype>(text.size()));
}

QByteArray nativePath(const QString &path)
{
#ifdef Q_OS_WIN
    // The Rust bridge reconstructs a Unicode Windows path from UTF-8.
    return path.toUtf8();
#else
    return QFile::encodeName(path);
#endif
}

rust::Slice<const std::uint8_t> asBytes(const QByteArray &bytes)
{
    return {reinterpret_cast<const std::uint8_t *>(bytes.constData()),
            static_cast<std::size_t>(bytes.size())};
}

RowStatus rowStatus(core::DesktopState state)
{
    switch (state) {
    case core::DesktopState::Queued: return RowStatus::Queued;
    case core::DesktopState::Staged: return RowStatus::Ready;
    case core::DesktopState::ConversionFailed: return RowStatus::ConversionFailed;
    case core::DesktopState::Saved: return RowStatus::Saved;
    case core::DesktopState::SaveFailed: return RowStatus::SaveFailed;
    }
    Q_UNREACHABLE();
}
} // namespace

struct BatchWorker::Session {
    rust::Box<core::DesktopBatch> batch = core::new_batch();
};

BatchWorker::BatchWorker() = default;
BatchWorker::~BatchWorker() = default;

void BatchWorker::perform(const Task &task)
{
    BatchReply reply;
    try {
        if (!session_)
            session_ = std::make_unique<Session>();
        task(*session_->batch, reply);
    } catch (const rust::Error &error) {
        reply.error = QString::fromUtf8(error.what());
    }
    if (session_) {
        for (const auto &row : session_->batch->rows()) {
            reply.rows.push_back({row.id, fromRust(row.source), rowStatus(row.state),
                                  fromRust(row.detail), row.warned});
        }
        reply.pendingSaves = session_->batch->has_pending_saves();
    }
    emit completed(reply);
}

void BatchWorker::add(const QStringList &paths)
{
    perform([&paths](auto &batch, BatchReply &reply) {
        for (const auto &path : paths) {
            try {
                batch.add(asBytes(nativePath(path)));
            } catch (const rust::Error &error) {
                reply.warnings.append(tr("%1: %2").arg(path, QString::fromUtf8(error.what())));
            }
        }
    });
}

void BatchWorker::remove(const QList<quint64> &ids)
{
    perform([&ids](auto &batch, BatchReply &) {
        for (const auto id : ids)
            batch.remove(id);
    });
}

void BatchWorker::convert(quint64 target)
{
    perform([this, target](auto &batch, BatchReply &reply) {
        const auto rows = batch.rows();
        const auto total = static_cast<int>(std::count_if(rows.begin(), rows.end(), [](const auto &row) {
            return row.state != core::DesktopState::Saved;
        }));
        int index = 0;
        for (const auto &row : rows) {
            if (row.state == core::DesktopState::Saved)
                continue;
            emit progress(++index, total, fromRust(row.source));
            batch.convert_row(row.id, target);
        }
        for (const auto &warning : batch.warnings())
            reply.warnings.append(tr("%1: %2").arg(fromRust(warning.source), fromRust(warning.message)));
    });
}

void BatchWorker::save(const QString &destination)
{
    perform([&destination](auto &batch, BatchReply &) {
        batch.save(asBytes(nativePath(destination)));
    });
}

void BatchWorker::clearSaved()
{
    perform([](auto &batch, BatchReply &) { batch.clear_saved(); });
}

void BatchWorker::preview(quint64 id)
{
    if (!session_) {
        emit previewReady(id, {}, tr("The source image is no longer available."));
        return;
    }
    try {
        const auto pixels = session_->batch->preview(id);
        QImage image(static_cast<int>(pixels.width), static_cast<int>(pixels.height), QImage::Format_RGB888);
        if (image.isNull()) {
            emit previewReady(id, {}, tr("Could not allocate the preview image."));
            return;
        }
        // QImage owns the result and may pad each row; Rust RGB rows are packed.
        const auto rowBytes = static_cast<std::size_t>(pixels.width) * 3;
        for (int y = 0; y < image.height(); ++y)
            std::memcpy(image.scanLine(y), pixels.rgb.data() + static_cast<std::size_t>(y) * rowBytes, rowBytes);
        emit previewReady(id, image, {});
    } catch (const rust::Error &error) {
        emit previewReady(id, {}, QString::fromUtf8(error.what()));
    }
}

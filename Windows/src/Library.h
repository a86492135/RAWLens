// RawLens for Windows • GPL-3.0-only
#pragma once

#include <QList>
#include <QString>
#include <atomic>
#include <functional>
#include <memory>

namespace lens {
struct FileGroup;
struct Photo {
    QString path, jpeg, name, key;  // jpeg only when a RAW and a companion are grouped
    bool raw = false, locked = false, kept = false;
    int rating = 0, fileRating = 0;
    qint64 bytes = 0, modified = 0; // main image, milliseconds since Unix epoch
    bool ratedOverride = false;
    std::shared_ptr<const FileGroup> group;
};

using Progress = std::function<void(int done, int total)>;
using Batch = std::function<void(const QList<Photo>&)>;

// Invoke on a worker. The callbacks are synchronous on that same thread.
// Callers that queue batches to a window must copy the list, not the reference.
QList<Photo> scan(const QString& folder, bool merge, QString& error,
                  const std::atomic<int>* cancel = nullptr, Progress progress = {}, Batch batch = {});

// -1 restores the original rating. 0 is a persistent local zero-star override.
bool setRating(Photo&, int stars, QString& error);
bool setKept(Photo&, bool kept, QString& error);
bool canTrash(const Photo&);

// A new folder must be a direct child of an existing directory. In an existing
// folder, name collisions receive a shared numeric suffix for the entire group.
bool copyPhotos(const QList<Photo>& selection, const QString& newFolder, bool exportRatings,
                QString& error, const std::atomic<int>* cancel = nullptr,
                Progress progress = {}, bool allowExisting = false);
// Call after confirmation. No fallback to permanent deletion.
bool trashPhotos(const QList<Photo>& selection, QString& error,
                 const std::atomic<int>* cancel = nullptr, Progress progress = {});
} // namespace lens

#pragma once
#include <QSaveFile>

namespace ui
{
inline bool writeAtomicFile(const QString& path, const QByteArray& bytes)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}
}

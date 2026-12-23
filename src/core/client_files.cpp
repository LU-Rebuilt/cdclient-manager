#include "client_files.h"
#include "model_animations.h"

#include "microsoft/dds/dds_pixels.h"

#include <QDir>
#include <QFileInfo>
#include <QSettings>

namespace cdclient_manager {

bool is_res_folder(const QString& folder) {
    return !folder.isEmpty() && !nif_viewer::foundFile(folder, "mesh").isEmpty() && !nif_viewer::foundFile(folder, "textures").isEmpty();
}

QString res_folder(const std::string& database) {
    const QString beside = QFileInfo(QString::fromStdString(database)).absolutePath();
    for (const QString& folder : {beside, beside + "/res", beside + "/../res", QSettings().value("client_res").toString()})
        if (is_res_folder(folder)) return QDir(folder).canonicalPath();
    return {};
}

void remember_res_folder(const QString& folder) { QSettings().setValue("client_res", folder); }

QString client_file(const QString& res, const QString& path) {
    if (res.isEmpty() || path.trimmed().isEmpty()) return {};
    QStringList parts = QString(path.trimmed()).replace('\\', '/').split('/', Qt::SkipEmptyParts);
    while (!parts.isEmpty() && (parts.first() == ".." || parts.first() == ".")) parts.removeFirst();
    if (parts.isEmpty() || parts.contains("..")) return {};
    const QString found = nif_viewer::foundFile(res, parts.join('/'));
    return QFileInfo(found).isFile() ? found : QString();
}

QImage read_dds(const QString& path) {
    try {
        const auto image = lu::assets::dds_decode(nif_viewer::bytesOf(path));
        return QImage(image.rgba.data(), static_cast<int>(image.width), static_cast<int>(image.height), static_cast<int>(image.width) * 4, QImage::Format_RGBA8888).copy();
    } catch (const std::exception&) {
        return {};
    }
}

} // namespace cdclient_manager

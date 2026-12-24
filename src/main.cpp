// LU Resource Manager, called CDClient Manager up to v1.0.0-beta.1
// Qt6 GUI for browsing CDClient tables and managing schema patches (FK constraints,
// migrations) on top of a CDClient SQLite database.
//
// Data source:
//   - CDClient SQLite (.sqlite) — converted from FDB via fdb_converter
//
// Usage:
//   resource_manager [cdclient.sqlite]
//
// If a path is given, loads it immediately. Otherwise use File > Open.

#include "main_window.h"
#include "appearance.h"

#include <QApplication>
#include <QFile>
#include <QMenuBar>
#include <QSettings>
#include <QSurfaceFormat>

// Settings from when it had its old name
static void take_over_settings() {
    QSettings now, old("LU-Rebuilt", "CDClientManager");
    if (!now.allKeys().isEmpty()) return;
    for (const QString& key : old.allKeys()) now.setValue(key, old.value(key));
}

int main(int argc, char* argv[]) {
    // The preview draws with the old fixed-function OpenGL.
    QSurfaceFormat format;
    format.setDepthBufferSize(24);
    format.setSamples(4);
    format.setProfile(QSurfaceFormat::CompatibilityProfile);
    format.setVersion(2, 1);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("ResourceManager");
    app.setApplicationVersion(RESOURCE_MANAGER_VERSION);
    take_over_settings();

    qt_common::applyAppearance();  // before the window is made
    resource_manager::MainWindow window;
    qt_common::addAppearanceMenu(window.menuBar());
    window.show();

    if (argc > 1) {
        window.open_database(argv[1]);
    } else {
        QSettings settings;
        QString last = settings.value("last_cdclient").toString();
        if (!last.isEmpty() && QFile::exists(last))
            window.open_database(last.toStdString());
    }

    return app.exec();
}

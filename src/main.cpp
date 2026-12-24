// CDClient Manager
// Qt6 GUI for browsing CDClient tables and managing schema patches (FK constraints,
// migrations) on top of a CDClient SQLite database.
//
// Data source:
//   - CDClient SQLite (.sqlite) — converted from FDB via fdb_converter
//
// Usage:
//   cdclient_manager [cdclient.sqlite]
//
// If a path is given, loads it immediately. Otherwise use File > Open.

#include "main_window.h"
#include "appearance.h"

#include <QApplication>
#include <QFile>
#include <QMenuBar>
#include <QSettings>
#include <QSurfaceFormat>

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
    app.setApplicationName("CDClientManager");
    app.setApplicationVersion(CDCLIENT_MANAGER_VERSION);

    qt_common::applyAppearance();  // before the window is made
    cdclient_manager::MainWindow window;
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

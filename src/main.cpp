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

#include <QApplication>
#include <QFile>
#include <QSettings>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setOrganizationName("LU-Rebuilt");
    app.setApplicationName("CDClientManager");

    cdclient_manager::MainWindow window;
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

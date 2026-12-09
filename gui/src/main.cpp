#include "window.hpp"

#include <QApplication>

int main(int argc, char** argv)
{
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    QApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#endif
    QApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("lwkit"));
    QCoreApplication::setApplicationName(QStringLiteral("KMdigi"));
    kmdigi::applyDarkTheme();

    kmdigi::MainWindow window(kmdigi::Radio::defaultSdrUdpPort);
    window.show();
    return app.exec();
}

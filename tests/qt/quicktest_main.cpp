// Runner de Qt Quick Test para las pruebas QML de tests/qml.
// Fija el estilo Basic de Qt Quick Controls antes de cargar QML: los
// componentes del sistema de diseno personalizan background/contentItem.
#include <QtQuickTest>
#include <QQuickStyle>

class QmlTestSetup : public QObject {
    Q_OBJECT
public slots:
    void applicationAvailable() { QQuickStyle::setStyle(QStringLiteral("Basic")); }
};

QUICK_TEST_MAIN_WITH_SETUP(qml_shell, QmlTestSetup)
#include "quicktest_main.moc"

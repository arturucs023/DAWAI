import QtQuick
import QtTest

TestCase {
    name: "ShellQml"

    function test_mainQmlInstantiates() {
        var component = Qt.createComponent(Qt.resolvedUrl("../../src/ui/qml/Main.qml"))
        compare(component.status, Component.Ready, component.errorString())

        var obj = createTemporaryObject(component, null, { width: 960, height: 620 })
        verify(obj !== null)
        compare(obj.objectName, "phaseOneScaffold")
        compare(obj.title, "DAWAI Studio")
        compare(obj.appName, "DAWAI Studio")
        verify(obj.qtVersion.length >= 0)
        obj.close()
        wait(50)
    }
}

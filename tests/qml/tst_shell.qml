import QtQuick
import QtTest
import Dawai.Studio

TestCase {
    id: testCase
    name: "ShellQml"
    when: windowShown
    width: 1000
    height: 700

    Component {
        id: galleryComponent
        ComponentGallery {}
    }

    function test_galleryInstantiatesFromCompiledModule() {
        var obj = createTemporaryObject(galleryComponent, null, { visible: false, width: 1000, height: 700 })
        verify(obj !== null)
        compare(obj.objectName, "componentGallery")
        compare(obj.demoFader, 12.5)
        compare(obj.demoKnob, -0.25)
        obj.close()
        wait(30)
    }

    function test_moduleTypesRegistered() {
        var themeComp = Qt.createQmlObject('import QtQuick; import Dawai.Studio; QtObject { property string f: Theme.fontFamily; property color a: Theme.accent }', testCase)
        verify(themeComp !== null)
        compare(themeComp.f, "Inter")
        compare(themeComp.a.toString(), "#ff8f2b")
        themeComp.destroy()
    }
}

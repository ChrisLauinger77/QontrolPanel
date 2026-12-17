import QtQuick.Controls.FluentWinUI3
import ChrisLauinger77.QontrolPanel

Menu {
    id: executableRenameContextMenu

    property string executableId: ""
    property string originalName: ""
    property string currentCustomName: ""

    MenuItem {
        text: qsTr("Rename Application")
        onTriggered: executableRenameDialog.open()
    }

    MenuItem {
        text: qsTr("Reset to Original Name")
        enabled: executableRenameContextMenu.currentCustomName !== executableRenameContextMenu.originalName
        onTriggered: {
            AudioBridge.setCustomExecutableName(executableRenameContextMenu.executableId,
                                                executableRenameContextMenu.originalName, "")
        }
    }

    MenuSeparator {}

    MenuItem {
        text: qsTr("Mute in Background")
        checkable: true
        enabled: AudioBridge.canMuteInBackground(executableRenameContextMenu.executableId)
        checked: AudioBridge.isApplicationMutedInBackground(executableRenameContextMenu.executableId,
                                                            executableRenameContextMenu.originalName)
        onTriggered: {
            AudioBridge.setApplicationMutedInBackground(executableRenameContextMenu.executableId,
                                                        executableRenameContextMenu.originalName, checked)
            checked = Qt.binding(function() {
                return AudioBridge.isApplicationMutedInBackground(executableRenameContextMenu.executableId,
                                                                  executableRenameContextMenu.originalName)
            })
        }
    }
}

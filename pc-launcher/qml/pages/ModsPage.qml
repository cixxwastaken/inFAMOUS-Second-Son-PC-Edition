import QtQuick
import QtQuick.Layouts
import Launcher

// The game's mods (ModManager): <game>\mods\<Mod>\mod.json as the runtime's mod loader reads it, a switch per mod and
// one for all of them ([Mods] of the user settings file), and what each mod did in the game's last run (its log).
Item {
    id: page
    Component.onCompleted: Mods.refresh()

    function stateText(m) {
        if (m.problem.length > 0) return qsTr("Problem")
        if (!Mods.modsEnabled || !m.enabled) return qsTr("Off")
        if (m.result === "loaded") return qsTr("Loaded")
        if (m.result === "refused") return qsTr("Not loaded")
        if (m.result === "data") return qsTr("Data only")
        return m.hasPlugin ? qsTr("Not run yet") : qsTr("Data only")
    }
    function stateTone(m) {
        if (m.problem.length > 0 || m.result === "refused") return Theme.danger
        if (!Mods.modsEnabled || !m.enabled) return Theme.textFaint
        if (m.result === "loaded") return Theme.ok
        return Theme.info
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.px(14)

        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.px(10)
            ColumnLayout {
                Layout.fillWidth: true
                spacing: Theme.px(2)
                Text { text: qsTr("Mods"); color: Theme.text; font.family: Theme.display; font.pixelSize: Theme.px(30); font.weight: Font.Bold }
                Text {
                    Layout.fillWidth: true
                    text: Mods.modsDir
                    color: Theme.textFaint
                    font.family: Theme.body
                    font.pixelSize: Theme.px(12)
                    elide: Text.ElideMiddle
                }
            }
            LButton { compact: true; kind: "ghost"; iconName: "refresh"; text: qsTr("Refresh"); onClicked: Mods.refresh() }
            LButton { compact: true; kind: "secondary"; iconName: "folder"; text: qsTr("Mods folder"); enabled: Mods.available; onClicked: Mods.openFolder() }
        }

        // the game is running / a write failed
        Rectangle {
            Layout.fillWidth: true
            visible: Mods.locked || Mods.lastError.length > 0
            implicitHeight: Theme.px(40)
            radius: Theme.radiusM
            readonly property color tone: Mods.lastError.length > 0 ? Theme.danger : Theme.warn
            color: Qt.rgba(tone.r, tone.g, tone.b, 0.12)
            border.width: 1
            border.color: Qt.rgba(tone.r, tone.g, tone.b, 0.4)
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.px(10)
                AppIcon { name: Mods.lastError.length > 0 ? "error" : "lock"; color: parent.parent.tone }
                Text {
                    Layout.fillWidth: true
                    text: Mods.lastError.length > 0 ? Mods.lastError
                                                    : qsTr("The game is running: mods can be changed once it is closed.")
                    color: Theme.text
                    font.family: Theme.body
                    font.pixelSize: Theme.px(13)
                    elide: Text.ElideRight
                }
            }
        }

        GlassPanel {
            Layout.fillWidth: true
            Layout.fillHeight: true
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.px(16)
                spacing: Theme.px(10)

                // all mods on / off
                RowLayout {
                    Layout.fillWidth: true
                    spacing: Theme.px(12)
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.px(2)
                        Text { text: qsTr("Load mods"); color: Theme.text; font.family: Theme.body; font.pixelSize: Theme.px(15); font.weight: Font.DemiBold }
                        Text {
                            Layout.fillWidth: true
                            text: qsTr("Off: the game starts without any mod. Changes take effect at the next start.")
                            color: Theme.textDim
                            font.family: Theme.body
                            font.pixelSize: Theme.px(12)
                            wrapMode: Text.Wrap
                        }
                    }
                    LSwitch {
                        checked: Mods.modsEnabled
                        enabled: Mods.available && !Mods.locked
                        onToggled: { Mods.setModsEnabled(checked); checked = Qt.binding(() => Mods.modsEnabled) }
                    }
                }
                Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Theme.stroke }

                Text {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: Mods.mods.length === 0
                    text: Mods.available
                          ? qsTr("No mods yet. Put each mod in its own folder in the mods folder (a mod.json and its files), then refresh.")
                          : qsTr("This game has no mod loader.")
                    color: Theme.textDim
                    font.family: Theme.body
                    font.pixelSize: Theme.px(13)
                    wrapMode: Text.Wrap
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }

                ListView {
                    id: modsList
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    visible: Mods.mods.length > 0
                    clip: true
                    spacing: Theme.px(8)
                    model: Mods.mods
                    boundsBehavior: Flickable.StopAtBounds
                    delegate: Rectangle {
                        id: mod
                        required property var modelData
                        readonly property bool active: Mods.modsEnabled && mod.modelData.enabled && mod.modelData.problem.length === 0
                        width: modsList.width
                        implicitHeight: row.implicitHeight + Theme.px(20)
                        radius: Theme.radiusM
                        color: Qt.rgba(1, 1, 1, active ? 0.05 : 0.025)
                        border.width: 1
                        border.color: Theme.stroke
                        RowLayout {
                            id: row
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            anchors.margins: Theme.px(12)
                            spacing: Theme.px(12)
                            AppIcon { name: "mods"; size: Theme.px(22); color: mod.active ? Theme.accent2 : Theme.textFaint; Layout.alignment: Qt.AlignTop }
                            ColumnLayout {
                                Layout.fillWidth: true
                                spacing: Theme.px(3)
                                RowLayout {
                                    Layout.fillWidth: true
                                    spacing: Theme.px(8)
                                    Text {
                                        text: mod.modelData.name
                                        color: mod.active ? Theme.text : Theme.textDim
                                        font.family: Theme.body
                                        font.pixelSize: Theme.px(14)
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                        Layout.maximumWidth: modsList.width * 0.5
                                    }
                                    Text {
                                        visible: mod.modelData.version.length > 0
                                        text: mod.modelData.version
                                        color: Theme.textFaint
                                        font.family: Theme.body
                                        font.pixelSize: Theme.px(12)
                                    }
                                    Badge { text: page.stateText(mod.modelData); tone: page.stateTone(mod.modelData) }
                                    Badge { visible: !mod.modelData.hasPlugin && mod.modelData.problem.length === 0; text: qsTr("No code"); tone: Theme.textDim }
                                    Item { Layout.fillWidth: true }
                                }
                                Text {
                                    Layout.fillWidth: true
                                    visible: mod.modelData.description.length > 0
                                    text: mod.modelData.description
                                    color: Theme.textDim
                                    font.family: Theme.body
                                    font.pixelSize: Theme.px(12)
                                    wrapMode: Text.Wrap
                                    maximumLineCount: 2
                                    elide: Text.ElideRight
                                }
                                Text {
                                    Layout.fillWidth: true
                                    // the problem, else the last run's words, else who made it and its folder
                                    text: mod.modelData.problem.length > 0 ? mod.modelData.problem
                                        : mod.modelData.resultDetail.length > 0 ? qsTr("Last run: %1").arg(mod.modelData.resultDetail)
                                        : (mod.modelData.author.length > 0 ? qsTr("by %1 · ").arg(mod.modelData.author) : "") + mod.modelData.folder
                                    color: mod.modelData.problem.length > 0 || mod.modelData.result === "refused" ? Theme.danger : Theme.textFaint
                                    font.family: Theme.body
                                    font.pixelSize: Theme.px(11)
                                    wrapMode: Text.Wrap
                                }
                            }
                            LSwitch {
                                Layout.alignment: Qt.AlignVCenter
                                checked: mod.modelData.enabled
                                enabled: Mods.available && !Mods.locked && Mods.modsEnabled
                                onToggled: { Mods.setModEnabled(mod.modelData.folder, checked); checked = Qt.binding(() => mod.modelData.enabled) }
                            }
                        }
                    }
                }

                Text {
                    Layout.fillWidth: true
                    text: qsTr("Mods load in folder-name order. Code mods (plugin.dll) run inside the game: install only mods you trust. Mod authors: sdk/README.md of SecondSonPC.")
                    color: Theme.textFaint
                    font.family: Theme.body
                    font.pixelSize: Theme.px(11)
                    wrapMode: Text.Wrap
                }
            }
        }
    }
}

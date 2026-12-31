/*
 * This file is part of DSD-Nexus.
 * Copyright (c) 2026 Alexander Wichers
 * Copyright (c) 2020, 2026 Val Doroshchuk <valbok@gmail.com>
 *
 * Based on QtAVPlayer, whose licence is in LICENSE.QtAVPlayer.
 *
 * DSD-Nexus is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * DSD-Nexus is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with DSD-Nexus; if not, see <https://www.gnu.org/licenses/>.
 */

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: root
    title: pc.hasMedia ? pc.album.title + " – Nexus Player" : "Nexus Player"
    width: 960
    height: 600
    minimumWidth: 640
    minimumHeight: 420
    visible: true
    color: bgDark

    readonly property var pc: playerController

    readonly property color accentColor:  "#e8c84a"   // warm amber
    readonly property color bgDark:       "#0d0d0d"
    readonly property color bgPanel:      "#161616"
    readonly property color line:         "#333"
    readonly property color textPrimary:  "#f0ede6"
    readonly property color textMuted:    "#98938a"
    readonly property color textDisabled: "#555"
    readonly property int   radius:       6
    readonly property bool  menuOpen:     fileMenu.visible || deviceMenu.visible || dsdMenu.visible

    // SVG paths on a square of 24 units
    readonly property string iconPlay:     "M7 4 L20 12 L7 20 Z"
    readonly property string iconPause:    "M6 4 H10 V20 H6 Z M14 4 H18 V20 H14 Z"
    readonly property string iconStop:     "M5 5 H19 V19 H5 Z"
    readonly property string iconPrevious: "M5 5 H8 V19 H5 Z M20 5 L9 12 L20 19 Z"
    readonly property string iconNext:     "M16 5 H19 V19 H16 Z M4 5 L15 12 L4 19 Z"
    readonly property string iconSpeaker:  "M3 9 H7 L13 4 V20 L7 15 H3 Z"

    function formatTime(ms) {
        const seconds = Math.max(0, Math.floor(ms / 1000))
        const h = Math.floor(seconds / 3600)
        const m = Math.floor((seconds % 3600) / 60)
        const ss = String(seconds % 60).padStart(2, "0")
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + ss : m + ":" + ss
    }

    function togglePlaying() {
        if (pc.playing)
            pc.pause()
        else
            pc.play()
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Open Files")
        fileMode: FileDialog.OpenFiles
        nameFilters: root.pc.nameFilters
        onAccepted: root.pc.openFiles(selectedFiles)
    }

    FolderDialog {
        id: folderDialog
        title: qsTr("Open Folder")
        onAccepted: root.pc.openFiles([selectedFolder])
    }

    Connections {
        target: root.pc
        function onErrorOccurred(message) { errorBar.show(message) }
        function onTrackChanged() {
            if (root.pc.currentTrack >= 0)
                trackList.positionViewAtIndex(root.pc.currentTrack, ListView.Contain)
        }
    }

    DropArea {
        anchors.fill: parent
        onDropped: (drop) => {
            if (drop.hasUrls)
                root.pc.openFiles(drop.urls)
        }
    }

    Rectangle {
        id: menuBar
        anchors { top: parent.top; left: parent.left; right: parent.right }
        height: 40
        color: root.bgPanel

        RowLayout {
            anchors { left: parent.left; verticalCenter: parent.verticalCenter; leftMargin: 12 }
            spacing: 2

            MenuBarButton {
                text: qsTr("File")
                menu: fileMenu

                PlayerMenu {
                    id: fileMenu
                    y: parent.height

                    PlayerMenuItem {
                        text: qsTr("Open Files...")
                        onTriggered: fileDialog.open()
                    }
                    PlayerMenuItem {
                        text: qsTr("Open Folder...")
                        onTriggered: folderDialog.open()
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: 1; color: root.line }
                    }
                    PlayerMenuItem {
                        text: qsTr("Quit")
                        onTriggered: Qt.quit()
                    }
                }
            }

            MenuBarButton {
                text: qsTr("Audio Device")
                menu: deviceMenu

                PlayerMenu {
                    id: deviceMenu
                    y: parent.height

                    PlayerMenuItem {
                        text: qsTr("System Default")
                        chosen: root.pc.audioDeviceIndex === -1
                        onTriggered: root.pc.setAudioDevice(-1)
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: 1; color: root.line }
                    }
                    Instantiator {
                        model: root.pc.audioDevices
                        delegate: PlayerMenuItem {
                            required property int index
                            required property string modelData
                            text: modelData
                            chosen: index === root.pc.audioDeviceIndex
                            onTriggered: root.pc.setAudioDevice(index)
                        }
                        // Behind the default device and the separator
                        onObjectAdded: (index, object) => deviceMenu.insertItem(index + 2, object)
                        onObjectRemoved: (index, object) => deviceMenu.removeItem(object)
                    }
                }
            }

            MenuBarButton {
                text: qsTr("DSD Output")
                menu: dsdMenu

                PlayerMenu {
                    id: dsdMenu
                    objectName: "dsdMenu"
                    y: parent.height
                    onAboutToShow: root.pc.updateDsdOutputs()

                    PlayerMenuItem {
                        text: qsTr("Convert to PCM")
                        chosen: root.pc.dsdOutputIndex === -1
                        onTriggered: root.pc.setDsdOutput(-1)
                    }
                    MenuSeparator {
                        contentItem: Rectangle { implicitHeight: 1; color: root.line }
                    }
                    Instantiator {
                        model: root.pc.dsdOutputs
                        delegate: PlayerMenuItem {
                            required property int index
                            required property string modelData
                            text: modelData
                            chosen: index === root.pc.dsdOutputIndex
                            onTriggered: root.pc.setDsdOutput(index)
                        }
                        // Behind the first item and the separator
                        onObjectAdded: (index, object) => dsdMenu.insertItem(index + 2, object)
                        onObjectRemoved: (index, object) => dsdMenu.removeItem(object)
                    }
                }
            }
        }
    }

    Item {
        id: content
        anchors {
            top: menuBar.bottom; bottom: seekBarContainer.top
            left: parent.left; right: parent.right
        }

        // Placeholder when no files are open
        MouseArea {
            anchors.fill: parent
            visible: !root.pc.hasMedia
            onClicked: fileDialog.open()

            Column {
                anchors.centerIn: parent
                spacing: 16

                Icon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: 72
                    path: root.iconPlay
                    color: "#2a2a2a"
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.pc.loading ? qsTr("Reading files...")
                                          : qsTr("Drop SACD images, DSF or DSDIFF files here, or click to open them")
                    color: root.textMuted
                    font.pixelSize: 14
                }
            }
        }

        RowLayout {
            anchors { fill: parent; margins: 20 }
            spacing: 24
            visible: root.pc.hasMedia

            ColumnLayout {
                id: details
                objectName: "details"
                Layout.preferredWidth: Math.min(280, root.width * 0.32)
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
                spacing: 6

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(width, content.height * 0.5)
                    Layout.bottomMargin: 8

                    Rectangle {
                        anchors.centerIn: parent
                        width: Math.min(parent.width, parent.height)
                        height: width
                        color: root.bgPanel
                        radius: root.radius
                        visible: cover.status !== Image.Ready

                        Icon {
                            anchors.centerIn: parent
                            size: parent.width * 0.3
                            path: root.iconSpeaker
                            color: "#2a2a2a"
                        }
                    }
                    Image {
                        id: cover
                        anchors.fill: parent
                        source: root.pc.album.cover ?? ""
                        sourceSize: Qt.size(560, 560)
                        fillMode: Image.PreserveAspectFit
                        asynchronous: true
                    }
                }

                DetailText {
                    text: root.pc.album.title ?? ""
                    color: root.textPrimary
                    font { pixelSize: 18; bold: true }
                    maximumLineCount: 3
                }
                DetailText {
                    text: root.pc.album.artist ?? ""
                    color: root.textPrimary
                    font.pixelSize: 14
                }
                DetailText { text: root.pc.album.published ?? "" }
                DetailText { text: root.pc.album.format ?? "" }
                DetailText {
                    text: root.pc.output === "" ? "" : qsTr("Plays at %1").arg(root.pc.output)
                }

                RowLayout {
                    objectName: "areaChoice"
                    Layout.topMargin: 8
                    spacing: 6
                    visible: root.pc.hasAreaChoice

                    ChoiceButton {
                        text: qsTr("Stereo")
                        checked: !root.pc.multichannel
                        onClicked: root.pc.multichannel = false
                    }
                    ChoiceButton {
                        text: qsTr("Multichannel")
                        checked: root.pc.multichannel
                        onClicked: root.pc.multichannel = true
                    }
                }

                Item { Layout.fillHeight: true }
            }

            ListView {
                id: trackList
                objectName: "trackList"
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.pc.tracks
                ScrollBar.vertical: ScrollBar {}

                section.property: root.pc.albumCount > 1 ? "album" : ""
                section.delegate: Text {
                    required property string section
                    width: trackList.width
                    topPadding: 12; bottomPadding: 6; leftPadding: 10
                    text: section
                    color: root.accentColor
                    font { pixelSize: 13; bold: true }
                    elide: Text.ElideRight
                }

                delegate: TrackDelegate {}
            }
        }
    }

    Rectangle {
        id: seekBarContainer
        anchors { left: parent.left; right: parent.right; bottom: controlBar.top }
        height: 28
        color: root.bgPanel

        RowLayout {
            anchors { fill: parent; leftMargin: 12; rightMargin: 12 }
            spacing: 10

            Text {
                text: root.formatTime(seekBar.pressed ? seekBar.value : root.pc.position)
                color: root.textMuted
                font { pixelSize: 11; family: "monospace" }
            }

            PlayerSlider {
                id: seekBar
                Layout.fillWidth: true
                from: 0
                to: Math.max(1, root.pc.duration)
                enabled: root.pc.hasMedia
                showHandle: hovered || pressed
                Accessible.name: qsTr("Position")
                Binding {
                    target: seekBar
                    property: "value"
                    value: root.pc.position
                    when: !seekBar.pressed // Binding is disabled while dragging/clicking
                }
                onMoved: root.pc.seek(value)
            }

            Text {
                text: root.formatTime(root.pc.duration)
                color: root.textMuted
                font { pixelSize: 11; family: "monospace" }
            }
        }
    }

    Rectangle {
        id: controlBar
        anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
        height: 56
        color: root.bgPanel

        RowLayout {
            anchors { fill: parent; leftMargin: 16; rightMargin: 16 }
            spacing: 8

            ControlButton {
                text: qsTr("Stop")
                path: root.iconStop
                onClicked: root.pc.stop()
                enabled: root.pc.active
            }
            ControlButton {
                text: qsTr("Previous track")
                path: root.iconPrevious
                onClicked: root.pc.previous()
                enabled: root.pc.hasMedia
            }
            ControlButton {
                text: root.pc.playing ? qsTr("Pause") : qsTr("Play")
                path: root.pc.playing ? root.iconPause : root.iconPlay
                highlighted: true
                onClicked: root.togglePlaying()
                enabled: root.pc.hasMedia
            }
            ControlButton {
                text: qsTr("Next track")
                path: root.iconNext
                onClicked: root.pc.next()
                enabled: root.pc.hasNext
            }

            Item { Layout.fillWidth: true }

            Icon {
                size: 20
                path: root.iconSpeaker
                color: root.pc.volume === 0 || root.pc.volumeFixed ? root.textDisabled : root.textPrimary
            }
            PlayerSlider {
                objectName: "volumeSlider"
                from: 0; to: 1
                value: root.pc.volume
                enabled: !root.pc.volumeFixed
                opacity: enabled ? 1 : 0.4
                implicitWidth: 120
                Accessible.name: qsTr("Volume")
                onMoved: root.pc.volume = value
            }
        }
    }

    Rectangle {
        id: errorBar
        objectName: "errorBar"
        anchors { bottom: seekBarContainer.top; horizontalCenter: parent.horizontalCenter; bottomMargin: 8 }
        width: Math.min(errorText.implicitWidth + 32, root.width - 32)
        height: errorText.implicitHeight + 20
        radius: root.radius
        color: "#c0392b"
        visible: opacity > 0
        opacity: 0

        Text {
            id: errorText
            anchors { fill: parent; margins: 10 }
            color: "white"
            font.pixelSize: 13
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
        }

        Behavior on opacity { NumberAnimation { duration: 250 } }

        function show(message) {
            errorText.text = message
            opacity = 1
            hideTimer.restart()
        }
        Timer {
            id: hideTimer
            interval: 6000
            onTriggered: errorBar.opacity = 0
        }
    }

    Shortcut {
        sequences: [StandardKey.Quit]
        onActivated: Qt.quit()
    }
    Shortcut {
        sequences: [StandardKey.Open]
        onActivated: fileDialog.open()
    }
    PlayerShortcut {
        sequence: "Space"
        onActivated: root.togglePlaying()
    }
    PlayerShortcut {
        sequence: "Left"
        onActivated: root.pc.seek(Math.max(0, root.pc.position - 5000))
    }
    PlayerShortcut {
        sequence: "Right"
        onActivated: root.pc.seek(Math.min(root.pc.duration, root.pc.position + 5000))
    }
    PlayerShortcut {
        sequence: "Ctrl+Left"
        onActivated: root.pc.previous()
    }
    PlayerShortcut {
        sequence: "Ctrl+Right"
        onActivated: root.pc.next()
    }
    PlayerShortcut {
        sequence: "Down"
        enabled: !root.menuOpen && !root.pc.volumeFixed
        onActivated: root.pc.volume = Math.max(0.0, root.pc.volume - 0.1)
    }
    PlayerShortcut {
        sequence: "Up"
        enabled: !root.menuOpen && !root.pc.volumeFixed
        onActivated: root.pc.volume = Math.min(1.0, root.pc.volume + 0.1)
    }

    // An open menu needs the arrow keys and the space bar itself
    component PlayerShortcut: Shortcut {
        enabled: !root.menuOpen
    }

    component Icon: Shape {
        id: icon
        property int size: 24
        property alias path: svg.path
        property color color: root.textPrimary
        // Not the implicit size, which newer versions of Qt set to that of the path
        width: size
        height: size
        layer { enabled: true; samples: 4; smooth: true }

        ShapePath {
            strokeWidth: -1
            fillColor: icon.color
            scale: Qt.size(icon.size / 24, icon.size / 24)
            PathSvg { id: svg }
        }
    }

    component DetailText: Text {
        Layout.fillWidth: true
        visible: text !== ""
        color: root.textMuted
        font.pixelSize: 12
        wrapMode: Text.Wrap
        elide: Text.ElideRight
        maximumLineCount: 2
        textFormat: Text.PlainText
    }

    component TrackDelegate: ItemDelegate {
        id: trackItem
        required property int index
        required property int number
        required property string title
        required property string performer
        required property double duration
        readonly property bool isCurrent: index === root.pc.currentTrack

        width: ListView.view.width
        height: 44
        topPadding: 0; bottomPadding: 0
        text: title
        onDoubleClicked: root.pc.playTrack(index)
        Accessible.onPressAction: root.pc.playTrack(index)

        background: Rectangle {
            radius: root.radius
            color: trackItem.isCurrent ? Qt.rgba(1, 1, 1, 0.07)
                 : trackItem.hovered   ? Qt.rgba(1, 1, 1, 0.04)
                 :                       "transparent"
        }
        contentItem: RowLayout {
            spacing: 12

            Item {
                Layout.preferredWidth: 28
                Layout.fillHeight: true

                Icon {
                    anchors.centerIn: parent
                    size: 14
                    path: root.pc.playing ? root.iconPlay : root.iconPause
                    color: root.accentColor
                    visible: trackItem.isCurrent && root.pc.active
                }
                Text {
                    anchors.centerIn: parent
                    text: trackItem.number
                    color: root.textMuted
                    font.pixelSize: 13
                    visible: !(trackItem.isCurrent && root.pc.active)
                }
            }
            Column {
                Layout.fillWidth: true

                Text {
                    width: parent.width
                    text: trackItem.title
                    textFormat: Text.PlainText
                    color: trackItem.isCurrent ? root.accentColor : root.textPrimary
                    font.pixelSize: 14
                    elide: Text.ElideRight
                }
                Text {
                    width: parent.width
                    text: trackItem.performer
                    textFormat: Text.PlainText
                    color: root.textMuted
                    font.pixelSize: 11
                    elide: Text.ElideRight
                    visible: text !== ""
                }
            }
            Text {
                Layout.rightMargin: 10
                text: root.formatTime(trackItem.duration)
                color: root.textMuted
                font { pixelSize: 12; family: "monospace" }
            }
        }
    }

    component PlayerMenu: Menu {
        id: playerMenu
        width: {
            let widest = 200
            for (let i = 0; i < count; ++i)
                widest = Math.max(widest, itemAt(i).implicitWidth)
            return widest
        }
        background: Rectangle {
            color: root.bgPanel
            border { color: root.accentColor; width: 1 }
            radius: root.radius
        }
    }

    component PlayerMenuItem: MenuItem {
        id: menuItem
        property bool chosen: false
        contentItem: Text {
            leftPadding: 12; rightPadding: 12
            text: menuItem.text
            color: menuItem.chosen || menuItem.highlighted ? root.accentColor : root.textPrimary
            font.pixelSize: 13
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            color: menuItem.highlighted ? Qt.rgba(1, 1, 1, 0.06) : "transparent"
        }
    }

    component MenuBarButton: AbstractButton {
        id: menuBarButton
        property Menu menu
        implicitHeight: 28
        leftPadding: 12; rightPadding: 12
        onClicked: menu.visible ? menu.close() : menu.open()

        contentItem: Text {
            text: menuBarButton.text + "  ▾"
            color: menuBarButton.menu.visible || menuBarButton.hovered ? root.accentColor : root.textPrimary
            font.pixelSize: 12
            verticalAlignment: Text.AlignVCenter
            Behavior on color { ColorAnimation { duration: 120 } }
        }
        background: Rectangle {
            color: menuBarButton.menu.visible ? Qt.rgba(1, 1, 1, 0.08)
                 : menuBarButton.hovered      ? Qt.rgba(1, 1, 1, 0.05)
                 :                              "transparent"
            radius: root.radius
        }
    }

    component ChoiceButton: AbstractButton {
        id: choiceButton
        implicitHeight: 28
        leftPadding: 12; rightPadding: 12
        Accessible.role: Accessible.RadioButton
        Accessible.checked: checked

        contentItem: Text {
            text: choiceButton.text
            color: choiceButton.checked ? root.bgDark
                 : choiceButton.hovered ? root.accentColor
                 :                        root.textPrimary
            font.pixelSize: 12
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            color: choiceButton.checked ? root.accentColor : "transparent"
            border { color: choiceButton.checked ? root.accentColor : root.line; width: 1 }
            radius: root.radius
        }
    }

    component ControlButton: AbstractButton {
        id: controlButton
        property bool highlighted: false
        property string path
        implicitWidth: 38; implicitHeight: 38

        ToolTip.visible: hovered
        ToolTip.text: text
        ToolTip.delay: 600

        contentItem: Item {
            Icon {
                anchors.centerIn: parent
                size: controlButton.highlighted ? 26 : 20
                path: controlButton.path
                color: !controlButton.enabled     ? root.textDisabled
                     : controlButton.highlighted  ? root.accentColor
                     : controlButton.hovered      ? root.textPrimary
                     :                              "#aaa"
            }
        }
        background: Rectangle {
            color: controlButton.pressed ? Qt.rgba(1, 1, 1, 0.08)
                 : controlButton.hovered ? Qt.rgba(1, 1, 1, 0.04)
                 :                         "transparent"
            radius: root.radius
        }
    }

    component PlayerSlider: Slider {
        id: playerSlider
        property bool showHandle: true

        background: Rectangle {
            x: playerSlider.leftPadding
            y: playerSlider.topPadding + playerSlider.availableHeight / 2 - height / 2
            implicitWidth: 100; implicitHeight: 4
            width: playerSlider.availableWidth
            height: 4
            radius: 2
            color: root.line

            Rectangle {
                width: playerSlider.visualPosition * parent.width
                height: parent.height
                radius: 2
                color: root.accentColor
            }
        }

        handle: Rectangle {
            x: playerSlider.leftPadding + playerSlider.visualPosition * (playerSlider.availableWidth - width)
            y: playerSlider.topPadding + playerSlider.availableHeight / 2 - height / 2
            width: 14; height: 14; radius: 7
            color: root.accentColor
            visible: playerSlider.showHandle
        }
    }
}

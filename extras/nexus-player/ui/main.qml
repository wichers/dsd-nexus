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
import QtQuick.Controls.Fusion
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Shapes

// Looks like the window of Nexus Forge. All colours come from the palette of the system, except
// those of the icons in the toolbar.
ApplicationWindow {
    id: root
    title: pc.hasMedia ? pc.album.title + " – Nexus Player" : "Nexus Player"
    width: 1080
    height: 700
    minimumWidth: 640
    minimumHeight: 400
    visible: true

    readonly property var pc: playerController

    readonly property color green:      "#27ae60"
    readonly property color blue:       "#3498db"
    readonly property color slate:      "#566579"
    readonly property color lineColor:  Qt.darker(palette.window, 1.25)
    readonly property bool  menuOpen:   fileMenu.visible || playbackMenu.visible || deviceMenu.visible
                                        || dsdMenu.visible

    // SVG paths on a square of 24 units
    readonly property string iconPlay:     "M7 4 L20 12 L7 20 Z"
    readonly property string iconPause:    "M6 4 H10 V20 H6 Z M14 4 H18 V20 H14 Z"
    readonly property string iconStop:     "M5 5 H19 V19 H5 Z"
    readonly property string iconPrevious: "M4 5 H7 V19 H4 Z M20 5 L8 12 L20 19 Z"
    readonly property string iconNext:     "M17 5 H20 V19 H17 Z M4 5 L16 12 L4 19 Z"
    readonly property string iconPlus:     "M10 4 H14 V10 H20 V14 H14 V20 H10 V14 H4 V10 H10 Z"
    readonly property string iconFolder:   "M1 4 H9 L11 7 H23 V21 H1 Z"
    readonly property string iconSpeaker:  "M3 9 H7 L13 4 V20 L7 15 H3 Z"

    function formatTime(ms) {
        const seconds = Math.max(0, Math.floor(ms / 1000))
        const h = Math.floor(seconds / 3600)
        const m = Math.floor((seconds % 3600) / 60)
        const ss = String(seconds % 60).padStart(2, "0")
        return h > 0 ? h + ":" + String(m).padStart(2, "0") + ":" + ss : m + ":" + ss
    }

    // Texts that are there, in one line
    function separated(parts) {
        return parts.filter(part => part).join("   ·   ")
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
            trackList.currentIndex = root.pc.currentTrack
            if (root.pc.currentTrack >= 0)
                trackList.positionViewAtIndex(root.pc.currentTrack, ListView.Contain)
        }
    }

    menuBar: MenuBar {
        Menu {
            id: fileMenu
            title: qsTr("&File")

            MenuItem {
                text: qsTr("Open &Files...")
                onTriggered: fileDialog.open()
            }
            MenuItem {
                text: qsTr("Open F&older...")
                onTriggered: folderDialog.open()
            }
            MenuSeparator {}
            MenuItem {
                text: qsTr("E&xit")
                onTriggered: Qt.quit()
            }
        }

        Menu {
            id: playbackMenu
            title: qsTr("&Playback")

            MenuItem {
                text: root.pc.playing ? qsTr("&Pause") : qsTr("&Play")
                enabled: root.pc.hasMedia
                onTriggered: root.togglePlaying()
            }
            MenuItem {
                text: qsTr("&Stop")
                enabled: root.pc.active
                onTriggered: root.pc.stop()
            }
            MenuItem {
                text: qsTr("P&revious Track")
                enabled: root.pc.hasMedia
                onTriggered: root.pc.previous()
            }
            MenuItem {
                text: qsTr("&Next Track")
                enabled: root.pc.hasNext
                onTriggered: root.pc.next()
            }
            MenuSeparator {}
            ChoiceItem {
                text: qsTr("S&tereo")
                enabled: root.pc.hasAreaChoice
                chosen: !root.pc.multichannel
                onTriggered: root.pc.multichannel = false
            }
            ChoiceItem {
                text: qsTr("&Multichannel")
                enabled: root.pc.hasAreaChoice
                chosen: root.pc.multichannel
                onTriggered: root.pc.multichannel = true
            }
        }

        WideMenu {
            id: deviceMenu
            title: qsTr("&Audio Device")

            ChoiceItem {
                text: qsTr("System Default")
                chosen: root.pc.audioDeviceIndex === -1
                onTriggered: root.pc.setAudioDevice(-1)
            }
            MenuSeparator {}
            Instantiator {
                model: root.pc.audioDevices
                delegate: ChoiceItem {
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

        WideMenu {
            id: dsdMenu
            objectName: "dsdMenu"
            title: qsTr("&DSD Output")
            onAboutToShow: root.pc.updateDsdOutputs()

            ChoiceItem {
                text: qsTr("Convert to PCM")
                chosen: root.pc.dsdOutputIndex === -1
                onTriggered: root.pc.setDsdOutput(-1)
            }
            MenuSeparator {}
            Instantiator {
                model: root.pc.dsdOutputs
                delegate: ChoiceItem {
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

    header: ToolBar {
        RowLayout {
            anchors.fill: parent
            spacing: 2

            ToolBarButton {
                text: qsTr("Open Files")
                path: root.iconPlus
                badgeColor: root.green
                onClicked: fileDialog.open()
            }
            ToolBarButton {
                text: qsTr("Open Folder")
                path: root.iconFolder
                iconColor: root.blue
                onClicked: folderDialog.open()
            }
            ToolSeparator { Layout.fillHeight: true }
            ToolBarButton {
                text: qsTr("Previous")
                path: root.iconPrevious
                enabled: root.pc.hasMedia
                onClicked: root.pc.previous()
            }
            ToolBarButton {
                text: root.pc.playing ? qsTr("Pause") : qsTr("Play")
                widestText: qsTr("Pause")
                path: root.pc.playing ? root.iconPause : root.iconPlay
                badgeColor: root.blue
                enabled: root.pc.hasMedia
                onClicked: root.togglePlaying()
            }
            ToolBarButton {
                text: qsTr("Stop")
                path: root.iconStop
                enabled: root.pc.active
                onClicked: root.pc.stop()
            }
            ToolBarButton {
                text: qsTr("Next")
                path: root.iconNext
                enabled: root.pc.hasNext
                onClicked: root.pc.next()
            }
            ToolSeparator {
                Layout.fillHeight: true
                visible: root.pc.hasAreaChoice
            }
            RowLayout {
                objectName: "areaChoice"
                spacing: 2
                visible: root.pc.hasAreaChoice

                ToolBarButton {
                    text: qsTr("Stereo")
                    label: "2ch"
                    highlighted: !root.pc.multichannel
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: highlighted
                    onClicked: root.pc.multichannel = false
                }
                ToolBarButton {
                    text: qsTr("Multichannel")
                    label: "Mch"
                    highlighted: root.pc.multichannel
                    Accessible.role: Accessible.RadioButton
                    Accessible.checked: highlighted
                    onClicked: root.pc.multichannel = true
                }
            }
            Item { Layout.fillWidth: true }
        }
    }

    SplitView {
        anchors.fill: parent
        orientation: Qt.Vertical

        Rectangle {
            SplitView.fillHeight: true
            SplitView.minimumHeight: 100
            color: root.palette.base
            border.color: root.lineColor

            ListView {
                id: trackList
                objectName: "trackList"
                anchors { fill: parent; margins: 1 }
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: root.pc.tracks
                currentIndex: -1
                highlightFollowsCurrentItem: false
                ScrollBar.vertical: ScrollBar {}

                // The same for the header and the rows
                readonly property bool hasAlbums: root.pc.albumCount > 1
                readonly property real numberWidth: 48
                readonly property real durationWidth: 80
                readonly property real textWidth: width - numberWidth - durationWidth
                readonly property real titleWidth: textWidth * (hasAlbums ? 0.4 : 0.6)
                readonly property real performerWidth: textWidth * (hasAlbums ? 0.25 : 0.4)
                readonly property real albumWidth: hasAlbums ? textWidth * 0.35 : 0

                headerPositioning: ListView.OverlayHeader
                header: Row {
                    z: 2
                    HeaderCell { text: qsTr("Track"); width: trackList.numberWidth }
                    HeaderCell { text: qsTr("Title"); width: trackList.titleWidth }
                    HeaderCell { text: qsTr("Artist"); width: trackList.performerWidth }
                    HeaderCell { text: qsTr("Album"); width: trackList.albumWidth; visible: trackList.hasAlbums }
                    HeaderCell { text: qsTr("Length"); width: trackList.durationWidth }
                }
                delegate: TrackDelegate {}
            }

            // Placeholder when no files are open
            MouseArea {
                anchors { fill: parent; topMargin: 30 }
                visible: !root.pc.hasMedia
                onClicked: fileDialog.open()

                Column {
                    anchors.centerIn: parent
                    spacing: 16

                    Icon {
                        anchors.horizontalCenter: parent.horizontalCenter
                        size: 96
                        path: root.iconPlay
                        color: root.palette.alternateBase
                    }
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        text: root.pc.loading ? qsTr("Reading files...")
                                              : qsTr("Drop SACD images, DSF or DSDIFF files here, or click to open them")
                        color: root.palette.placeholderText
                    }
                }
            }
        }

        Rectangle {
            id: details
            objectName: "details"
            SplitView.preferredHeight: 170
            SplitView.minimumHeight: 120
            color: root.palette.window
            border.color: root.lineColor

            RowLayout {
                anchors { fill: parent; margins: 10 }
                spacing: 14
                visible: root.pc.hasMedia

                Image {
                    Layout.fillHeight: true
                    Layout.preferredWidth: height
                    Layout.maximumWidth: root.width * 0.4
                    source: root.pc.album.cover ?? ""
                    sourceSize: Qt.size(560, 560)
                    fillMode: Image.PreserveAspectFit
                    asynchronous: true
                    visible: status === Image.Ready
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    spacing: 6

                    DetailText {
                        text: root.separated([root.pc.playing ? qsTr("Playing")
                                              : root.pc.active ? qsTr("Paused") : qsTr("Stopped"),
                                              root.pc.album.artist, root.pc.album.title])
                        font.bold: true
                    }
                    DetailText { text: root.pc.trackText }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 10

                        Label { text: root.formatTime(seekBar.pressed ? seekBar.value : root.pc.position) }
                        Slider {
                            id: seekBar
                            Layout.fillWidth: true
                            from: 0
                            to: Math.max(1, root.pc.duration)
                            focusPolicy: Qt.NoFocus
                            Accessible.name: qsTr("Position")
                            Binding {
                                target: seekBar
                                property: "value"
                                value: root.pc.position
                                when: !seekBar.pressed // Binding is disabled while dragging/clicking
                            }
                            onMoved: root.pc.seek(value)
                        }
                        Label { text: root.formatTime(root.pc.duration) }
                    }

                    DetailText {
                        text: root.separated([root.pc.album.format, root.pc.album.published])
                        color: root.palette.placeholderText
                    }
                    Item { Layout.fillHeight: true }
                }
            }

            Label {
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 10 }
                visible: !root.pc.hasMedia
                text: qsTr("Open files, or drop files and folders on the window. The details of the album appear here.")
                font.bold: true
                wrapMode: Text.Wrap
            }
        }
    }

    footer: Item {
        implicitHeight: statusBar.implicitHeight + 8

        RowLayout {
            id: statusBar
            anchors { fill: parent; leftMargin: 10; rightMargin: 10 }
            spacing: 8

            Label {
                Layout.fillWidth: true
                text: root.pc.loading ? qsTr("Reading files...")
                      : root.pc.output === "" ? "" : qsTr("Plays at %1").arg(root.pc.output)
                elide: Text.ElideRight
            }
            Icon {
                size: 16
                path: root.iconSpeaker
                color: root.palette.windowText
                opacity: root.pc.volume === 0 || root.pc.volumeFixed ? 0.4 : 1
            }
            Slider {
                objectName: "volumeSlider"
                from: 0; to: 1
                value: root.pc.volume
                enabled: !root.pc.volumeFixed
                focusPolicy: Qt.NoFocus
                Layout.preferredWidth: 130
                Accessible.name: qsTr("Volume")
                onMoved: root.pc.volume = value
            }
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
        id: errorBar
        objectName: "errorBar"
        anchors { bottom: parent.bottom; horizontalCenter: parent.horizontalCenter; bottomMargin: 8 }
        width: Math.min(errorText.implicitWidth + 24, root.width - 32)
        height: errorText.implicitHeight + 16
        radius: 2
        color: root.palette.toolTipBase
        border.color: "#c0392b"
        visible: opacity > 0
        opacity: 0

        Label {
            id: errorText
            anchors { fill: parent; margins: 8 }
            color: root.palette.toolTipText
            horizontalAlignment: Text.AlignHCenter
            textFormat: Text.PlainText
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
        property color color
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

    // An icon of the toolbar: white on a round badge, or without a badge in its own colour
    component ToolBarIcon: Item {
        id: toolBarIcon
        property string path
        property string label
        property color badgeColor
        property color iconColor
        readonly property bool hasBadge: iconColor.a === 0
        width: 26
        height: 26

        Rectangle {
            anchors.fill: parent
            radius: toolBarIcon.label === "" ? width / 2 : 5
            visible: toolBarIcon.hasBadge
            gradient: Gradient {
                GradientStop { position: 0; color: Qt.lighter(toolBarIcon.badgeColor, 1.15) }
                GradientStop { position: 1; color: toolBarIcon.badgeColor }
            }
        }
        Icon {
            anchors.centerIn: parent
            size: toolBarIcon.hasBadge ? 14 : 26
            path: toolBarIcon.path
            color: toolBarIcon.hasBadge ? "white" : toolBarIcon.iconColor
            visible: toolBarIcon.label === ""
        }
        Text {
            anchors.centerIn: parent
            text: toolBarIcon.label
            color: "white"
            font { pixelSize: 10; bold: true }
        }
    }

    component ToolBarButton: ToolButton {
        id: toolBarButton
        property string path
        property string label
        property color badgeColor: root.slate
        property color iconColor: "transparent"
        property string widestText: text    // Keeps the width when the text changes
        focusPolicy: Qt.NoFocus
        topPadding: 5; bottomPadding: 4
        leftPadding: 7; rightPadding: 7

        contentItem: Column {
            spacing: 3

            ToolBarIcon {
                anchors.horizontalCenter: parent.horizontalCenter
                path: toolBarButton.path
                label: toolBarButton.label
                badgeColor: toolBarButton.enabled ? toolBarButton.badgeColor : "#a9a9a9"
                iconColor: toolBarButton.iconColor
            }
            Label {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Math.ceil(metrics.advanceWidth) + 2
                text: toolBarButton.text
                horizontalAlignment: Text.AlignHCenter
                color: toolBarButton.palette.buttonText

                TextMetrics {
                    id: metrics
                    text: toolBarButton.widestText
                    font: toolBarButton.font
                }
            }
        }
    }

    // Shows the state of the player, also when the item that is chosen already is clicked
    component ChoiceItem: MenuItem {
        property bool chosen: false
        checkable: true
        checked: chosen
        onToggled: checked = Qt.binding(() => chosen)
    }

    // As wide as the longest name of a device
    component WideMenu: Menu {
        width: {
            let widest = 200
            for (let i = 0; i < count; ++i)
                widest = Math.max(widest, itemAt(i).implicitWidth)
            return widest
        }
    }

    component DetailText: Label {
        Layout.fillWidth: true
        visible: text !== ""
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }

    component HeaderCell: Rectangle {
        property alias text: headerText.text
        height: headerText.implicitHeight + 8
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.lighter(root.palette.button, 1.04) }
            GradientStop { position: 1; color: root.palette.button }
        }

        Label {
            id: headerText
            anchors { fill: parent; leftMargin: 6; rightMargin: 6 }
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
        }
        Rectangle {
            anchors { right: parent.right; top: parent.top; bottom: parent.bottom }
            width: 1
            color: root.lineColor
        }
        Rectangle {
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom }
            height: 1
            color: root.lineColor
        }
    }

    component TrackDelegate: ItemDelegate {
        id: trackItem
        required property int index
        required property int number
        required property string title
        required property string performer
        required property string album
        required property double duration
        readonly property bool isPlaying: index === root.pc.currentTrack && root.pc.active

        width: ListView.view.width
        padding: 0
        highlighted: ListView.isCurrentItem
        text: title
        font.bold: isPlaying
        focusPolicy: Qt.NoFocus
        onClicked: trackList.currentIndex = index
        onDoubleClicked: root.pc.playTrack(index)
        Accessible.onPressAction: root.pc.playTrack(index)

        background: Rectangle {
            color: trackItem.highlighted      ? root.palette.highlight
                 : trackItem.index % 2 === 1 ? root.palette.alternateBase
                 :                             root.palette.base
        }
        contentItem: Row {
            Item {
                width: trackList.numberWidth
                height: numberText.height

                TrackText {
                    id: numberText
                    row: trackItem
                    width: parent.width
                    text: trackItem.number
                    visible: !trackItem.isPlaying
                }
                Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    x: 6
                    size: 12
                    path: root.pc.playing ? root.iconPlay : root.iconPause
                    color: numberText.color
                    visible: trackItem.isPlaying
                }
            }
            TrackText { row: trackItem; text: trackItem.title; width: trackList.titleWidth }
            TrackText { row: trackItem; text: trackItem.performer; width: trackList.performerWidth }
            TrackText { row: trackItem; text: trackItem.album; width: trackList.albumWidth; visible: trackList.hasAlbums }
            TrackText { row: trackItem; text: root.formatTime(trackItem.duration); width: trackList.durationWidth }
        }
    }

    component TrackText: Label {
        required property ItemDelegate row
        topPadding: 3; bottomPadding: 3
        leftPadding: 6; rightPadding: 6
        color: row.highlighted ? root.palette.highlightedText : root.palette.text
        font: row.font
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }
}

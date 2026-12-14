import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Shapes

Window {
    id: panel
    required property Action captureAction
    required property var sceneNames
    required property string cameraStatus
    signal openRequested()

    // Independent of the editor, including when its last surface is closed.
    transientParent: null
    flags: Qt.Tool | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    title: "Fondo"
    color: "transparent"
    width: minimumWidth
    height: minimumHeight
    minimumWidth: 352
    maximumWidth: minimumWidth
    minimumHeight: Math.ceil(content.implicitHeight + 24)
    maximumHeight: minimumHeight

    // Hyprland can focus the window underneath the gap on the way from
    // the tray. Resume normal focus-out dismissal after the first entry.
    property bool pointerEntered: false
    onVisibleChanged: {
        pointerEntered = false
        dismiss.stop()
        if (visible) backend.prepare()
        else cameraChoice.popup.close()
    }
    onActiveChanged: {
        if (active || !visible) dismiss.stop()
        else if (pointerEntered) hide()
        else dismiss.start()
    }
    HoverHandler {
        onHoveredChanged: if (hovered) {
            panel.pointerEntered = true
            dismiss.stop()
        }
    }
    // Don't leave the panel open if the pointer went elsewhere instead.
    Timer {
        id: dismiss
        interval: 1500
        onTriggered: panel.hide()
    }

    readonly property color ink: theme.light ? "#202126" : "#f6f7fa"
    readonly property color muted: Qt.alpha(ink, 0.72)
    readonly property color line: Qt.alpha(ink, 0.13)
    readonly property color surface: Qt.tint(theme.background, Qt.alpha(ink, theme.light ? 0.03 : 0.075))
    readonly property color blue: theme.light ? "#006bdd" : "#0876e6"

    Shortcut { sequence: "Escape"; enabled: !cameraChoice.popup.visible; onActivated: panel.hide() }
    Shortcut { sequence: "Space"; enabled: panel.captureAction.enabled && !cameraChoice.popup.visible; onActivated: panel.captureAction.trigger() }
    Shortcut { sequence: "Q"; onActivated: Qt.quit() }

    component Glyph: Shape {
        id: glyph
        required property string path
        property color tint: panel.ink
        implicitWidth: 20
        implicitHeight: 20
        ShapePath {
            strokeColor: glyph.tint
            strokeWidth: 1.65
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.path }
        }
    }

    component PanelButton: AbstractButton {
        id: button
        hoverEnabled: true
        implicitHeight: 30
        implicitWidth: implicitContentWidth + 16
        background: Rectangle {
            radius: 8
            color: button.down ? panel.line : button.hovered ? Qt.alpha(panel.ink, 0.08) : "transparent"
            border.color: button.visualFocus ? panel.blue : "transparent"
        }
        contentItem: Label {
            text: button.text
            color: panel.ink
            font.pixelSize: 13
            font.weight: Font.Medium
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignHCenter
        }
    }

    component Effect: Switch {
        id: effect
        required property string symbol
        Layout.fillWidth: true
        implicitHeight: 42
        padding: 4
        spacing: 10
        opacity: enabled ? 1 : 0.48
        hoverEnabled: true
        background: Rectangle {
            radius: 9
            color: effect.hovered && effect.enabled ? Qt.alpha(panel.ink, 0.06) : "transparent"
            border.color: effect.visualFocus ? panel.blue : "transparent"
        }
        contentItem: RowLayout {
            spacing: 10
            Rectangle {
                implicitWidth: 30
                implicitHeight: 30
                radius: 15
                color: effect.checked ? panel.blue : panel.line
                Glyph {
                    anchors.centerIn: parent
                    path: effect.symbol
                    tint: effect.checked ? "white" : panel.ink
                }
            }
            Label {
                Layout.fillWidth: true
                color: panel.ink
                font.pixelSize: 14
                font.weight: Font.Medium
                text: effect.text
                elide: Text.ElideRight
            }
            Item { implicitWidth: effect.indicator.width }
        }
        indicator: Rectangle {
            x: effect.mirrored ? effect.leftPadding : effect.width - width - effect.rightPadding
            y: (effect.height - height) / 2
            width: 34
            height: 20
            radius: 10
            color: effect.checked ? panel.blue : Qt.alpha(panel.ink, 0.26)
            Rectangle {
                width: 16; height: 16; radius: 8
                y: 2
                x: effect.visualPosition * (parent.width - width - 4) + 2
                color: "white"
                Behavior on x { NumberAnimation { duration: 110 } }
            }
        }
    }

    // Keep both the live image and thumbnails rounded without a per-frame
    // shader or an extra render target. Only the inside corners are visible.
    component Picture: Item {
        property alias source: image.source
        property int rounding: 12
        clip: true
        Image {
            id: image
            anchors.fill: parent
            fillMode: Image.PreserveAspectCrop
            cache: false
        }
        Rectangle {
            z: 1
            anchors.fill: parent
            anchors.margins: -parent.rounding
            color: "transparent"
            border.color: panel.surface
            border.width: parent.rounding
            radius: parent.rounding * 2
            antialiasing: true
        }
    }

    Rectangle {
        anchors.fill: parent
        color: panel.surface
        radius: 20
        border.color: Qt.alpha(panel.ink, 0.22)
        LayoutMirroring.enabled: Qt.application.layoutDirection === Qt.RightToLeft
        LayoutMirroring.childrenInherit: true
        ColumnLayout {
            id: content
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.margins: 12
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                spacing: 8
                Image { Layout.leftMargin: 3; source: "qrc:/fondo.svg"; sourceSize.width: 24; sourceSize.height: 24 }
                Label { text: "Fondo"; color: panel.ink; font.pixelSize: 16; font.weight: Font.DemiBold }
                Item { Layout.fillWidth: true }
                Rectangle {
                    implicitWidth: 8; implicitHeight: 8; radius: 4
                    color: backend.live ? "#32cd6d" : backend.idle ? "#409cff" : backend.running ? "#ffac30" : panel.muted
                }
                Label {
                    color: panel.muted
                    font.pixelSize: 13
                    text: panel.cameraStatus
                }
                PanelButton {
                    implicitWidth: 28
                    implicitHeight: 28
                    Accessible.name: qsTr("Close")
                    contentItem: Item {
                        Glyph { anchors.centerIn: parent; path: "M5 5L15 15M5 15L15 5"; tint: panel.muted }
                    }
                    onClicked: panel.hide()
                }
            }

            Picture {
                Layout.fillWidth: true
                implicitHeight: 184
                source: panel.visible && backend.gallery ? "image://fondo/frame/" + backend.revision : ""
                Rectangle {
                    anchors.fill: parent
                    gradient: Gradient {
                        GradientStop { position: 0.62; color: "transparent" }
                        GradientStop { position: 1; color: "#b8000000" }
                    }
                }
                RowLayout {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 12
                    ComboBox {
                        id: cameraChoice
                        objectName: "trayCamera"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        implicitHeight: 32
                        Accessible.name: qsTr("Camera")
                        model: backend.cameras
                        currentIndex: backend.camera
                        displayText: count ? currentText : qsTr("No camera detected")
                        enabled: count > 0 && !backend.hasReaders
                        onEnabledChanged: if (!enabled) popup.close()
                        onActivated: index => backend.selectCamera(index)
                        hoverEnabled: true
                        font.pixelSize: 13
                        font.weight: Font.DemiBold
                        leftPadding: mirrored ? 32 : 10
                        rightPadding: mirrored ? 10 : 32
                        background: Rectangle {
                            radius: 8
                            color: cameraChoice.hovered || cameraChoice.down ? "#c0000000" : "#80000000"
                            border.color: cameraChoice.visualFocus ? "white" : "#60ffffff"
                        }
                        contentItem: Label {
                            text: cameraChoice.displayText
                            textFormat: Text.PlainText
                            font: cameraChoice.font
                            elide: Text.ElideRight
                            verticalAlignment: Text.AlignVCenter
                            color: "white"
                        }
                        indicator: Glyph {
                            x: cameraChoice.mirrored ? 6 : cameraChoice.width - width - 6
                            anchors.verticalCenter: parent.verticalCenter
                            tint: "white"
                            visible: cameraChoice.count > 0
                            path: backend.hasReaders ? "M5 9H15V17H5ZM7 9V6a3 3 0 0 1 6 0V9" : "M5 8L10 13L15 8"
                        }
                        popup.y: -cameraChoice.popup.height - 4
                        popup.background: Rectangle {
                            radius: 10
                            color: panel.surface
                            border.color: Qt.alpha(panel.ink, 0.3)
                        }
                        delegate: ItemDelegate {
                            id: option
                            required property int index
                            required property string modelData
                            width: cameraChoice.width
                            height: 36
                            text: modelData
                            leftInset: 5
                            rightInset: 5
                            horizontalPadding: 14
                            highlighted: cameraChoice.highlightedIndex === index
                            background: Rectangle {
                                radius: 6
                                color: option.highlighted ? panel.blue : "transparent"
                            }
                            contentItem: Label {
                                text: option.text
                                textFormat: Text.PlainText
                                elide: Text.ElideRight
                                verticalAlignment: Text.AlignVCenter
                                color: option.highlighted ? "white" : panel.ink
                                font.pixelSize: 13
                                font.weight: cameraChoice.currentIndex === option.index ? Font.Bold : Font.Normal
                            }
                        }
                    }
                    Label {
                        visible: backend.live && backend.fps > 0
                        text: qsTr("%1 fps").arg(backend.fps)
                        font.pixelSize: 12
                        color: "white"
                    }
                }
                Label {
                    visible: !!backend.notice
                    anchors.fill: parent
                    padding: 14
                    text: backend.notice
                    textFormat: Text.PlainText
                    color: "white"
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                    horizontalAlignment: Text.AlignHCenter
                    background: Rectangle { color: "#c0000000" }
                    TapHandler { onTapped: backend.dismiss() }
                }
            }

            AbstractButton {
                id: start
                objectName: "trayCapture"
                Layout.fillWidth: true
                implicitHeight: 38
                hoverEnabled: true
                action: panel.captureAction
                opacity: enabled ? 1 : 0.52
                background: Rectangle {
                    readonly property color base: backend.running ? "#ce3942" : panel.blue
                    color: start.down ? Qt.darker(base, 1.18) : start.hovered ? Qt.lighter(base, 1.1) : base
                    radius: 10
                    border.color: start.visualFocus ? "white" : "transparent"
                }
                contentItem: Item {
                    RowLayout {
                        anchors.centerIn: parent
                        spacing: 8
                        Shape {
                            implicitWidth: 12; implicitHeight: 12
                            ShapePath {
                                strokeColor: "white"
                                strokeWidth: 1.5
                                fillColor: "white"
                                joinStyle: ShapePath.RoundJoin
                                PathSvg { path: backend.running ? "M1 1H11V11H1Z" : "M2 1L11 6L2 11Z" }
                            }
                        }
                        Label { text: start.text; color: "white"; font.pixelSize: 14; font.weight: Font.DemiBold }
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Label {
                    Layout.fillWidth: true
                    text: backend.idle ? qsTr("Waiting for an app to connect") : qsTr("Virtual camera")
                    elide: Text.ElideRight
                    font.pixelSize: 13
                    color: panel.muted
                }
                Label {
                    text: backend.published ? (backend.loopback ? "V4L2" : "PipeWire") : panel.cameraStatus
                    color: panel.ink
                    font.pixelSize: 13
                    font.weight: Font.Medium
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: panel.line }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Effect {
                    objectName: "trayFollow"
                    text: qsTr("Follow me")
                    symbol: "M2 7V3H6M14 3H18V7M18 13V17H14M6 17H2V13M7.5 8a2.5 2.5 0 1 0 5 0a2.5 2.5 0 1 0 -5 0M6 14q4 -4 8 0"
                    enabled: backend.camera >= 0
                    checked: backend.autoFrame
                    onClicked: backend.setAutoFrame(checked)
                }
                Effect {
                    objectName: "trayMirror"
                    text: qsTr("Mirror camera")
                    symbol: "M10 2V18M7 5L2 15H7ZM13 5L18 15H13Z"
                    checked: backend.mirror
                    onClicked: backend.setMirror(checked)
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: panel.line }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 4
                Layout.rightMargin: 4
                Label { text: qsTr("Background"); color: panel.ink; font.pixelSize: 13; font.weight: Font.DemiBold }
                Item { Layout.fillWidth: true }
                Label { text: panel.sceneNames[backend.style]; color: panel.muted; font.pixelSize: 13 }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: 4
                Repeater {
                    model: backend.hasCustom ? 5 : 4
                    delegate: AbstractButton {
                        id: tile
                        required property int index
                        objectName: "trayScene" + index
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        implicitHeight: 48
                        hoverEnabled: true
                        enabled: backend.gallery > 0
                        text: panel.sceneNames[index]
                        checked: backend.style === index
                        padding: 4
                        background: Rectangle {
                            color: "transparent"
                            radius: 10
                            border.width: 2
                            border.color: tile.checked ? panel.blue : tile.hovered || tile.visualFocus ? panel.muted : "transparent"
                        }
                        contentItem: Picture {
                            rounding: 6
                            source: panel.visible && backend.gallery ? "image://fondo/tile/" + tile.index + "/" + backend.gallery : ""
                        }
                        ToolTip.visible: hovered
                        ToolTip.delay: 450
                        ToolTip.text: text
                        onClicked: backend.choose(index)
                    }
                }
            }
            Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: panel.line }
            RowLayout {
                Layout.fillWidth: true
                PanelButton {
                    objectName: "trayOpen"
                    text: qsTr("Open Fondo")
                    onClicked: panel.openRequested()
                }
                Item { Layout.fillWidth: true }
                PanelButton { text: qsTr("Quit"); onClicked: Qt.quit() }
            }
        }
    }
}

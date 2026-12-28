import QtQuick
import QtQuick.Controls
import QtQuick.Controls.Material
import QtQuick.Layouts
import QtQuick.Shapes

ApplicationWindow {
    id: win
    width: 440
    height: 580
    minimumWidth: 360
    minimumHeight: 480
    visible: true
    title: backend.running ? "%1 · Pomo".arg(win.timeText) : "Pomo"
    color: skin.background

    Material.theme: skin.light ? Material.Light : Material.Dark
    Material.accent: win.phaseColor
    Material.background: skin.background
    Material.foreground: skin.foreground

    readonly property bool rightToLeft: Qt.application.layoutDirection === Qt.RightToLeft
    readonly property color phaseColor: [skin.focus, skin.shortBreak, skin.longBreak][backend.phase]
    readonly property var phaseNames: [qsTr("Focus"), qsTr("Short break"), qsTr("Long break")]
    // Single keys stand down while a popup has the window's attention.
    readonly property bool idle: !help.visible && !confirmQuit.visible
    property bool quitting: false
    readonly property bool onWindows: Qt.platform.os === "windows"

    // Minutes and seconds in the language's own digits. Bindings pass the
    // language so they re-render when it changes.
    function twoDigits(n, language) {
        const text = n.toLocaleString(Qt.locale(), 'f', 0)
        return n < 10 ? Qt.locale().zeroDigit + text : text
    }
    readonly property string timeText: twoDigits(Math.floor(backend.remainingSeconds / 60), translator.language)
                                       + ":" + twoDigits(backend.remainingSeconds % 60, translator.language)

    function skinLabel(name) {
        switch (name) {
        case "tomato": return qsTr("Tomato")
        case "forest": return qsTr("Forest")
        case "ocean": return qsTr("Ocean")
        case "dusk": return qsTr("Dusk")
        case "paper": return qsTr("Paper")
        default: return "Omarchy"
        }
    }

    function percent(n, language) {
        return qsTr("%1%").arg(n.toLocaleString(Qt.locale(), 'f', 0))
    }

    function changeVolume(step) {
        backend.changeVolume(step)
        toast.show(qsTr("Chime volume: %1").arg(percent(backend.volume, translator.language)))
    }

    function selectSkin(step) {
        skin.cycle(step)
        toast.show(qsTr("Theme: %1").arg(skinLabel(skin.name)))
    }

    // A period started, or paused partway, is lost on quitting, so ask first.
    function requestQuit() {
        if (backend.started)
            confirmQuit.open()
        else
            Qt.quit()
    }

    onClosing: close => {
        if (backend.started && !win.quitting) {
            close.accepted = false
            confirmQuit.open()
        }
    }

    Shortcut { sequence: "?"; enabled: !confirmQuit.visible; onActivated: help.opened ? help.close() : help.open() }
    Shortcut { sequence: "Q"; enabled: win.idle; onActivated: win.requestQuit() }
    Shortcut { sequence: "Space"; enabled: win.idle; onActivated: backend.toggle() }
    Shortcut { sequence: "R"; enabled: win.idle; onActivated: backend.reset() }
    Shortcut { sequence: "S"; enabled: win.idle; onActivated: backend.skip() }
    Shortcut { sequence: "1"; enabled: win.idle; onActivated: backend.selectPhase(0) }
    Shortcut { sequence: "2"; enabled: win.idle; onActivated: backend.selectPhase(1) }
    Shortcut { sequence: "3"; enabled: win.idle; onActivated: backend.selectPhase(2) }
    Shortcut { sequences: ["Up", "+", "="]; enabled: win.idle; onActivated: backend.adjustLength(1) }
    Shortcut { sequences: ["Down", "-"]; enabled: win.idle; onActivated: backend.adjustLength(-1) }
    Shortcut {
        sequence: "P"
        enabled: win.idle
        onActivated: {
            backend.cyclePreset()
            const n = m => m.toLocaleString(Qt.locale(), 'f', 0)
            toast.show(qsTr("Timings: %1 / %2 / %3 min").arg(n(backend.focusMinutes)).arg(n(backend.shortMinutes))
                       .arg(n(backend.longMinutes)))
        }
    }
    Shortcut { sequence: "M"; enabled: win.idle; onActivated: backend.toggleSound() }
    Shortcut { sequence: "C"; enabled: win.idle; onActivated: backend.previewChime() }
    Shortcut { sequence: "V"; enabled: win.idle; onActivated: win.changeVolume(1) }
    Shortcut { sequence: "Shift+V"; enabled: win.idle; onActivated: win.changeVolume(-1) }
    Shortcut { sequence: "T"; enabled: win.idle; onActivated: win.selectSkin(1) }
    Shortcut { sequence: "Shift+T"; enabled: win.idle; onActivated: win.selectSkin(-1) }
    Shortcut { sequences: [StandardKey.Undo]; enabled: win.idle; onActivated: backend.undo() }
    Shortcut { sequences: [StandardKey.Redo]; enabled: win.idle; onActivated: backend.redo() }

    // Right-to-left languages mirror the window; the Translator sets the
    // application's layout direction.
    Item {
        anchors.fill: parent
        LayoutMirroring.enabled: win.rightToLeft
        LayoutMirroring.childrenInherit: true

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 24
            spacing: 16

            Label {
                objectName: "notifierMissing"
                visible: backend.notifierMissing
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: skin.light ? "#b3261e" : "#f2b8b5"
                text: win.onWindows
                      ? qsTr("Windows didn't show a notification, so the end of a period only shows here.")
                      : qsTr("notify-send isn't installed, so the end of a period only shows here. Install libnotify for a notification.")
            }

            Label {
                objectName: "soundProblem"
                visible: backend.soundOn && backend.soundProblem !== ""
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignHCenter
                color: skin.light ? "#b3261e" : "#f2b8b5"
                text: win.onWindows
                      ? qsTr("The chime didn't play. Check that a sound output is connected and selected in Windows.")
                      : backend.soundProblem === "player"
                      ? qsTr("Can't play the chime: neither pw-play nor paplay is installed.")
                      : qsTr("The chime didn't play. Check that PipeWire is running and an output is selected.")
            }

            // The kinds of period; the current one is filled with its color.
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 6

                Repeater {
                    model: 3
                    delegate: Rectangle {
                        id: chip
                        required property int index
                        readonly property bool current: backend.phase === index
                        readonly property color tint: [skin.focus, skin.shortBreak, skin.longBreak][index]
                        objectName: "phase" + index
                        implicitWidth: chipLabel.implicitWidth + 24
                        implicitHeight: chipLabel.implicitHeight + 12
                        radius: Math.min(4, theme.radius)
                        color: current ? tint : chipMouse.containsMouse ? skin.track : "transparent"

                        Label {
                            id: chipLabel
                            anchors.centerIn: parent
                            text: win.phaseNames[chip.index]
                            font.pixelSize: 14
                            font.bold: chip.current
                            color: chip.current ? skin.readableOn(chip.tint) : skin.muted
                        }
                        MouseArea {
                            id: chipMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: backend.selectPhase(chip.index)
                        }
                    }
                }
            }

            // The ring drains as the period runs down.
            Item {
                id: dial
                Layout.fillWidth: true
                Layout.fillHeight: true
                readonly property real size: Math.min(width, height)
                readonly property real stroke: Math.max(6, size * 0.03)

                Shape {
                    id: ring
                    width: dial.size
                    height: dial.size
                    anchors.centerIn: parent
                    preferredRendererType: Shape.CurveRenderer
                    readonly property real r: (dial.size - dial.stroke) / 2

                    ShapePath {
                        strokeColor: skin.track
                        strokeWidth: dial.stroke
                        fillColor: "transparent"
                        PathAngleArc {
                            centerX: ring.width / 2; centerY: ring.height / 2
                            radiusX: ring.r; radiusY: ring.r
                            startAngle: 0; sweepAngle: 360
                        }
                    }
                    ShapePath {
                        strokeColor: arc.sweepAngle > 0.5 ? win.phaseColor : "transparent"
                        strokeWidth: dial.stroke
                        fillColor: "transparent"
                        capStyle: ShapePath.RoundCap
                        PathAngleArc {
                            id: arc
                            centerX: ring.width / 2; centerY: ring.height / 2
                            radiusX: ring.r; radiusY: ring.r
                            startAngle: -90
                            sweepAngle: 360 * (1 - backend.progress)
                            // Glides between the once-a-second updates while
                            // running; a reset or a new period jumps.
                            Behavior on sweepAngle {
                                enabled: backend.running
                                NumberAnimation { duration: 1000 }
                            }
                        }
                    }
                }

                ColumnLayout {
                    id: readout
                    anchors.centerIn: parent
                    width: ring.r * 1.5
                    spacing: dial.size * 0.02

                    Label {
                        objectName: "time"
                        Layout.alignment: Qt.AlignHCenter
                        text: win.timeText
                        font.pixelSize: Math.max(24, Math.round(dial.size * 0.2))
                        font.weight: Font.DemiBold
                        font.features: { "tnum": 1 }
                        color: skin.foreground
                    }
                    Label {
                        objectName: "phaseLabel"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: parent.width
                        elide: Text.ElideRight
                        text: backend.started ? win.phaseNames[backend.phase]
                                              : qsTr("%1 · %Ln min", "", backend.lengthMinutes).arg(win.phaseNames[backend.phase])
                        font.pixelSize: Math.max(12, Math.round(dial.size * 0.05))
                        color: win.phaseColor
                    }
                    // Where this round of focus periods has got to.
                    Row {
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: dial.size * 0.02
                        spacing: 8
                        Repeater {
                            model: backend.cycleLength
                            delegate: Rectangle {
                                required property int index
                                width: 10; height: 10; radius: 5
                                color: index < backend.cycleCount ? skin.focus : skin.track
                            }
                        }
                    }
                    Label {
                        objectName: "today"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.maximumWidth: parent.width
                        elide: Text.ElideRight
                        text: qsTr("%Ln focus periods today", "", backend.todayCount)
                        color: skin.muted
                        font.pixelSize: Math.max(11, Math.round(dial.size * 0.035))
                    }
                }

                Label {
                    id: toast
                    objectName: "toast"
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.top: readout.bottom
                    anchors.topMargin: dial.size * 0.06
                    width: Math.min(implicitWidth, ring.r * 1.5)
                    elide: Text.ElideRight
                    opacity: 0
                    color: skin.muted
                    font.pixelSize: 13
                    function show(message) {
                        text = message
                        opacity = 1
                        toastTimer.restart()
                    }
                    Behavior on opacity { NumberAnimation { duration: 200 } }
                    Timer { id: toastTimer; interval: 1400; onTriggered: toast.opacity = 0 }
                }
            }

            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: 12

                Button {
                    objectName: "resetButton"
                    text: qsTr("Reset")
                    flat: true
                    enabled: backend.started
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.reset()
                }
                Button {
                    id: toggleButton
                    objectName: "toggleButton"
                    Layout.preferredWidth: Math.max(140, implicitWidth)
                    text: backend.running ? qsTr("Pause") : backend.started ? qsTr("Resume") : qsTr("Start")
                    highlighted: true
                    focusPolicy: Qt.NoFocus
                    // Material.roundedScale isn't inherited, and takes a
                    // binding, not a literal number.
                    Material.roundedScale: theme.radius
                    onClicked: backend.toggle()
                    // A highlighted button colors its caption by Material's
                    // own rule, so it can't read on every period's color.
                    contentItem: Label {
                        text: toggleButton.text
                        font: toggleButton.font
                        color: skin.readableOn(win.phaseColor)
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                }
                Button {
                    objectName: "skipButton"
                    text: qsTr("Skip")
                    flat: true
                    focusPolicy: Qt.NoFocus
                    Material.roundedScale: theme.radius
                    onClicked: backend.skip()
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item { Layout.fillWidth: true }

                // The chime, on or muted: a speaker with sound waves, or
                // crossed out.
                Item {
                    id: speaker
                    objectName: "soundToggle"
                    implicitWidth: 28
                    implicitHeight: 22
                    readonly property color ink: speakerMouse.containsMouse ? skin.foreground : skin.muted

                    Shape {
                        anchors.centerIn: parent
                        width: 22; height: 18
                        preferredRendererType: Shape.CurveRenderer
                        // Drawn left to right in every language: a speaker
                        // faces the same way whichever way text runs.
                        ShapePath {
                            fillColor: speaker.ink
                            strokeColor: "transparent"
                            startX: 1; startY: 6
                            PathLine { x: 5; y: 6 }
                            PathLine { x: 10; y: 1 }
                            PathLine { x: 10; y: 17 }
                            PathLine { x: 5; y: 12 }
                            PathLine { x: 1; y: 12 }
                            PathLine { x: 1; y: 6 }
                        }
                        // One sound wave below full volume, two from it up.
                        ShapePath {
                            strokeColor: backend.soundOn ? speaker.ink : "transparent"
                            strokeWidth: 1.6
                            fillColor: "transparent"
                            capStyle: ShapePath.RoundCap
                            startX: 13.5; startY: 6
                            PathArc { x: 13.5; y: 12; radiusX: 4; radiusY: 4 }
                        }
                        ShapePath {
                            strokeColor: backend.soundOn && backend.volume >= 100 ? speaker.ink : "transparent"
                            strokeWidth: 1.6
                            fillColor: "transparent"
                            capStyle: ShapePath.RoundCap
                            startX: 16; startY: 3
                            PathArc { x: 16; y: 15; radiusX: 7.5; radiusY: 7.5 }
                        }
                        ShapePath {
                            strokeColor: backend.soundOn ? "transparent" : speaker.ink
                            strokeWidth: 1.6
                            fillColor: "transparent"
                            capStyle: ShapePath.RoundCap
                            startX: 14; startY: 6
                            PathLine { x: 20; y: 12 }
                            PathMove { x: 20; y: 6 }
                            PathLine { x: 14; y: 12 }
                        }
                    }
                    MouseArea {
                        id: speakerMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: backend.toggleSound()
                        // Scrolling over the speaker turns the chime up or
                        // down, a step a notch.
                        onWheel: wheel => {
                            if (wheel.angleDelta.y !== 0)
                                win.changeVolume(wheel.angleDelta.y > 0 ? 1 : -1)
                        }
                    }
                    ToolTip.visible: speakerMouse.containsMouse
                    ToolTip.text: backend.soundOn ? qsTr("Click to mute (M), scroll for volume (V)")
                                                  : qsTr("Chime muted: click to unmute (M)")
                    ToolTip.delay: 400
                }

                Label {
                    objectName: "volume"
                    visible: backend.soundOn
                    text: win.percent(backend.volume, translator.language)
                    color: skin.muted
                    font.pixelSize: 13
                    font.features: { "tnum": 1 }
                }

                // Pomo's themes, each shown as its background with its focus
                // color inside.
                Repeater {
                    model: skin.palettes
                    delegate: Rectangle {
                        id: swatch
                        required property var modelData
                        objectName: "swatch_" + modelData.name
                        readonly property bool current: skin.name === modelData.name
                        width: 22; height: 22; radius: 11
                        color: modelData.background
                        border.width: current ? 2 : 1
                        border.color: current ? skin.foreground : skin.track

                        Rectangle {
                            anchors.centerIn: parent
                            width: 10; height: 10; radius: 5
                            color: swatch.modelData.focus
                        }
                        MouseArea {
                            id: swatchMouse
                            anchors.fill: parent
                            hoverEnabled: true
                            cursorShape: Qt.PointingHandCursor
                            onClicked: skin.select(swatch.modelData.name)
                        }
                        ToolTip.visible: swatchMouse.containsMouse
                        ToolTip.text: win.skinLabel(modelData.name)
                        ToolTip.delay: 400
                    }
                }
            }
        }
    }

    Popup {
        id: help
        objectName: "help"
        // Material's own dim is light on a dark theme; this darkens either way.
        Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, skin.light ? 0.25 : 0.55) }
        anchors.centerIn: Overlay.overlay
        modal: true
        focus: true
        padding: 24
        background: Rectangle {
            color: skin.background
            border.color: skin.track
            radius: theme.radius
        }

        TextMetrics { id: widestKey; text: "Ctrl+Shift+Z"; font.bold: true }

        ColumnLayout {
            spacing: 8
            // A popup is not an Item and doesn't inherit the window's
            // mirroring, so its content opts in.
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Repeater {
                model: [
                    { keys: "Space", action: qsTr("Start or pause") },
                    { keys: "R", action: qsTr("Reset this period") },
                    { keys: "S", action: qsTr("Skip to the next period") },
                    { keys: "1 2 3", action: qsTr("Focus, short break, long break") },
                    { keys: "↑ ↓", action: qsTr("A minute longer or shorter") },
                    { keys: "P", action: qsTr("Switch between the usual timings") },
                    { keys: "C", action: qsTr("Hear the chime for this period") },
                    { keys: "M", action: qsTr("Mute or unmute the chime") },
                    { keys: "V", action: qsTr("Chime louder") },
                    { keys: "Shift+V", action: qsTr("Chime softer") },
                    { keys: "T", action: qsTr("Next theme") },
                    { keys: "Shift+T", action: qsTr("Previous theme") },
                    { keys: "Ctrl+Z", action: qsTr("Undo") },
                    { keys: "Ctrl+Shift+Z", action: qsTr("Redo") },
                    { keys: "?", action: qsTr("Show or hide the shortcuts") },
                    { keys: "Q", action: qsTr("Quit") }
                ]
                delegate: RowLayout {
                    required property var modelData
                    spacing: 24

                    Label {
                        Layout.preferredWidth: widestKey.advanceWidth
                        text: modelData.keys
                        color: win.phaseColor
                        font.bold: true
                    }
                    Label { text: modelData.action; color: skin.foreground }
                }
            }
        }
    }

    Popup {
        id: confirmQuit
        objectName: "confirmQuit"
        // Material's own dim is light on a dark theme; this darkens either way.
        Overlay.modal: Rectangle { color: Qt.rgba(0, 0, 0, skin.light ? 0.25 : 0.55) }
        anchors.centerIn: Overlay.overlay
        width: Math.min(360, win.width - 48)
        modal: true
        focus: true
        padding: 24
        onOpened: keepButton.forceActiveFocus()
        background: Rectangle {
            color: skin.background
            border.color: skin.track
            radius: theme.radius
        }

        ColumnLayout {
            anchors.fill: parent
            spacing: 20
            LayoutMirroring.enabled: win.rightToLeft
            LayoutMirroring.childrenInherit: true

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: backend.phase === 0 ? qsTr("Quit and lose this focus period?") : qsTr("Quit and lose this break?")
                color: skin.foreground
                font.pixelSize: 15
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: 8

                // Escape, or Return on the first button, loses nothing.
                Button {
                    id: keepButton
                    objectName: "keepButton"
                    text: qsTr("Keep going")
                    flat: true
                    Material.roundedScale: theme.radius
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: confirmQuit.close()
                }
                Button {
                    objectName: "quitButton"
                    text: qsTr("Quit")
                    flat: true
                    Material.roundedScale: theme.radius
                    Keys.onReturnPressed: clicked()
                    Keys.onEnterPressed: clicked()
                    onClicked: {
                        win.quitting = true
                        Qt.quit()
                    }
                }
            }
        }
    }
}

import ActivityKit
import SwiftUI
import WidgetKit

/// Beside the clock. Whoever finds the phone must not read answers there, so it only says what the Kiste does.
struct Beside: View {
    @Environment(\.widgetFamily) private var family
    let glance: Glance
    var body: some View { Clockside(family: family, glance: glance).containerBackground(.clear, for: .widget) }
}

struct Clockside: View {
    let family: WidgetFamily, glance: Glance

    private var sign: String { glance.listening ? "arrow.up" : glance.recording ? "stop.fill" : glance.waits ? "ellipsis" : glance.speaks ? "waveform" : "mic.fill" }

    var body: some View {
        Group {
            switch family {
            case .accessoryInline:
                Label { Text(glance.says) } icon: { Image(systemName: sign) }
            case .accessoryRectangular:
                Talk(sends: glance.listening || glance.recording, name: glance.says) {
                    HStack(spacing: 10) {
                        Image(systemName: sign).font(.system(size: 24, weight: .semibold)).widgetAccentable()
                        VStack(alignment: .leading) {
                            Text(verbatim: "Kiste").font(.headline)
                            Text(glance.says).font(.subheadline).lineLimit(1).minimumScaleFactor(0.7)
                        }
                        Spacer(minLength: 0)
                    }.frame(maxHeight: .infinity)
                }
            default:
                Talk(sends: glance.listening || glance.recording, name: glance.says) {
                    ZStack { AccessoryWidgetBackground(); Image(systemName: sign).font(.system(size: 26, weight: .semibold)).widgetAccentable() }
                }
            }
        }
    }
}

struct LockWidget: Widget {
    var body: some WidgetConfiguration {
        StaticConfiguration(kind: "lock", provider: Source()) { Beside(glance: $0.glance) }
            .configurationDisplayName("Kiste")
            .description("Talk from the Lock Screen.")
            .supportedFamilies([.accessoryCircular, .accessoryRectangular, .accessoryInline])
    }
}

/// For the Control Center and the two places at the bottom of the Lock Screen.
struct TalkControl: ControlWidget {
    var body: some ControlWidgetConfiguration {
        StaticControlConfiguration(kind: "talk") {
            ControlWidgetButton(action: TalkIntent(.ask)) { Label("Ask", systemImage: "mic.fill") }
        }.displayName("Ask the Kiste").description("Listens at once.")
    }
}

struct DictateControl: ControlWidget {
    var body: some ControlWidgetConfiguration {
        StaticControlConfiguration(kind: "dictate") {
            ControlWidgetButton(action: TalkIntent(.dictation)) { Label("Dictate", systemImage: "pencil") }
        }.displayName("Dictate with the Kiste").description("The text is copied, ready to be pasted.")
    }
}

// ---------------------------------------------------------------- while it is at work

struct AtWork: View {
    let s: KisteAttributes.ContentState

    var body: some View {
        let look = Look.named(s.design), live = s.listening || s.recording
        VStack(alignment: .leading, spacing: 8) {
            HStack(spacing: 12) {
                Talk(sends: s.listening || s.recording, name: "Talk") {
                    RoundedRectangle(cornerRadius: look.square ? 0 : 24).fill(live ? AnyShapeStyle(Color(red: 0.9, green: 0.28, blue: 0.3)) : AnyShapeStyle(look.glow(s.mode))).frame(width: 48, height: 48)
                        .overlay(Image(systemName: s.recording ? "stop.fill" : live ? "arrow.up" : "mic.fill").font(.system(size: 20, weight: .semibold)).foregroundStyle(live ? .white : look("ink")))
                }
                VStack(alignment: .leading, spacing: 2) {
                    HStack(spacing: 6) {
                        Text(s.says).font(.system(size: 16, weight: .semibold)).foregroundStyle(s.trouble ? look("bad") : look("fg"))
                        if s.busy, s.state != "speaking" { Text(s.since, style: .timer).font(.system(size: 14)).monospacedDigit().foregroundStyle(look("dim")).frame(maxWidth: 52, alignment: .leading) }
                    }
                    if !s.question.isEmpty { Text(s.question).font(.system(size: 13)).foregroundStyle(look("dim")).lineLimit(1).privacySensitive() }
                }
                Spacer(minLength: 0)
                if s.state == "speaking" {
                    Tap(intent: ActIntent("pause"), name: "Pause") { Sign(name: s.paused ? "play.fill" : "pause.fill", color: s.paused ? look("warn") : look("fg")).frame(width: 40) }
                }
                if s.busy, !s.recording {
                    Tap(intent: ActIntent("stop"), name: "Stop") { Sign(name: "xmark", color: look("bad")).frame(width: 40) }
                } else if !s.text.isEmpty {
                    Tap(intent: ReadIntent(), name: "Read the last answer again") { Sign(name: "play.fill", color: look("p2")).frame(width: 40) }
                }
            }
            if !s.text.isEmpty { Text(s.text).font(.system(size: 15)).foregroundStyle(look("fg")).lineLimit(4).privacySensitive() }
        }
        .padding(14).fontDesign(look.mono ? .monospaced : .rounded)
        .activityBackgroundTint(look("bg")).activitySystemActionForegroundColor(look("fg"))
    }
}

struct WorkActivity: Widget {
    var body: some WidgetConfiguration {
        ActivityConfiguration(for: KisteAttributes.self) { AtWork(s: $0.state) } dynamicIsland: { context in
            let s = context.state, look = Look.named(s.design)
            return DynamicIsland {
                DynamicIslandExpandedRegion(.center) { Text(s.says).font(.headline) }
                DynamicIslandExpandedRegion(.bottom) {
                    VStack(spacing: 8) {
                        if !s.text.isEmpty { Text(s.text).font(.subheadline).lineLimit(3) }
                        HStack {
                            Talk(sends: s.listening || s.recording, name: "Talk") { Sign(name: s.listening ? "arrow.up" : "mic.fill", color: look("accent")) }
                            Tap(intent: ActIntent("stop"), name: "Stop") { Sign(name: "xmark", color: look("bad")) }
                        }
                    }
                }
            } compactLeading: {
                Image(systemName: s.listening || s.recording ? "waveform" : s.state == "speaking" ? "speaker.wave.2.fill" : "ellipsis").foregroundStyle(look("accent"))
            } compactTrailing: {
                Text(s.since, style: .timer).monospacedDigit().frame(maxWidth: 44)
            } minimal: { Image(systemName: "waveform").foregroundStyle(look("accent")) }
        }
    }
}

@main
struct Widgets: WidgetBundle {
    var body: some Widget {
        HomeWidget()
        LockWidget()
        TalkControl()
        DictateControl()
        WorkActivity()
    }
}

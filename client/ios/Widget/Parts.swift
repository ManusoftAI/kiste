import AppIntents
import SwiftUI
import WidgetKit

/// Everything a button looks like. No button lies on another one, and none is smaller than a finger.
struct Tap<I: AppIntent, V: View>: View {
    let intent: I
    let name: LocalizedStringResource
    @ViewBuilder let look: V

    var body: some View {
        Button(intent: intent) { look.contentShape(Rectangle()) }.buttonStyle(.plain).accessibilityLabel(Text(name))
    }
}

/// The big button, wherever it is: begins to listen, and sends.
struct Talk<V: View>: View {
    let sends: Bool, name: LocalizedStringResource
    @ViewBuilder let look: V

    var body: some View {
        if sends { Tap(intent: ActIntent("talk"), name: name) { look } } else { Tap(intent: TalkIntent(), name: name) { look } }
    }
}

struct Sign: View {
    let name: String
    var color: Color
    var size = 19.0
    var body: some View { Image(systemName: name).font(.system(size: size, weight: .semibold)).foregroundStyle(color).frame(maxWidth: .infinity, minHeight: 44) }
}

/// The big button of the Kiste. What it shows is what the next tap does.
struct Ball: View {
    let glance: Glance, look: Look, size: Double

    private var sign: String {
        if glance.recording { return "stop.fill" }
        if glance.listening { return "arrow.up" }
        switch glance.mode {
        case "dictation": return "pencil"
        case "meeting": return "person.2.fill"
        case "kids": return "face.smiling.inverse"
        default: return "mic.fill"
        }
    }

    var body: some View {
        let mode = glance.mode, live = glance.listening || glance.recording
        let red = LinearGradient(colors: [Color(red: 1, green: 0.48, blue: 0.35), Color(red: 0.94, green: 0.27, blue: 0.27), Color(red: 0.75, green: 0.07, blue: 0.24)], startPoint: .topLeading, endPoint: .bottomTrailing)
        let shape = look.square ? AnyShape(Rectangle()) : AnyShape(Circle())
        Talk(sends: live, name: live ? glance.says : "Talk") {
            shape.fill(live ? red : look.glow(mode)).frame(width: size, height: size)
                .overlay(Image(systemName: sign).font(.system(size: size * 0.36, weight: .semibold)).foregroundStyle(live ? .white : look("ink")))
                .padding(size * 0.08)
                .background(shape.fill((look.looks[mode]?[1] ?? look("accent")).opacity(live ? 0 : 0.16)))
                .widgetAccentable()
        }
    }
}

/// What it does right now, with the time it has been at it.
struct Says: View {
    let glance: Glance, look: Look
    var size = 15.0
    var short = false

    var body: some View {
        HStack(spacing: 6) {
            Text(short && glance.listening ? "Send" : glance.says).foregroundStyle(glance.trouble != nil ? look("bad") : look("dim"))
            if glance.listening || glance.recording || (glance.waits && !short), let since = glance.since {
                Text(since, style: .timer).monospacedDigit().foregroundStyle(look("dim")).frame(maxWidth: size * 3.4, alignment: .leading)
            }
        }.font(.system(size: size, weight: .medium)).lineLimit(1).minimumScaleFactor(0.8)
    }
}

/// Question and answer. As it is read out the text moves on; afterwards a tap turns the page.
struct Reading: View {
    let glance: Glance, look: Look, page: Int, size: Double, letters: Int, questions: Int

    var body: some View {
        let pages = Glance.pages(glance.speaks ? glance.ahead : glance.text, of: letters), at = glance.speaks ? 0 : page % pages.count
        if pages.count > 1, !glance.speaks {
            Tap(intent: PageIntent(at + 1), name: "Next page") {
                text(pages[at], at).overlay(alignment: .bottomTrailing) {
                    HStack(spacing: 4) {
                        Text(verbatim: "\(at + 1) / \(pages.count)").monospacedDigit()
                        Image(systemName: at + 1 < pages.count ? "chevron.right" : "arrow.uturn.left")
                    }.font(.system(size: 12, weight: .semibold)).foregroundStyle(look("accent"))
                }
            }
        } else {
            text(pages[at], at)
        }
    }

    private func text(_ page: String, _ at: Int) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            if !glance.question.isEmpty, at == 0 {
                Text(glance.question).font(.system(size: size * 0.82)).foregroundStyle(look("dim")).lineLimit(questions)
            }
            Text(page).font(.system(size: size, weight: .medium)).foregroundStyle(look("fg")).minimumScaleFactor(0.75).multilineTextAlignment(.leading)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
    }
}

/// The small buttons, the same everywhere: only what makes sense right now, but each always in its place.
struct Row: View {
    let glance: Glance, look: Look
    var all = true

    var body: some View {
        HStack(spacing: 0) {
            if glance.listening || glance.waits || glance.speaks {
                Tap(intent: ActIntent("stop"), name: "Stop") { Sign(name: "xmark", color: look("bad")) }
            } else {
                Tap(intent: ActIntent("new"), name: "New conversation") { Sign(name: "square.and.pencil", color: glance.fresh ? look("accent") : look("p1")) }
            }
            if glance.speaks {
                Tap(intent: ActIntent("pause"), name: "Pause") { Sign(name: glance.paused ? "play.fill" : "pause.fill", color: glance.paused ? look("warn") : look("fg")) }
            } else if glance.unsent {
                Tap(intent: ActIntent("again"), name: "Send again") { Sign(name: "arrow.clockwise", color: look("warn")) }
            } else {
                Tap(intent: ReadIntent(), name: "Read the last answer again") { Sign(name: "play.fill", color: glance.busy ? look("off") : look("p2")) }.disabled(glance.busy)
            }
            Tap(intent: ActIntent("mute"), name: "Sound") { Sign(name: glance.muted ? "speaker.slash.fill" : "speaker.wave.2.fill", color: glance.muted ? look("warn") : look("p3")) }
            if all, glance.server?.many == true {
                Tap(intent: ActIntent("server:next"), name: "Next server") { Sign(name: ["home": "house.fill", "work": "building.2.fill", "cloud": "cloud.fill"][glance.server?.place ?? ""] ?? "server.rack", color: look("p0")) }
            }
        }
    }
}

struct Quota: View {
    let quota: Glance.Quota, look: Look
    var size = 30.0

    var body: some View {
        let used = min(1, max(0, quota.used ?? 0)), full = (quota.status ?? "allowed") != "allowed" || used >= 0.9
        ZStack {
            Circle().stroke(look("ring0").opacity(0.22), lineWidth: size * 0.13)
            Circle().trim(from: 0, to: used).stroke(full ? look("bad") : look("ring0"), style: .init(lineWidth: size * 0.13, lineCap: .round)).rotationEffect(.degrees(-90))
            Text(verbatim: "\(Int((used * 100).rounded()))").font(.system(size: size * 0.36, weight: .medium)).foregroundStyle(look("fg"))
        }.frame(width: size, height: size).accessibilityLabel(Text("Quota \(Int(used * 100)) %"))
    }
}

/// The switch at the top, as in the window. "Ask" leads back from an answer; tapped once more it changes over to the kids and back.
struct Modes: View {
    let glance: Glance, look: Look

    var body: some View {
        let mine = glance.mode, asks = mine == "ask" || mine == "kids"
        HStack(spacing: 0) {
            let read = glance.text.isEmpty && glance.question.isEmpty
            one(mine == "kids" ? "Kids" : "Ask", asks, !asks ? "mode:ask" : !read ? "home" : mine == "kids" ? "mode:ask" : "mode:kids", more: asks && read)
            one("Dictate", mine == "dictation", "mode:dictation")
            one("Meeting", mine == "meeting", "mode:meeting")
        }.padding(3).background(RoundedRectangle(cornerRadius: look.square ? 0 : 18).fill(look("card")))
    }

    private func one(_ name: LocalizedStringResource, _ on: Bool, _ to: String, more: Bool = false) -> some View {
        Tap(intent: ActIntent(to), name: name) {
            HStack(spacing: 4) {
                Text(name)
                if more { Image(systemName: "chevron.up.chevron.down").font(.system(size: 9, weight: .bold)).foregroundStyle(look("dim")) }
            }.font(.system(size: 14, weight: .medium)).foregroundStyle(on ? look("fg") : look("dim")).lineLimit(1)
                .frame(maxWidth: .infinity, minHeight: 32).background(RoundedRectangle(cornerRadius: look.square ? 0 : 15).fill(on ? look("off") : .clear))
        }
    }
}

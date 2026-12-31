import SwiftUI
import WidgetKit

struct Now: TimelineEntry { let date: Date, glance: Glance, page: Int }

/// Nothing changes by itself: the app says when to look again.
struct Source: TimelineProvider {
    static let example = Glance(state: "done", question: String(localized: "When do the swifts come back?"), answer: [String(localized: "At the beginning of May, mostly in the first week. They stay until the beginning of August.")], server: .init(place: "home"))
    func placeholder(in: Context) -> Now { Now(date: .now, glance: Self.example, page: 0) }
    func getSnapshot(in context: Context, completion: @escaping (Now) -> Void) {
        completion(context.isPreview ? placeholder(in: context) : Now(date: .now, glance: .read(), page: Glance.page))
    }
    func getTimeline(in context: Context, completion: @escaping (Timeline<Now>) -> Void) {
        let glance = Glance.read()
        trace.notice("drawn \(String(describing: context.family), privacy: .public) \(glance.state, privacy: .public) part \(glance.part) paused \(glance.paused)")
        completion(Timeline(entries: [Now(date: .now, glance: glance, page: Glance.page)], policy: .never))
    }
}

struct Home: View {
    @Environment(\.widgetFamily) private var family
    let now: Now

    var body: some View {
        let look = Look.named(now.glance.design)
        Group {
            switch family {
            case .systemSmall: Small(glance: now.glance, look: look)
            case .systemLarge: Large(glance: now.glance, look: look, page: now.page)
            default: Medium(glance: now.glance, look: look, page: now.page)
            }
        }
        .fontDesign(look.mono ? .monospaced : .rounded)
        .containerBackground(look("bg"), for: .widget)
    }
}

struct Small: View {
    let glance: Glance, look: Look
    var body: some View {
        VStack(spacing: 10) {
            Ball(glance: glance, look: look, size: 84)
            Says(glance: glance, look: look, size: 13, short: true)
        }.frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

struct Medium: View {
    let glance: Glance, look: Look, page: Int
    var body: some View {
        HStack(spacing: 14) {
            VStack(spacing: 8) {
                Ball(glance: glance, look: look, size: 78)
                Says(glance: glance, look: look, size: 12, short: true)
            }.frame(width: 100)
            VStack(spacing: 0) {
                if glance.text.isEmpty, glance.question.isEmpty {
                    Modes(glance: glance, look: look)
                    Spacer(minLength: 0)
                } else {
                    Reading(glance: glance, look: look, page: page, size: 14, letters: 115, questions: 1)
                }
                Row(glance: glance, look: look)
            }
        }
    }
}

struct Large: View {
    let glance: Glance, look: Look, page: Int
    var body: some View {
        let empty = glance.text.isEmpty && glance.question.isEmpty
        VStack(spacing: 8) {
            Modes(glance: glance, look: look)
            if empty {
                Spacer(minLength: 0)
                Ball(glance: glance, look: look, size: 132)
                Says(glance: glance, look: look, size: 17).padding(.top, 6)
                Spacer(minLength: 0)
            } else {
                Reading(glance: glance, look: look, page: page, size: 17, letters: 270, questions: 2).padding(.top, 4)
                HStack(spacing: 12) {
                    Ball(glance: glance, look: look, size: 58)
                    Says(glance: glance, look: look, size: 15)
                    Spacer(minLength: 0)
                }
            }
            HStack(spacing: 6) {
                if let quota = glance.quota, quota.used != nil {
                    Tap(intent: ActIntent("quota"), name: "Quota") { Quota(quota: quota, look: look).frame(width: 50, height: 44) }
                }
                Row(glance: glance, look: look)
            }
        }
    }
}

struct HomeWidget: Widget {
    var body: some WidgetConfiguration {
        StaticConfiguration(kind: "home", provider: Source()) { Home(now: $0) }
            .configurationDisplayName("Kiste")
            .description("Talk, listen and read without opening the app.")
            .supportedFamilies([.systemLarge, .systemMedium, .systemSmall])
    }
}

import ActivityKit
import AVFAudio
import UIKit
import WidgetKit

/// Between the Kiste, which is written in Rust, and what the system shows of it: the widget and the Lock Screen.
@MainActor
final class Live {
    static let shared = Live()
    private(set) var now = Glance()
    private var activity: Activity<KisteAttributes>?
    private var inFront: Bool { UIApplication.shared.applicationState == .active }

    func watch() {
        for (name, yes) in [(UIApplication.didBecomeActiveNotification, "yes"), (UIApplication.didEnterBackgroundNotification, "no")] {
            NotificationCenter.default.addObserver(forName: name, object: nil, queue: .main) { _ in kiste_act("seen:" + yes) }
        }
        activity = Activity<KisteAttributes>.activities.first // from before, if the system has ended us meanwhile
    }

    // ------------------------------------------------------------ what the buttons do

    /// False: the system does not let us listen without being seen.
    func talk(_ mode: Mode?) async -> Bool {
        if now.listening || now.recording {
            kiste_act("talk")
            await until(1) { !$0.listening && !$0.recording }
            return true
        }
        choose(mode)
        if now.server == nil { return false } // the app shows how to connect one
        if AVAudioApplication.shared.recordPermission != .granted { return false } // only the app can ask for that
        return await listen()
    }

    func talkInFront(_ mode: Mode?) async {
        for _ in 0..<60 where !inFront { try? await Task.sleep(for: .milliseconds(50)) }
        choose(mode)
        if now.server == nil { return }
        if await AVAudioApplication.requestRecordPermission() { _ = await listen() }
    }

    func act(_ what: String) async {
        if what == "talk" { _ = await talk(nil); return }
        if what.hasPrefix("say:") || what == "read" { begin() }
        trace.notice("tap \(what, privacy: .public)")
        let before = now
        kiste_act(what)
        await until(what == "read" ? 6 : 1) { $0 != before } // the widget is drawn anew when this returns
    }

    private func choose(_ mode: Mode?) {
        if let mode, mode.rawValue != now.mode { kiste_act("mode:" + mode.rawValue) }
    }

    private func listen() async -> Bool {
        begin() // before the microphone: without it the system would end the recording
        kiste_act("talk")
        await until(4) { $0.listening || $0.recording || !$0.error.isEmpty || !$0.meeting.error.isEmpty }
        return now.listening || now.recording
    }

    private func until(_ seconds: Double, _ enough: (Glance) -> Bool) async {
        let end = Date.now + seconds
        try? await Task.sleep(for: .milliseconds(30))
        while !enough(now), Date.now < end { try? await Task.sleep(for: .milliseconds(30)) }
    }

    // ------------------------------------------------------------ what is shown

    func changed(_ news: Glance) {
        var news = news
        let same = news.state == now.state && news.recording == now.recording
        news.since = same ? now.since : .now
        guard news != now else { return }
        if news.question != now.question || news.text.isEmpty { Glance.page = 0 }
        now = news
        trace.notice("now \(news.state, privacy: .public) part \(news.part) of \(news.answer.count) paused \(news.paused)")
        news.write()
        WidgetCenter.shared.reloadAllTimelines()
        Headset.shows(news)
        show()
    }

    private func begin() {
        guard activity == nil || activity?.activityState != .active, ActivityAuthorizationInfo().areActivitiesEnabled else { return }
        for old in Activity<KisteAttributes>.activities { Task { await old.end(nil, dismissalPolicy: .immediate) } }
        activity = try? Activity.request(attributes: KisteAttributes(), content: .init(state: .init(now), staleDate: nil))
    }

    private func show() {
        if now.busy, activity == nil, inFront { begin() } // for whoever leaves the app in the middle of an answer
        guard let activity else { return }
        let content = ActivityContent(state: KisteAttributes.ContentState(now), staleDate: nil)
        if now.busy {
            Task { await activity.update(content) }
        } else if now.state != "ready" || now.trouble != nil {
            self.activity = nil
            let seen = inFront // then it has been read already
            Task { await activity.end(content, dismissalPolicy: seen ? .immediate : .after(.now + 15 * 60)) }
        } else {
            // Ready again without an answer: thrown away. But not in the moment before the microphone is open
            Task {
                try? await Task.sleep(for: .seconds(4))
                guard !now.busy, now.state == "ready", let left = self.activity else { return }
                self.activity = nil
                await left.end(nil, dismissalPolicy: .immediate)
            }
        }
    }
}

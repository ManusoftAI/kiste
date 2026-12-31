import ActivityKit
import Foundation

/// What is on the Lock Screen while the Kiste listens, thinks and speaks.
struct KisteAttributes: ActivityAttributes {
    struct ContentState: Codable, Hashable {
        var state = "ready", mode = "ask", design = "", question = "", text = "", trouble = false, says = ""
        var paused = false, listening = false, recording = false, busy = false
        var since = Date.now
    }
}

extension KisteAttributes.ContentState {
    init(_ g: Glance) {
        self.init(state: g.state, mode: g.recording ? "meeting" : g.dictation ? "dictation" : g.mode, design: g.design, question: String(g.question.prefix(160)),
                  text: String(g.ahead.prefix(700)), trouble: g.trouble != nil, says: String(localized: g.says), paused: g.paused, listening: g.listening,
                  recording: g.recording, busy: g.busy, since: g.since ?? .now) // the system takes 4 KB at most
    }
}

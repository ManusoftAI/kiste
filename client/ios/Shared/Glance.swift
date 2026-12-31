import Foundation
import OSLog

/// xcrun simctl spawn booted log stream --predicate 'subsystem == "kiste"'
let trace = Logger(subsystem: "kiste", category: "widget")

/// What the widget shows. The app writes it down whenever something changes, see `write` in client/desktop/src/phone.rs.
struct Glance: Codable, Equatable {
    struct Server: Codable, Equatable { var name = "", place = "", many = false }
    struct Quota: Codable, Equatable { var label: String?, used: Double?, status: String? }
    struct Meeting: Codable, Equatable { var phase = "idle", error = "", waiting = 0 }

    var state = "ready", dictation = false, question = "", answer: [String] = [], part = 0
    var error = "", detail = "", paused = false, muted = false, fresh = false, unsent = false
    var mode = "ask", design = "", server: Server?, quota: Quota?, meeting = Meeting()
    /// When this state began; the app adds it.
    var since: Date?

    var listening: Bool { state == "listening" }
    var recording: Bool { meeting.phase == "recording" }
    var waits: Bool { ["sending", "thinking", "writing"].contains(state) }
    var speaks: Bool { state == "speaking" }
    var busy: Bool { listening || waits || speaks || recording }
    /// All of the answer that is there.
    var text: String { answer.joined(separator: " ") }
    /// From where it is being read out.
    var ahead: String { answer.dropFirst(speaks ? min(part, max(answer.count - 1, 0)) : 0).joined(separator: " ") }

    // The app and its widget are two programs, this is what both can see
    static let group = Bundle.main.object(forInfoDictionaryKey: "KisteGroup") as? String ?? ""
    static let shared = UserDefaults(suiteName: group)

    static func read() -> Glance {
        shared?.data(forKey: "glance").flatMap { try? JSONDecoder().decode(Glance.self, from: $0) } ?? Glance()
    }

    func write() {
        Self.shared?.set(try? JSONEncoder().encode(self), forKey: "glance")
    }

    /// Which piece of a long answer the widget shows: nothing in it can be scrolled.
    static var page: Int {
        get { shared?.integer(forKey: "page") ?? 0 }
        set { shared?.set(newValue, forKey: "page") }
    }

    /// Cuts at the end of a sentence, or at least of a word.
    static func pages(_ text: String, of size: Int) -> [String] {
        var rest = Substring(text), all: [String] = []
        while rest.count > size {
            let head = rest.prefix(size)
            let late = head.index(head.startIndex, offsetBy: size / 2)
            let sentence = head[late...].lastIndex { ".!?:".contains($0) }.map { head.index(after: $0) }
            let cut = sentence ?? head.lastIndex(of: " ") ?? head.endIndex
            all.append(rest[..<cut].trimmingCharacters(in: .whitespacesAndNewlines))
            rest = rest[cut...].drop { $0.isWhitespace }
        }
        if !rest.isEmpty || all.isEmpty { all.append(String(rest)) }
        return all
    }
}

/// The sentences for the names of errors, in short: texts.js has the long ones.
extension Glance {
    var trouble: LocalizedStringResource? {
        switch meeting.phase == "idle" && !meeting.error.isEmpty && mode == "meeting" ? meeting.error : error {
        case "": nil
        case "microphone": "No microphone"
        case "silent": "Heard nothing"
        case "speaker": "No sound"
        case "unreachable": "Server not reachable"
        case "setup": "No server yet"
        case "token": "Connection no longer valid"
        case "disk": "No space left"
        default: "That did not work"
        }
    }

    /// What it does right now, or what a tap would do.
    var says: LocalizedStringResource {
        if let trouble { return trouble }
        if recording { return "Meeting is being recorded" }
        switch state {
        case "listening": return "Tap to send"
        case "sending": return "Sending"
        case "thinking": return "Thinking"
        case "writing": return "Writing it down"
        case "speaking": return paused ? "Paused" : "Speaking"
        default: break
        }
        if fresh { return "New conversation" }
        switch mode {
        case "dictation": return state == "done" ? "Copied" : "Dictate"
        case "meeting": return "Record a meeting"
        case "kids": return "Kids"
        default: return "Ask"
        }
    }

    var place: LocalizedStringResource {
        switch server?.place {
        case "home": "At home"
        case "work": "At work"
        case "cloud": "Internet"
        default: "Elsewhere"
        }
    }
}

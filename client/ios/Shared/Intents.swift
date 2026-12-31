import AppIntents
import WidgetKit

// What the buttons do. Those of the first two kinds run in the app, which the system starts without showing it; the widget only
// has to know that they exist.

enum Mode: String, AppEnum {
    case ask, dictation, meeting, kids
    static let typeDisplayRepresentation: TypeDisplayRepresentation = "Mode"
    static let caseDisplayRepresentations: [Mode: DisplayRepresentation] = [.ask: "Ask", .dictation: "Dictate", .meeting: "Meeting", .kids: "Kids"]
}

/// Tap to talk, tap again to send. If the system does not allow the microphone in the background, the app comes to the front and listens there.
struct TalkIntent: AudioRecordingIntent, LiveActivityIntent {
    static let title: LocalizedStringResource = "Talk to the Kiste"
    static let description = IntentDescription("Listens at once. The second time it sends what you have said.")
    static let supportedModes: IntentModes = [.background, .foreground(.dynamic)]
    static let authenticationPolicy: IntentAuthenticationPolicy = .alwaysAllowed
    /// None: whatever is chosen in the widget.
    @Parameter(title: "Mode") var mode: Mode?

    init() {}
    init(_ mode: Mode?) { self.mode = mode }

    func perform() async throws -> some IntentResult {
        #if KISTE_APP
        if await !Live.shared.talk(mode) {
            try await continueInForeground(alwaysConfirm: false)
            await Live.shared.talkInFront(mode)
        }
        #endif
        return .result()
    }
}

/// Everything else the app does in the background, by the names in `kiste_act`. Not a LiveActivityIntent: the system then waits three seconds for a
/// new activity, and does not draw the widget before.
struct ActIntent: AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Kiste"
    static let isDiscoverable = false
    static let authenticationPolicy: IntentAuthenticationPolicy = .alwaysAllowed
    @Parameter(title: "Action") var what: String

    init() { what = "" }
    init(_ what: String) { self.what = what }

    func perform() async throws -> some IntentResult {
        #if KISTE_APP
        await Live.shared.act(what)
        #endif
        return .result()
    }
}

/// The last answer once more.
struct ReadIntent: LiveActivityIntent, AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Read the last answer again"
    static let authenticationPolicy: IntentAuthenticationPolicy = .alwaysAllowed

    func perform() async throws -> some IntentResult {
        #if KISTE_APP
        await Live.shared.act("read")
        #endif
        return .result()
    }
}

/// For Siri and shortcuts: a question as text.
struct AskIntent: LiveActivityIntent, AudioPlaybackIntent {
    static let title: LocalizedStringResource = "Ask the Kiste a question"
    @Parameter(title: "Question", requestValueDialog: "What do you want to know?") var question: String

    func perform() async throws -> some IntentResult {
        #if KISTE_APP
        await Live.shared.act("say:" + question)
        #endif
        return .result()
    }
}

/// Turns the pages of a long answer. The widget can do that alone.
struct PageIntent: AppIntent {
    static let title: LocalizedStringResource = "Next page"
    static let isDiscoverable = false
    @Parameter(title: "Page") var page: Int

    init() { page = 0 }
    init(_ page: Int) { self.page = page }

    func perform() async throws -> some IntentResult {
        Glance.page = page
        return .result()
    }
}

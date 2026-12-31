import AppIntents

/// Also what a tap on the back of the phone can start: Settings, Accessibility, Touch, Back Tap.
struct KisteShortcuts: AppShortcutsProvider {
    static var appShortcuts: [AppShortcut] {
        AppShortcut(intent: TalkIntent(), phrases: ["Talk to \(.applicationName)", "Start \(.applicationName)"], shortTitle: "Talk", systemImageName: "mic.fill")
        AppShortcut(intent: AskIntent(), phrases: ["Ask \(.applicationName)"], shortTitle: "Ask", systemImageName: "text.bubble.fill")
    }
}

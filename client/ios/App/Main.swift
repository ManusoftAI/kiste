import Foundation

@main
@MainActor
enum Main {
    static func main() {
        let support = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        let folder = support.appendingPathComponent("io.github.manusoftai.kiste") // as Tauri names it, whatever the app is signed as
        try? FileManager.default.createDirectory(at: folder, withIntermediateDirectories: true)
        kiste_begin(folder.path) { json in
            guard let json, let news = try? JSONDecoder().decode(Glance.self, from: Data(String(cString: json).utf8)) else { return }
            DispatchQueue.main.async { Live.shared.changed(news) }
        }
        Live.shared.watch()
        Headset.watch()
        kiste_run() // with a window, if the system wants to show one
    }
}

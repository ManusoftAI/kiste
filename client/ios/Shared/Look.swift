import SwiftUI

/// The designs of the window, from the same file: client/desktop/ui/designs.js.
struct Look {
    var colors: [String: Color] = [:], looks: [String: [Color]] = [:], square = false, mono = false, border = 0.0, dark = true

    func callAsFunction(_ name: String) -> Color { colors[name] ?? .orange }

    /// As `stops` in design.js.
    func glow(_ mode: String) -> LinearGradient {
        let c = looks[mode] ?? looks["ask"] ?? [.orange, .pink]
        return LinearGradient(stops: zip(c, [0.05, 0.35, 0.65, 0.95]).map { .init(color: $0, location: $1) }, startPoint: .topLeading, endPoint: .bottomTrailing)
    }

    static func named(_ id: String) -> Look { all[id] ?? all[""] ?? Look() }

    private static let all: [String: Look] = {
        guard let file = Bundle.main.url(forResource: "designs", withExtension: "js"), let text = try? String(contentsOf: file, encoding: .utf8),
              let from = text.firstIndex(of: "["), let to = text.lastIndex(of: "]"),
              let list = try? JSONSerialization.jsonObject(with: Data(text[from...to].utf8), options: .json5Allowed) as? [[String: Any]] else { return [:] }
        var all: [String: Look] = [:]
        for one in list {
            guard let id = one["id"] as? String, let colors = one["colors"] as? [String: String], let looks = one["looks"] as? [String: [String]] else { continue }
            let shape = one["shape"] as? [String] ?? []
            let look = Look(colors: colors.mapValues(color), looks: looks.mapValues { $0.map(color) }, square: shape.contains("square"), mono: shape.contains("mono"),
                            border: one["border"] as? Double ?? 0, dark: bright(colors["bg"] ?? "") < 0.5)
            all[id] = look
            if all[""] == nil { all[""] = look } // what the window starts with
        }
        return all
    }()

    private static func parts(_ hex: String) -> [Double]? {
        guard hex.hasPrefix("#"), let n = Int(hex.dropFirst(), radix: 16) else { return nil }
        return [n >> 16, n >> 8, n].map { Double($0 & 255) / 255 }
    }

    private static func color(_ hex: String) -> Color {
        parts(hex).map { Color(.sRGB, red: $0[0], green: $0[1], blue: $0[2]) } ?? .clear
    }

    private static func bright(_ hex: String) -> Double {
        parts(hex).map { $0.reduce(0, +) / 3 } ?? 0
    }
}

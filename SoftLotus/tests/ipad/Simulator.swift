// Compiled only into the iPad simulator host. Exercise the installed extension
// without permission to record or a physical audio device.
import AVFoundation
import CoreAudioKit
import UIKit

@MainActor
enum AUv3Simulator {
    private static let results = FileManager.default.urls(for: .documentDirectory, in: .userDomainMask)[0]

    static func progress(_ message: String) {
        try? message.write(to: results.appendingPathComponent("progress.txt"), atomically: true, encoding: .utf8)
    }

    static func reportFailure(_ error: Error) {
        try? String(describing: error as NSError).write(to: results.appendingPathComponent("failure.txt"),
                                                        atomically: true, encoding: .utf8)
    }

    static func checkEditor(_ controller: UIViewController) async throws {
        progress("Attach AUv3 editor")
        try await AUv3Checks.waitFor("AU editor did not appear") {
            guard let view = controller.viewIfLoaded else { return false }
            return view.window != nil && !view.bounds.isEmpty
        }
        // Only the extension installs these files. Reading them here verifies
        // both ends of the App Group on a freshly created simulator.
        progress("Shared App Group")
        let files = FileManager.default
        guard let id = Bundle.main.bundleIdentifier,
              let group = files.containerURL(forSecurityApplicationGroupIdentifier: "group." + id) else {
            throw CocoaError(.fileNoSuchFile)
        }
        let factory = group.appendingPathComponent("Library/Application Support/Soft Lotus/Presets/Factory")
        let names = try files.contentsOfDirectory(atPath: factory.path)
        try AUv3Checks.require(names.filter { $0.hasSuffix(".xml") }.count == 6, "Missing shared factory bank")
        try "Standalone editor attached and six shared XML presets found".write(
            to: results.appendingPathComponent("editor.ready"), atomically: true, encoding: .utf8)
    }

    static func render(_ node: AVAudioUnit) async throws {
        let summary = try await AUv3Checks.render(node, progress: progress)
        try summary.write(to: results.appendingPathComponent("audio.ready"), atomically: true, encoding: .utf8)
    }
}

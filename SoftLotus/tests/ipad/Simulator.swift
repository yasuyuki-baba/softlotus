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

    private static func waitFor(_ description: String, _ ready: () -> Bool) async throws {
        for _ in 0..<100 {
            if ready() { return }
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        try require(ready(), description)
    }

    static func checkEditor(_ controller: UIViewController) async throws {
        progress("Attach AUv3 editor")
        try await waitFor("AU editor did not appear") {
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
        try require(names.filter { $0.hasSuffix(".xml") }.count == 6, "Missing shared factory bank")
        try "Standalone editor attached and six shared XML presets found".write(
            to: results.appendingPathComponent("editor.ready"), atomically: true, encoding: .utf8)
    }

    private static func require(_ value: Bool, _ reason: String) throws {
        if !value {
            throw NSError(domain: "SoftLotus.Simulator", code: 1,
                          userInfo: [NSLocalizedDescriptionKey: reason])
        }
    }

    static func render(_ node: AVAudioUnit) async throws {
        progress("Inspect factory presets and parameter tree")
        let au = node.auAudioUnit
        let names = ["Soft Lotus", "Lotus Choir", "Endless Bloom", "Prism Drift", "Velvet Haze", "Crystal Rain"]
        guard let presets = au.factoryPresets, let tree = au.parameterTree,
              let decay = tree.parameter(withAddress: 0) else { throw CocoaError(.coderInvalidValue) }
        try require(presets.map(\.name) == names, "Unexpected factory bank")
        try require(tree.allParameters.map(\.address).sorted() == (0..<43).map { AUParameterAddress($0) },
                    "Unexpected AU addresses")
        progress("Set preset and edit decay")
        au.currentPreset = presets[1]
        try await waitFor("Preset selection") { au.currentPreset?.number == 1 }
        decay.value = 7.25
        try await waitFor("Parameter edit") { abs(decay.value - 7.25) < 0.001 }
        progress("Save fullState")
        guard let state = au.fullState, let data = state["data"] as? Data else {
            throw CocoaError(.coderInvalidValue)
        }
        try require(String(decoding: data, as: UTF8.self).contains("<SoftLotusSession"), "Missing XML")
        au.currentPreset = presets[0]
        try await waitFor("Change away from saved sound") {
            au.currentPreset?.number == 0 && abs(decay.value - 7.25) > 0.001
        }
        progress("Restore fullState")
        au.fullState = state
        try await waitFor("Session recall") {
            au.currentPreset?.number == 1 && abs(decay.value - 7.25) < 0.001
        }
        au.currentPreset = presets[0]
        try await waitFor("Restore factory sound") { au.currentPreset?.number == 0 }
        progress("Inspect buses, latency and tail")
        try require(au.inputBusses.count == 1 && au.outputBusses.count == 1, "Unexpected bus count")
        try require(au.latency == 0 && au.tailTime > 0, "Incorrect latency or tail")
        var summary = ["Six presets, 43 parameters and session recall verified"]
        for (inputs, outputs) in [(2, 2), (1, 2), (1, 1)] {
            let layout = "\(inputs)-\(outputs)"
            progress("Connect " + layout)
            let peaks = try checkAudio(node, inputs: inputs, outputs: outputs)
            summary.append("\(layout) wet peaks \(peaks)")
        }
        try summary.joined(separator: ", ").write(to: results.appendingPathComponent("audio.ready"), atomically: true, encoding: .utf8)
    }

    private static func checkAudio(_ node: AVAudioUnit, inputs: Int, outputs: Int) throws -> [Float] {
        let engine = AVAudioEngine()
        let player = AVAudioPlayerNode()
        let input = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: AVAudioChannelCount(inputs))!
        let output = AVAudioFormat(standardFormatWithSampleRate: 48000, channels: AVAudioChannelCount(outputs))!
        engine.attach(player)
        engine.attach(node)
        engine.connect(player, to: node, format: input)
        engine.connect(node, to: engine.mainMixerNode, format: output)
        let frames: AVAudioFrameCount = 256
        try engine.enableManualRenderingMode(.offline, format: output, maximumFrameCount: frames)
        defer {
            engine.stop()
            engine.detach(node)
        }
        let samples = AVAudioPCMBuffer(pcmFormat: input, frameCapacity: 48000)!
        samples.frameLength = samples.frameCapacity
        for channel in 0..<inputs {
            let data = samples.floatChannelData![channel]
            data.update(repeating: 0, count: Int(samples.frameLength))
            data[64] = 0.5
        }
        let buffer = AVAudioPCMBuffer(pcmFormat: output, frameCapacity: frames)!
        player.scheduleBuffer(samples)
        progress("Start \(inputs)-\(outputs) engine")
        try engine.start()
        progress("Offline render \(inputs)-\(outputs)")
        player.play()
        var peaks = Array(repeating: Float(0), count: outputs)
        for block in 0..<180 {
            var status = try engine.renderOffline(frames, to: buffer)
            for _ in 0..<10 where status == .cannotDoInCurrentContext {
                status = try engine.renderOffline(frames, to: buffer)
            }
            try require(status == .success && buffer.frameLength == frames, "Offline render failed")
            for channel in 0..<outputs {
                let data = buffer.floatChannelData![channel]
                for index in 0..<Int(frames) {
                    try require(data[index].isFinite, "Non-finite output")
                    if block >= 20 { peaks[channel] = max(peaks[channel], abs(data[index])) }
                }
            }
        }
        try require(peaks.allSatisfy { $0 > 0.000001 }, "Missing wet tail on \(inputs)-\(outputs)")
        return peaks
    }
}

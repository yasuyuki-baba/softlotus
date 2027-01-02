// Exercise the installed AUv3 through its host API on both Apple platforms.
// The offline graph never opens a microphone or depends on physical I/O.
import AVFoundation
import CoreAudioKit

@MainActor
enum AUv3Checks {
    static func waitFor(_ description: String, _ ready: () -> Bool) async throws {
        for _ in 0..<100 {
            if ready() { return }
            try await Task.sleep(nanoseconds: 50_000_000)
        }
        try require(ready(), description)
    }

    static func require(_ value: Bool, _ reason: String) throws {
        if !value {
            throw NSError(domain: "SoftLotus.AUv3Checks", code: 1,
                          userInfo: [NSLocalizedDescriptionKey: reason])
        }
    }

    static func render(_ node: AVAudioUnit, progress: (String) -> Void) async throws -> String {
        progress("Inspect factory presets and parameter tree")
        let au = node.auAudioUnit
        let id = au.componentDescription
        try require(id.componentType == kAudioUnitType_Effect && id.componentSubType == 0x536C7473 &&
                    id.componentManufacturer == 0x42414241, "Expected aufx Slts BABA")
        let names = ["Soft Lotus", "Lotus Choir", "Endless Bloom", "Prism Drift", "Velvet Haze", "Crystal Rain"]
        guard let presets = au.factoryPresets, let tree = au.parameterTree,
              let decay = tree.parameter(withAddress: 0) else { throw CocoaError(.coderInvalidValue) }
        try require(presets.map(\.name) == names && presets.map(\.number) == Array(0..<names.count),
                    "Unexpected factory bank")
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
            let peaks = try checkAudio(node, inputs: inputs, outputs: outputs, progress: progress)
            summary.append("\(layout) wet peaks \(peaks)")
        }
        for (inputs, outputs) in [(2, 2), (1, 2), (1, 1)] {
            _ = try checkAudio(node, inputs: inputs, outputs: outputs, bypass: true) {
                progress("Bypass - " + $0)
            }
        }
        au.shouldBypassEffect = false
        summary.append("Dry bypass verified in all three layouts")
        return summary.joined(separator: ", ")
    }

    static func checkAudio(_ node: AVAudioUnit, inputs: Int, outputs: Int, bypass: Bool = false,
                           progress: (String) -> Void) throws -> [Float] {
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
            data[64] = bypass && channel == 1 ? 0.25 : 0.5
        }
        let buffer = AVAudioPCMBuffer(pcmFormat: output, frameCapacity: frames)!
        player.scheduleBuffer(samples)
        progress("Start \(inputs)-\(outputs) engine")
        node.auAudioUnit.shouldBypassEffect = bypass
        try engine.start()
        progress("Offline render \(inputs)-\(outputs)")
        player.play()
        var peaks = Array(repeating: Float(0), count: outputs)
        for block in 0..<(bypass ? 2 : 180) {
            var status = try engine.renderOffline(frames, to: buffer)
            for _ in 0..<10 where status == .cannotDoInCurrentContext {
                status = try engine.renderOffline(frames, to: buffer)
            }
            try require(status == .success && buffer.frameLength == frames, "Offline render failed")
            for channel in 0..<outputs {
                let data = buffer.floatChannelData![channel]
                for index in 0..<Int(frames) {
                    try require(data[index].isFinite, "Non-finite output")
                    if bypass {
                        let dry = samples.floatChannelData![min(channel, inputs - 1)][block * Int(frames) + index]
                        try require(abs(data[index] - dry) < 0.00001, "Bypass modified dry input on \(inputs)-\(outputs)")
                    } else if block >= 20 {
                        peaks[channel] = max(peaks[channel], abs(data[index]))
                    }
                }
            }
        }
        if !bypass {
            try require(peaks.allSatisfy { $0 > 0.000001 }, "Missing wet tail on \(inputs)-\(outputs)")
        }
        return peaks
    }
}

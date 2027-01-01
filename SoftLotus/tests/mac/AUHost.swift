// Load the registered app extension as an AU host would, with no audio hardware.
import AVFoundation
import CoreAudioKit
import Foundation

@main
@MainActor
struct AUHost {
    static func main() async {
        var step = "Discover aufx Slts BABA"
        do {
            let flags = UInt32(kAudioComponentFlag_IsV3AudioUnit)
            var description = AudioComponentDescription(
                componentType: kAudioUnitType_Effect, componentSubType: 0x536C7473,
                componentManufacturer: 0x42414241, componentFlags: flags, componentFlagsMask: flags)
            // PlugInKit can see the extension before the audio registrar does.
            try await AUv3Checks.waitFor(step) { AudioComponentFindNext(nil, &description) != nil }
            step = "Load AUv3 out of process"
            let node = try await AVAudioUnit.instantiate(with: description, options: [.loadOutOfProcess])
            let summary = try await AUv3Checks.render(node) { step = $0 }
            print("::notice::\(summary)")
            step = "Parameter text and tail updates"
            try await checkParameters(node.auAudioUnit)
            step = "A/B session and invalid state"
            try await checkComparison(node.auAudioUnit)
            for (inputs, outputs) in [(2, 2), (1, 2), (1, 1)] {
                _ = try AUv3Checks.checkAudio(node, inputs: inputs, outputs: outputs, bypass: true) {
                    step = "Bypass - " + $0
                }
            }
            print("Verified parameter text, tail changes, A/B recall, malformed state rejection and dry bypass")
        } catch {
            print("::error::AUv3 \(step) failed - \(error as NSError)")
            exit(1)
        }
    }

    private static func checkParameters(_ unit: AUAudioUnit) async throws {
        guard let tree = unit.parameterTree, let decay = tree.parameter(withAddress: 0),
              let mix = tree.parameter(withAddress: 28), let note = tree.parameter(withAddress: 41) else {
            throw CocoaError(.coderInvalidValue)
        }
        try AUv3Checks.require(tree.parameter(withAddress: 43) == nil, "Unexpected parameter at 43")
        note.value = 10
        try await AUv3Checks.waitFor("Delay note not applied") { note.value == 10 }
        var quarter: AUValue = 6
        try AUv3Checks.require(note.string(from: nil) == "1/8D" && note.string(from: &quarter) == "1/4"
                              && note.value == 10, "Incorrect delay note text")
        for value in ["5.6 s", "5,6 s"] {
            try AUv3Checks.require(abs(decay.value(from: value) - 5.6) < 0.001, "Incorrect Decay for \(value)")
        }
        mix.value = 0
        try await AUv3Checks.waitFor("Dry tail") { unit.tailTime == 0 }
        mix.value = 100
        try await AUv3Checks.waitFor("Wet tail") { unit.tailTime > 0 }
    }

    private static func checkComparison(_ unit: AUAudioUnit) async throws {
        guard let presets = unit.factoryPresets, let decay = unit.parameterTree?.parameter(withAddress: 0) else {
            throw CocoaError(.coderInvalidValue)
        }
        // Build a pair of embedded user references without writing preset files.
        // Both compete with the host's factory slot and must survive round trips.
        func side(_ label: String, slot: Int, name: String) async throws -> String {
            unit.currentPreset = presets[slot]
            try await AUv3Checks.waitFor("Select slot \(slot)") { unit.currentPreset?.number == slot }
            guard let data = unit.fullState?["data"] as? Data else { throw CocoaError(.coderInvalidValue) }
            let xml = String(decoding: data, as: UTF8.self)
            guard let start = xml.range(of: "<Current version=\"1\">"), let end = xml.range(of: "</Current>"),
                  start.upperBound < end.lowerBound else { throw CocoaError(.coderInvalidValue) }
            let values = xml[start.upperBound..<end.lowerBound]
            return """
              <\(label) slot="\(slot)">
                <Current version="1">\(values)</Current>
                <Reference version="1" name="\(name)">\(values)</Reference>
              </\(label)>
            """
        }
        let a = try await side("A", slot: 0, name: "Intro")
        let b = try await side("B", slot: 2, name: "Bridge")
        guard var saved = unit.fullState else { throw CocoaError(.coderInvalidValue) }
        saved["name"] = "Bridge"
        saved["data"] = Data("<SoftLotusSession version=\"1\" active=\"B\">\(a)\(b)</SoftLotusSession>".utf8)
        unit.fullState = saved
        try await AUv3Checks.waitFor("User reference") {
            unit.currentPreset?.number == -1 && unit.currentPreset?.name == "Bridge"
        }
        decay.value = 6.5
        try await AUv3Checks.waitFor("Edited decay") { decay.value == 6.5 }
        guard let edited = unit.fullState, let data = edited["data"] as? Data else {
            throw CocoaError(.coderInvalidValue)
        }
        let xml = String(decoding: data, as: UTF8.self)
        for expected in ["active=\"B\"", "<B slot=\"2\">", "name=\"Intro\"", "name=\"Bridge\""] {
            try AUv3Checks.require(xml.contains(expected), "Missing \(expected) in saved session")
        }
        unit.currentPreset = presets[0]
        try await AUv3Checks.waitFor("Leave user preset") { unit.currentPreset?.number == 0 }
        var truncated = edited
        truncated["data"] = Data(data.prefix(data.count / 2))
        unit.fullState = truncated
        try AUv3Checks.require(unit.currentPreset?.number == 0 && decay.value != 6.5,
                              "Truncated session changed the current sound")
        unit.fullState = edited
        try await AUv3Checks.waitFor("Edited A/B recall") {
            unit.currentPreset?.name == "Bridge" && decay.value == 6.5 && (unit.fullState?["data"] as? Data) == data
        }
    }
}

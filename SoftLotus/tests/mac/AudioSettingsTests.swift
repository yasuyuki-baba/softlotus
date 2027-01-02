import Foundation

@main
struct AudioSettingsTests {
    static func main() throws {
        let headset = MacAudioDevice(id: 1, uid: "headset", name: "Headset", inputs: 1, outputs: 2,
                                    safeOutput: true, source: nil, rate: 48000, frames: 128, rates: [], buffers: nil)
        let capture = MacAudioDevice(id: 2, uid: "capture", name: "Input", inputs: 4, outputs: 0,
                                    safeOutput: false, source: nil, rate: 44100, frames: 128,
                                    rates: [44100...48000], buffers: 128...512)
        let playback = MacAudioDevice(id: 3, uid: "playback", name: "Output", inputs: 0, outputs: 6,
                                     safeOutput: true, source: nil, rate: 96000, frames: 64,
                                     rates: [48000...96000], buffers: 64...256)
        let speakers = MacAudioDevice(id: 4, uid: "speakers", name: "Speakers", inputs: 0, outputs: 2,
                                     safeOutput: false, source: nil, rate: 48000, frames: 128, rates: [], buffers: nil)
        let devices = MacAudioDevices(devices: [capture, playback, speakers, headset],
                                      defaultInput: headset.id, defaultOutput: headset.id)
        func route(_ settings: MacAudioSettings) throws -> MacAudioRoute {
            try MacAudioRoute(settings, devices: devices)
        }

        let automatic = try route(MacAudioSettings())
        precondition(automatic.input == headset && automatic.output == headset && automatic.problem == nil)
        precondition(automatic.inputMap == nil && automatic.outputMap == nil)
        var changed = devices
        changed.defaultInput = capture.id
        let redirected = try MacAudioRoute(MacAudioSettings(), devices: changed)
        precondition(redirected.input == capture && redirected.output == headset)
        let inputOnly = try route(MacAudioSettings(inputUID: capture.uid))
        let outputOnly = try route(MacAudioSettings(outputUID: playback.uid))
        precondition(inputOnly.input == capture && inputOnly.output == headset)
        precondition(outputOnly.input == headset && outputOnly.output == playback)
        let unsafe = try route(MacAudioSettings(outputUID: speakers.uid))
        precondition(unsafe.output == speakers && unsafe.problem != nil)

        let pinned = MacAudioSettings(inputUID: headset.uid, outputUID: headset.uid)
        changed.defaultOutput = speakers.id
        let stillPinned = try MacAudioRoute(pinned, devices: changed)
        precondition(stillPinned.input == headset && stillPinned.output == headset)

        func aggregate(_ members: [String]) -> MacAudioRoute? {
            var combined = playback
            combined.memberUIDs = members
            var setup = devices
            setup.devices = [capture, headset, speakers, combined]
            return try? MacAudioRoute(MacAudioSettings(outputUID: combined.uid), devices: setup)
        }
        let safePair = aggregate([capture.uid, headset.uid])
        precondition(safePair?.outputMembers == [headset] && safePair?.problem == nil)
        precondition(aggregate([headset.uid, speakers.uid])?.problem != nil)
        precondition(aggregate(["missing", headset.uid]) == nil)
        precondition(aggregate([]) == nil)

        var settings = MacAudioSettings(inputUID: capture.uid, outputUID: playback.uid, inputChannel: 4)
        for unplugged in [capture, playback] {
            var remaining = devices
            remaining.devices.removeAll { $0.id == unplugged.id }
            let missing = try? MacAudioRoute(settings, devices: remaining)
            precondition(missing == nil, "Disconnected device fell back to the headset")
        }
        let mono = try route(settings)
        precondition(mono.problem == nil && mono.inputWidth == 1 && mono.inputMap == [3, 3, -1, -1])
        precondition(mono.sampleRates == [48000] && mono.bufferSizes == [128, 256])
        let hardwareMS = 1000 * (128.0 / 44100 + 64.0 / 96000)
        precondition(abs((mono.bufferLatencyMS ?? 0) - hardwareMS) < 1e-6)

        settings.stereo = true
        settings.inputChannel = 3
        settings.outputChannel = 5
        settings.sampleRate = 48000
        settings.bufferFrames = 256
        let stereo = try route(settings)
        precondition(stereo.problem == nil && stereo.inputWidth == 2)
        precondition(stereo.inputMap == [2, 3, -1, -1] && stereo.outputMap == [-1, -1, -1, -1, 0, 1])
        precondition(abs((stereo.bufferLatencyMS ?? 0) - 512000.0 / 48000) < 1e-6)

        func reject(_ field: WritableKeyPath<MacAudioSettings, Int>, _ value: Int) throws {
            var invalid = settings
            invalid[keyPath: field] = value
            let result = try route(invalid)
            precondition(result.problem != nil, "Accepted invalid audio setting")
        }
        try reject(\.inputChannel, -1)
        try reject(\.inputChannel, 4)
        try reject(\.outputChannel, 0)
        try reject(\.outputChannel, 6)
        try reject(\.sampleRate, 96000)
        try reject(\.bufferFrames, 512)
        try reject(\.bufferFrames, -1)

        let suite = "SoftLotus.AudioSettingsTests.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        precondition(MacAudioSettings.load(from: defaults) == MacAudioSettings())
        settings.save(to: defaults)
        precondition(MacAudioSettings.load(from: defaults) == settings)
    }
}

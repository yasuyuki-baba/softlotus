import Foundation

// These preferences belong to the standalone player, outside AU and preset state.
// Core Audio object IDs can change between launches. Only persist device UIDs.
struct MacAudioSettings: Codable, Equatable {
    var inputUID = ""
    var outputUID = ""
    var stereo = false
    // Channels are one-based. Zero keeps the original automatic input mix.
    var inputChannel = 0
    var outputChannel = 1
    var sampleRate = 0
    var bufferFrames = 0

    private static let key = "SoftLotus.AudioSettings"

    static func load(from defaults: UserDefaults = .standard) -> Self {
        guard let data = defaults.data(forKey: key),
              let settings = try? PropertyListDecoder().decode(Self.self, from: data) else { return Self() }
        return settings
    }

    func save(to defaults: UserDefaults = .standard) {
        defaults.set(try? PropertyListEncoder().encode(self), forKey: Self.key)
    }
}

struct MacAudioDevice: Equatable, Identifiable {
    let id: UInt32
    let uid: String
    let name: String
    let inputs: Int
    let outputs: Int
    let safeOutput: Bool
    let source: UInt32?
    let rate: Double
    let frames: Int
    let rates: [ClosedRange<Double>]
    let buffers: ClosedRange<Int>?
    // nil for a single device, an empty list for an unresolved aggregate.
    var memberUIDs: [String]? = nil

    func supports(rate requested: Int) -> Bool {
        rate == Double(requested) || rates.contains { $0.contains(Double(requested)) }
    }

    func supports(frames requested: Int) -> Bool {
        frames == requested || buffers?.contains(requested) == true
    }
}

struct MacAudioDevices {
    var devices: [MacAudioDevice] = []
    var defaultInput: UInt32?
    var defaultOutput: UInt32?

    func input(_ uid: String) -> MacAudioDevice? {
        devices.first { $0.inputs > 0 && (uid.isEmpty ? $0.id == defaultInput : $0.uid == uid) }
    }

    func output(_ uid: String) -> MacAudioDevice? {
        devices.first { $0.outputs > 0 && (uid.isEmpty ? $0.id == defaultOutput : $0.uid == uid) }
    }
}

struct MacAudioError: LocalizedError {
    let message: String
    var errorDescription: String? { message }
}

// Shared by the settings panel and the final, live check before monitoring.
struct MacAudioRoute {
    let input: MacAudioDevice
    let output: MacAudioDevice
    let outputMembers: [MacAudioDevice]
    let settings: MacAudioSettings

    init(_ settings: MacAudioSettings, devices: MacAudioDevices) throws {
        guard let input = devices.input(settings.inputUID) else {
            throw MacAudioError(message: "Input unavailable. Reconnect it or choose another input in Audio Settings.")
        }
        guard let output = devices.output(settings.outputUID) else {
            throw MacAudioError(message: "Output unavailable. Reconnect it or choose another output in Audio Settings.")
        }
        self.input = input
        self.output = output
        let members = (output.memberUIDs ?? []).compactMap { uid in
            devices.devices.first { $0.uid == uid && $0.memberUIDs == nil }
        }
        let playback = members.filter { $0.outputs > 0 }
        if let uids = output.memberUIDs, members.count != uids.count || playback.isEmpty {
            throw MacAudioError(message: "Cannot verify the aggregate output. Choose an audio interface or headphones.")
        }
        outputMembers = playback
        self.settings = settings
    }

    var sampleRates: [Int] {
        [32000, 44100, 48000, 88200, 96000, 176400, 192000].filter {
            input.supports(rate: $0) && output.supports(rate: $0)
        }
    }

    var bufferSizes: [Int] {
        [32, 64, 128, 256, 512, 1024, 2048].filter {
            input.supports(frames: $0) && output.supports(frames: $0)
        }
    }

    var inputWidth: Int { settings.stereo && input.inputs >= 2 ? 2 : 1 }

    var problem: String? {
        guard output.safeOutput, outputMembers.allSatisfy({ $0.safeOutput }) else {
            return "Connect headphones or choose an output without built-in speakers."
        }
        let channel = settings.inputChannel
        if channel != 0 && !(1...(input.inputs - inputWidth + 1)).contains(channel) {
            return "Choose an available input channel in Audio Settings."
        }
        if !(1...max(1, output.outputs - 1)).contains(settings.outputChannel) {
            return "Choose an available output pair in Audio Settings."
        }
        if settings.sampleRate != 0 && !sampleRates.contains(settings.sampleRate) {
            return "Choose a sample rate supported by both devices."
        }
        if settings.bufferFrames != 0 && !bufferSizes.contains(settings.bufferFrames) {
            return "Choose a buffer size supported by both devices."
        }
        return nil
    }

    // Buffer time in each direction. Driver, converter and wireless delays are not measurable here.
    var bufferLatencyMS: Double? {
        func duration(_ device: MacAudioDevice) -> Double? {
            let rate = settings.sampleRate == 0 ? device.rate : Double(settings.sampleRate)
            let frames = settings.bufferFrames == 0 ? device.frames : settings.bufferFrames
            guard rate > 0, frames > 0 else { return nil }
            return 1000 * Double(frames) / rate
        }
        guard let capture = duration(input), let playback = duration(output) else { return nil }
        return capture + playback
    }

    // Drivers may negotiate a different hardware default when I/O starts.
    // Explicit format requests still have to hold on both devices.
    var hasRequestedFormat: Bool {
        [input, output].allSatisfy { device in
            (settings.sampleRate == 0 || device.rate == Double(settings.sampleRate)) &&
            (settings.bufferFrames == 0 || device.frames == settings.bufferFrames)
        }
    }

    // A USB interface can advertise more channels than the engine opens.
    // AUHAL maps each destination to a zero-based source, or -1 for silence.
    struct ChannelMaps: Equatable {
        var input: [Int32]?
        var output: [Int32]?
    }

    func channelMaps(inputChannels: Int, captureChannels: Int, outputChannels: Int) throws -> ChannelMaps {
        var maps = ChannelMaps()
        let first = settings.inputChannel
        guard inputChannels > 0, captureChannels > 0 else {
            throw MacAudioError(message: "No active input channels. Check Audio Settings.")
        }
        if first != 0 {
            let width = inputWidth
            guard first > 0, first <= min(input.inputs, inputChannels) - width + 1,
                  captureChannels >= width else {
                throw MacAudioError(message: "Input unavailable (\(inputChannels) active, \(captureChannels) to app). " +
                                    "Choose another input in Audio Settings.")
            }
            if inputChannels > width || captureChannels > width {
                var map = Array(repeating: Int32(-1), count: captureChannels)
                map[0] = Int32(first - 1)
                if captureChannels > 1 { map[1] = width == 1 ? map[0] : Int32(first) }
                maps.input = map
            }
        }

        let pair = settings.outputChannel
        let width = min(2, output.outputs)
        guard width == min(2, outputChannels), pair > 0,
              pair <= min(output.outputs, outputChannels) - width + 1 else {
            throw MacAudioError(message: "Output unavailable (\(outputChannels) active channels). " +
                                "Choose another output in Audio Settings.")
        }
        if outputChannels > 2 {
            var map = Array(repeating: Int32(-1), count: outputChannels)
            map[pair - 1] = 0
            map[pair] = 1
            maps.output = map
        }
        return maps
    }
}

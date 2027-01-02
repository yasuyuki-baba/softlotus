import CoreAudio
import Foundation

// All HAL queries and mutations happen off the render thread. The device list
// can change between the size and data queries, including while a sheet is open.
private struct Hardware {
    let id: AudioObjectID

    private func values<T>(_ selector: AudioObjectPropertySelector, _ type: T.Type,
                           scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> [T] {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope,
                                                 mElement: kAudioObjectPropertyElementMain)
        var size: UInt32 = 0
        let stride = MemoryLayout<T>.stride
        guard AudioObjectGetPropertyDataSize(id, &address, 0, nil, &size) == noErr,
              size > 0, Int(size) % stride == 0 else { return [] }
        let count = Int(size) / stride
        return Array(unsafeUninitializedCapacity: count) { storage, initialized in
            guard let base = storage.baseAddress,
                  AudioObjectGetPropertyData(id, &address, 0, nil, &size, UnsafeMutableRawPointer(base)) == noErr,
                  Int(size) % stride == 0, Int(size) / stride <= count else { return }
            initialized = Int(size) / stride
        }
    }

    private func text(_ selector: AudioObjectPropertySelector) -> String? {
        guard let string = values(selector, Unmanaged<CFString>.self).first else { return nil }
        return string.takeRetainedValue() as String
    }

    private func writable(_ selector: AudioObjectPropertySelector) -> Bool {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: kAudioObjectPropertyScopeGlobal,
                                                 mElement: kAudioObjectPropertyElementMain)
        var flag: DarwinBoolean = false
        return AudioObjectIsPropertySettable(id, &address, &flag) == noErr && flag.boolValue
    }

    // Read all streams in one snapshot. Separate virtual-format reads can
    // give a partial count while a USB device is being reconfigured.
    private func channels(_ scope: AudioObjectPropertyScope) -> Int? {
        var address = AudioObjectPropertyAddress(mSelector: kAudioDevicePropertyStreamConfiguration,
                                                 mScope: scope, mElement: kAudioObjectPropertyElementMain)
        let stride = MemoryLayout<AudioBuffer>.stride
        let header = MemoryLayout<AudioBufferList>.size - stride
        for _ in 0..<2 {
            var size: UInt32 = 0
            guard AudioObjectGetPropertyDataSize(id, &address, 0, nil, &size) == noErr,
                  size >= MemoryLayout<UInt32>.size else { continue }
            let capacity = Int(size)
            let data = UnsafeMutableRawPointer.allocate(byteCount: capacity,
                                                        alignment: MemoryLayout<AudioBufferList>.alignment)
            defer { data.deallocate() }
            guard AudioObjectGetPropertyData(id, &address, 0, nil, &size, data) == noErr,
                  size >= MemoryLayout<UInt32>.size, size <= capacity else { continue }
            let count = Int(data.load(as: UInt32.self))
            if count == 0 { return 0 }
            guard header + count * stride <= size else { continue }
            return (0..<count).reduce(0) { total, index in
                let buffer = data.load(fromByteOffset: header + index * stride, as: AudioBuffer.self)
                return total + Int(buffer.mNumberChannels)
            }
        }
        return nil
    }

    private var device: MacAudioDevice? {
        // An unreadable output configuration must not hide a speaker in an
        // aggregate by making it look like an input-only device.
        guard values(kAudioDevicePropertyDeviceIsAlive, UInt32.self).first == 1,
              let outputChannels = channels(kAudioObjectPropertyScopeOutput),
              let uid = text(kAudioDevicePropertyDeviceUID), !uid.isEmpty,
              let name = text(kAudioObjectPropertyName) else { return nil }
        let outputs = values(kAudioDevicePropertyStreams, AudioStreamID.self, scope: kAudioObjectPropertyScopeOutput)
        let source = values(kAudioDevicePropertyDataSource, UInt32.self, scope: kAudioObjectPropertyScopeOutput).first
        let transport = values(kAudioDevicePropertyTransportType, UInt32.self).first
        // A headphone jack can be a separate device or a data source on the built-in output.
        let headphones = source == 0x6864706E || outputs.first.map {
            Hardware(id: $0).values(kAudioStreamPropertyTerminalType, UInt32.self).first
                == UInt32(kAudioStreamTerminalTypeHeadphones)
        } == true
        let safe = transport != nil && (transport != kAudioDeviceTransportTypeBuiltIn || headphones)
        // Aggregate subdevices have no streams of their own. Resolve the
        // underlying devices by UID before allowing any monitoring.
        var members: [String]?
        if transport == kAudioDeviceTransportTypeAggregate {
            let list = values(kAudioAggregateDevicePropertyFullSubDeviceList, Unmanaged<CFArray>.self).first
            members = (list?.takeRetainedValue() as? [String]) ?? []
        }
        var rates: [ClosedRange<Double>] = []
        if writable(kAudioDevicePropertyNominalSampleRate) {
            for range in values(kAudioDevicePropertyAvailableNominalSampleRates, AudioValueRange.self)
                where range.mMinimum <= range.mMaximum {
                rates.append(range.mMinimum...range.mMaximum)
            }
        }
        var buffers: ClosedRange<Int>?
        if writable(kAudioDevicePropertyBufferFrameSize),
           let range = values(kAudioDevicePropertyBufferFrameSizeRange, AudioValueRange.self).first,
           range.mMinimum >= 0, range.mMinimum <= range.mMaximum, range.mMaximum <= Double(UInt32.max) {
            buffers = Int(range.mMinimum)...Int(range.mMaximum)
        }
        let rate = values(kAudioDevicePropertyNominalSampleRate, Double.self).first ?? 0
        guard rate.isFinite, rate >= 0, rate <= Double(UInt32.max) else { return nil }
        return MacAudioDevice(id: id, uid: uid, name: name,
                              inputs: channels(kAudioObjectPropertyScopeInput) ?? 0, outputs: outputChannels,
                              safeOutput: safe, source: source, rate: rate,
                              frames: Int(values(kAudioDevicePropertyBufferFrameSize, UInt32.self).first ?? 0),
                              rates: rates, buffers: buffers, memberUIDs: members)
    }

    static func scan() -> MacAudioDevices {
        let system = Hardware(id: AudioObjectID(kAudioObjectSystemObject))
        let ids = system.values(kAudioHardwarePropertyDevices, AudioDeviceID.self)
        return MacAudioDevices(devices: ids.compactMap { Hardware(id: $0).device },
                               defaultInput: system.values(kAudioHardwarePropertyDefaultInputDevice, UInt32.self).first,
                               defaultOutput: system.values(kAudioHardwarePropertyDefaultOutputDevice, UInt32.self).first)
    }

    func set<T: Numeric>(_ selector: AudioObjectPropertySelector, to value: T) throws {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: kAudioObjectPropertyScopeGlobal,
                                                 mElement: kAudioObjectPropertyElementMain)
        let result = withUnsafeBytes(of: value) {
            AudioObjectSetPropertyData(id, &address, 0, nil, UInt32($0.count), $0.baseAddress!)
        }
        guard result == noErr else {
            throw MacAudioError(message: "Device rejected the audio format. Try the hardware defaults in Audio Settings.")
        }
    }
}

extension MacAudioDevices {
    static func current() -> Self { Hardware.scan() }
}

extension MacAudioRoute {
    func refreshed() throws -> Self {
        let current = try Self(settings, devices: .current())
        guard input.id == current.input.id, output.id == current.output.id,
              input.uid == current.input.uid, output.uid == current.output.uid,
              output.source == current.output.source, output.memberUIDs == current.output.memberUIDs,
              outputMembers.map(\.id) == current.outputMembers.map(\.id),
              outputMembers.map(\.source) == current.outputMembers.map(\.source) else {
            throw MacAudioError(message: "Audio devices changed. Check your connections before restarting.")
        }
        if let message = current.problem { throw MacAudioError(message: message) }
        return current
    }

    @MainActor
    static func prepare(_ settings: MacAudioSettings) async throws -> Self {
        var route = try Self(settings, devices: .current())
        if let message = route.problem { throw MacAudioError(message: message) }
        // A rate change can also change the hardware buffer size.
        try await route.apply(kAudioDevicePropertyNominalSampleRate, target: Double(settings.sampleRate)) { $0.rate }
        try await route.apply(kAudioDevicePropertyBufferFrameSize, target: UInt32(settings.bufferFrames)) {
            UInt32($0.frames)
        }
        return route
    }

    // A shared interface gets each request once. Give asynchronous drivers
    // time to settle before reading channel counts or constructing the graph.
    @MainActor
    private mutating func apply<T: Numeric>(_ property: AudioObjectPropertySelector, target: T,
                                             read: (MacAudioDevice) -> T) async throws {
        guard target != 0 else { return }
        let devices = input.id == output.id ? [input] : [input, output]
        for device in devices where read(device) != target {
            try Hardware(id: device.id).set(property, to: target)
        }
        for _ in 0..<40 {
            if read(input) == target && read(output) == target { return }
            try await Task.sleep(nanoseconds: 25_000_000)
            self = try refreshed()
        }
        guard read(input) == target && read(output) == target else {
            throw MacAudioError(message: "Could not apply the audio format. Try the hardware defaults.")
        }
    }
}

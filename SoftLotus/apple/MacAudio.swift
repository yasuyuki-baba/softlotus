import AppKit
import AudioToolbox
import AVFoundation
import Combine
import CoreAudio

extension MacAudioRoute {
    // Select the devices on this engine only. Some drivers require an
    // aggregate device for duplex I/O, so verify both ends after binding.
    func selectDevices(on graph: AVAudioEngine) throws {
        let capture = graph.inputNode.auAudioUnit
        let playback = graph.outputNode.auAudioUnit
        if capture.deviceID != input.id { try capture.setDeviceID(input.id) }
        if playback.deviceID != output.id { try playback.setDeviceID(output.id) }
        try checkDevices(on: graph)
    }

    // Drivers may reset channel maps when the engine starts. Never unmute
    // into a different output pair or pass through an unintended input.
    func verifyRunningRoute(on graph: AVAudioEngine, expected: ChannelMaps) throws {
        try checkDevices(on: graph)
        guard graph.isRunning, try channelMaps(on: graph) == expected else {
            throw MacAudioError(message: "Audio channels changed during startup. Check Audio Settings.")
        }
        if let map = expected.input { try verify(map, on: graph.inputNode, bus: 1) }
        if let map = expected.output { try verify(map, on: graph.outputNode, bus: 0) }
    }

    private func checkDevices(on graph: AVAudioEngine) throws {
        guard graph.inputNode.auAudioUnit.deviceID == input.id,
              graph.outputNode.auAudioUnit.deviceID == output.id else {
            throw MacAudioError(message: "Cannot use this device pair. Try one interface or an aggregate device.")
        }
        let actual = try refreshed()
        guard actual.input.inputs == input.inputs, actual.output.outputs == output.outputs,
              actual.hasRequestedFormat else {
            throw MacAudioError(message: "Audio format changed. Check Audio Settings before restarting.")
        }
    }

    private func channelMaps(on graph: AVAudioEngine) throws -> ChannelMaps {
        try channelMaps(inputChannels: Int(graph.inputNode.inputFormat(forBus: 0).channelCount),
                        captureChannels: Int(graph.inputNode.outputFormat(forBus: 0).channelCount),
                        outputChannels: Int(graph.outputNode.outputFormat(forBus: 0).channelCount))
    }

    func connectOutput(on graph: AVAudioEngine) throws -> ChannelMaps {
        let maps = try channelMaps(on: graph)
        let rate = graph.outputNode.outputFormat(forBus: 0).sampleRate
        guard rate.isFinite, rate > 0 else {
            throw MacAudioError(message: "No active output sample rate. Check Audio Settings.")
        }
        // Leave the engine's native mixer connection intact for mono and stereo.
        // Multichannel output needs two sources for the selected destination pair.
        if let channels = maps.output {
            guard let playback = AVAudioFormat(standardFormatWithSampleRate: rate, channels: 2) else {
                throw MacAudioError(message: "Cannot open stereo output at this sample rate.")
            }
            graph.connect(graph.mainMixerNode, to: graph.outputNode, format: playback)
            try map(channels, on: graph.outputNode, bus: 0)
        }
        if let channels = maps.input { try map(channels, on: graph.inputNode, bus: 1) }
        return maps
    }

    private func map(_ channels: [Int32], on node: AVAudioIONode, bus: AudioUnitElement) throws {
        guard let unit = node.audioUnit, channels.withUnsafeBytes({ bytes in
            AudioUnitSetProperty(unit, kAudioOutputUnitProperty_ChannelMap, kAudioUnitScope_Output,
                                 bus, bytes.baseAddress!, UInt32(bytes.count))
        }) == noErr else {
            throw MacAudioError(message: "Could not route these channels. Check Audio Settings.")
        }
    }

    private func verify(_ expected: [Int32], on node: AVAudioIONode, bus: AudioUnitElement) throws {
        var channels = Array(repeating: Int32(-1), count: expected.count)
        var size = UInt32(channels.count * MemoryLayout<Int32>.stride)
        guard let unit = node.audioUnit, channels.withUnsafeMutableBytes({ bytes in
            AudioUnitGetProperty(unit, kAudioOutputUnitProperty_ChannelMap, kAudioUnitScope_Output,
                                 bus, bytes.baseAddress!, &size)
        }) == noErr, size == expected.count * MemoryLayout<Int32>.stride, channels == expected else {
            throw MacAudioError(message: "The device did not keep the selected channels. Check Audio Settings.")
        }
    }

    // Subscribe only while the user is monitoring. The default device can
    // change without an engine format change if both run at the same rate.
    @MainActor
    func observe(_ graph: AVAudioEngine, stop: @escaping () -> Void) throws -> AnyCancellable {
        let events = [
            NotificationCenter.default.publisher(for: .AVAudioEngineConfigurationChange, object: graph),
            NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.willSleepNotification)
        ]
        var observers: [AnyCancellable] = []
        Publishers.MergeMany(events)
            .receive(on: DispatchQueue.main)
            .sink { _ in stop() }
            .store(in: &observers)
        // Finish handling the device callback before stopping the engine
        // and unregistering the same listener.
        let changed: AudioObjectPropertyListenerBlock = { _, _ in
            DispatchQueue.main.async { stop() }
        }
        func listen(_ device: AudioObjectID, _ selector: AudioObjectPropertySelector,
                    _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) throws {
            var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope,
                                                     mElement: kAudioObjectPropertyElementMain)
            let status = AudioObjectAddPropertyListenerBlock(device, &address, .main, changed)
            guard status == noErr else { throw NSError(domain: NSOSStatusErrorDomain, code: Int(status)) }
            observers.append(AnyCancellable {
                _ = AudioObjectRemovePropertyListenerBlock(device, &address, .main, changed)
            })
        }
        let system = AudioObjectID(kAudioObjectSystemObject)
        // A manually selected device can also be the system default.
        try listen(system, kAudioHardwarePropertyDefaultInputDevice)
        try listen(system, kAudioHardwarePropertyDefaultOutputDevice)
        for id in Set([input.id, output.id]) {
            try listen(id, kAudioDevicePropertyDeviceIsAlive)
            try listen(id, kAudioDevicePropertyNominalSampleRate)
            try listen(id, kAudioDevicePropertyBufferFrameSize)
        }
        if output.memberUIDs != nil {
            try listen(output.id, kAudioAggregateDevicePropertyActiveSubDeviceList)
            try listen(output.id, kAudioAggregateDevicePropertyFullSubDeviceList)
        }
        for device in [output] + outputMembers where device.source != nil {
            try listen(device.id, kAudioDevicePropertyDataSource, kAudioObjectPropertyScopeOutput)
        }
        return AnyCancellable { observers.forEach { $0.cancel() } }
    }
}

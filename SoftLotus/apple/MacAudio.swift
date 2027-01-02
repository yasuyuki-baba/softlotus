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
        if !settings.inputUID.isEmpty || capture.deviceID != input.id { try capture.setDeviceID(input.id) }
        if !settings.outputUID.isEmpty || playback.deviceID != output.id { try playback.setDeviceID(output.id) }
        try checkDevices(on: graph)
    }

    // Drivers may reset channel maps when the engine starts. Never unmute
    // into a different output pair or pass through an unintended input.
    func verifyRunningRoute(on graph: AVAudioEngine) throws {
        try checkDevices(on: graph)
        if let inputMap { try verify(inputMap, on: graph.inputNode, bus: 1) }
        if let outputMap { try verify(outputMap, on: graph.outputNode, bus: 0) }
    }

    private func checkDevices(on graph: AVAudioEngine) throws {
        guard graph.inputNode.auAudioUnit.deviceID == input.id,
              graph.outputNode.auAudioUnit.deviceID == output.id else {
            throw MacAudioError(message: "Cannot use this device pair. Try one interface or an aggregate device.")
        }
        let actual = try refreshed()
        guard actual.input.inputs == input.inputs, actual.output.outputs == output.outputs,
              actual.input.rate == input.rate, actual.output.rate == output.rate,
              actual.input.frames == input.frames, actual.output.frames == output.frames else {
            throw MacAudioError(message: "Audio format changed. Check Audio Settings before restarting.")
        }
    }

    func connectOutput(on graph: AVAudioEngine) throws {
        let hardware = graph.outputNode.outputFormat(forBus: 0)
        guard graph.inputNode.outputFormat(forBus: 0).channelCount == input.inputs,
              hardware.channelCount == output.outputs, hardware.sampleRate > 0,
              let playback = AVAudioFormat(standardFormatWithSampleRate: hardware.sampleRate,
                                           channels: min(2, hardware.channelCount)) else {
            throw MacAudioError(message: "Device channel layout changed. Check Audio Settings.")
        }
        graph.connect(graph.mainMixerNode, to: graph.outputNode, format: playback)
        // AUHAL maps the destination side of element 1 (capture) and 0 (playback).
        if let inputMap { try map(inputMap, on: graph.inputNode, bus: 1) }
        if let outputMap { try map(outputMap, on: graph.outputNode, bus: 0) }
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

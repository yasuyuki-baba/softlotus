import AppKit
import AVFoundation
import Combine
import CoreAudio

// AVAudioEngine follows the Mac's default devices. A headphone unplug can
// change just the data source of the same output, leaving its device ID intact.
struct MacAudio: Equatable {
    private static let system = AudioObjectID(kAudioObjectSystemObject)
    private static let outputScope = kAudioObjectPropertyScopeOutput
    private let input: AudioDeviceID
    private let output: AudioDeviceID
    private let source: UInt32?

    private static func property(_ object: AudioObjectID, _ selector: AudioObjectPropertySelector,
                                 _ scope: AudioObjectPropertyScope = kAudioObjectPropertyScopeGlobal) -> UInt32? {
        var address = AudioObjectPropertyAddress(mSelector: selector, mScope: scope,
                                                 mElement: kAudioObjectPropertyElementMain)
        var result: UInt32 = 0
        var size = UInt32(MemoryLayout<UInt32>.size)
        guard AudioObjectGetPropertyData(object, &address, 0, nil, &size, &result) == noErr,
              size == MemoryLayout<UInt32>.size else { return nil }
        return result
    }

    init?() {
        guard let input = Self.property(Self.system, kAudioHardwarePropertyDefaultInputDevice),
              let output = Self.property(Self.system, kAudioHardwarePropertyDefaultOutputDevice),
              input != kAudioObjectUnknown, output != kAudioObjectUnknown,
              let transport = Self.property(output, kAudioDevicePropertyTransportType) else { return nil }
        let source = Self.property(output, kAudioDevicePropertyDataSource, Self.outputScope)
        if transport == kAudioDeviceTransportTypeBuiltIn {
            // A wired headphone jack can be its own built-in device with a
            // headphone terminal rather than an 'hdpn' data source.
            let stream = Self.property(output, kAudioDevicePropertyStreams, Self.outputScope)
            let terminal = stream.flatMap { Self.property($0, kAudioStreamPropertyTerminalType) }
            guard source == 0x6864706E || terminal == UInt32(kAudioStreamTerminalTypeHeadphones) else { return nil }
        }
        self.input = input
        self.output = output
        self.source = source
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
        try listen(Self.system, kAudioHardwarePropertyDefaultInputDevice)
        try listen(Self.system, kAudioHardwarePropertyDefaultOutputDevice)
        if source != nil { try listen(output, kAudioDevicePropertyDataSource, Self.outputScope) }
        return AnyCancellable { observers.forEach { $0.cancel() } }
    }
}

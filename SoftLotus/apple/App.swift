import AVFoundation
import Combine
import CoreAudioKit
import SwiftUI
#if os(macOS)
import AppKit
private typealias EditorController = NSViewController
#else
import UIKit
private typealias EditorController = UIViewController
#endif

// The standalone player hosts the installed effect and its editor. Monitoring
// is a separate, explicit action so opening the app never activates a mic.
#if os(iOS)
private struct Editor: UIViewControllerRepresentable {
    let controller: UIViewController
    func makeUIViewController(context: Context) -> UIViewController { controller }
    func updateUIViewController(_ controller: UIViewController, context: Context) {}
}
#endif

@MainActor
private final class Player: ObservableObject {
    @Published private(set) var editor: EditorController?
    @Published private(set) var failure: String?
    @Published private(set) var running = false
    @Published private(set) var starting = false
    @Published private(set) var needsSettings = false
    @Published private(set) var message = "Connect headphones or an audio interface before monitoring."
    #if os(macOS)
    @Published var audioSettings = MacAudioSettings.load() {
        didSet { audioSettings.save() }
    }
    var stereo: Bool {
        get { audioSettings.stereo }
        set {
            audioSettings.stereo = newValue
            audioSettings.inputChannel = 0
        }
    }
    #else
    @Published var stereo = false
    #endif

    private let stateKey = "SoftLotus.StandaloneState"
    #if os(iOS)
    private let session = AVAudioSession.sharedInstance()
    #endif
    private var loading = false
    private var startTask: Task<Void, Never>?
    private var effect: AVAudioUnit?
    private var engine: AVAudioEngine?
    private var audioEvents: AnyCancellable?

    func load() async {
        guard !loading, editor == nil else { return }
        loading = true
        defer { loading = false }
        failure = nil
        do {
            #if os(macOS)
            // An installed desktop AUv2 can have the same component codes.
            let flags = AudioComponentFlags.isV3AudioUnit.rawValue
            #else
            let flags: UInt32 = 0
            #endif
            let description = AudioComponentDescription(
                componentType: kAudioUnitType_Effect, componentSubType: 0x536C7473, // Slts
                componentManufacturer: 0x42414241, componentFlags: flags, componentFlagsMask: flags)
            #if targetEnvironment(simulator)
            AUv3Simulator.progress("Discover embedded AUv3")
            #endif
            let node = try await AVAudioUnit.instantiate(with: description, options: [.loadOutOfProcess])
            #if targetEnvironment(simulator)
            AUv3Simulator.progress("Request AUv3 view controller")
            if CommandLine.arguments.contains("--check-effect") {
                try await AUv3Simulator.render(node)
                return
            }
            #endif
            if let state = UserDefaults.standard.dictionary(forKey: stateKey) {
                node.auAudioUnit.fullState = state
            }
            guard let controller = await node.auAudioUnit.requestViewController() else {
                throw CocoaError(.coderInvalidValue)
            }
            effect = node
            editor = controller
            #if targetEnvironment(simulator)
            if CommandLine.arguments.contains("--check-editor") {
                try await AUv3Simulator.checkEditor(controller)
            }
            #endif
        } catch {
            failure = error.localizedDescription
            #if targetEnvironment(simulator)
            AUv3Simulator.reportFailure(error)
            #endif
        }
    }

    func background() {
        if running || starting { stop() }
        if let state = effect?.auAudioUnit.fullState {
            UserDefaults.standard.set(state, forKey: stateKey)
        }
    }

    private func permission() async -> Bool {
        #if os(macOS)
        return await AVCaptureDevice.requestAccess(for: .audio)
        #else
        return await withCheckedContinuation { response in
            if #available(iOS 17.0, *) {
                AVAudioApplication.requestRecordPermission { response.resume(returning: $0) }
            } else {
                session.requestRecordPermission { response.resume(returning: $0) }
            }
        }
        #endif
    }

    #if os(iOS)
    // Silently falling back to a speaker could feed the output into the mic.
    private var safeOutput: Bool {
        let outputs = session.currentRoute.outputs
        return !outputs.isEmpty && !outputs.contains {
            $0.portType == .builtInSpeaker || $0.portType == .builtInReceiver
        }
    }

    private var routeIDs: [String] {
        let route = session.currentRoute
        return (route.inputs + route.outputs).map(\.uid)
    }
    #endif

    func monitor() {
        guard let effect, !starting, !running else { return }
        starting = true
        startTask = Task { await start(effect) }
    }

    private func start(_ effect: AVAudioUnit) async {
        guard !Task.isCancelled else { return }
        needsSettings = false
        let allowed = await permission()
        guard !Task.isCancelled else { return } // The app may have entered the background.
        defer {
            if !Task.isCancelled {
                starting = false
                startTask = nil
            }
        }
        guard allowed else {
            message = "Allow microphone access in Settings to use live input."
            needsSettings = true
            return
        }

        do {
            #if os(macOS)
            let devices = try await MacAudioRoute.prepare(audioSettings)
            try Task.checkCancellation()
            #else
            try session.setCategory(.playAndRecord, mode: .measurement)
            try? session.setPreferredIOBufferDuration(128.0 / 48_000.0)
            try session.setActive(true)
            guard safeOutput else {
                return stop("Connect headphones or an audio interface to prevent feedback.")
            }
            #endif

            let graph = AVAudioEngine()
            #if os(macOS)
            try devices.selectDevices(on: graph)
            #endif
            let input = graph.inputNode
            let source = input.outputFormat(forBus: 0)
            let channels: AVAudioChannelCount = stereo && source.channelCount >= 2 ? 2 : 1
            guard source.channelCount > 0, source.sampleRate > 0,
                  graph.outputNode.outputFormat(forBus: 0).channelCount > 0,
                  let send = AVAudioFormat(standardFormatWithSampleRate: source.sampleRate, channels: channels),
                  let output = AVAudioFormat(standardFormatWithSampleRate: source.sampleRate, channels: 2)
            else { return stop("Check your input and output connections and try again.") }

            // Keep hardware I/O at its native format. In Mono, fold the interface
            // down before the AU so a guitar on either side feeds both returns.
            let mixer = AVAudioMixerNode()
            graph.attach(mixer)
            graph.attach(effect)
            engine = graph
            graph.connect(input, to: mixer, format: source)
            graph.connect(mixer, to: effect, format: send)
            graph.connect(effect, to: graph.mainMixerNode, format: output)
            #if os(macOS)
            let maps = try devices.connectOutput(on: graph)
            // Keep the graph silent until the running engine confirms both devices.
            graph.mainMixerNode.outputVolume = 0
            #else
            let ports = routeIDs
            observeAudio(graph, ports: ports)
            #endif
            try graph.start()
            #if os(macOS)
            audioEvents = try devices.observe(graph) { [weak self, weak graph] in
                guard let self, let graph, graph === self.engine else { return }
                self.stop("Audio route changed. Check your connections before restarting.")
            }
            try devices.verifyRunningRoute(on: graph, expected: maps)
            graph.mainMixerNode.outputVolume = 1
            let name = devices.input.name
            let destination = devices.output.name
            #else
            guard safeOutput, ports == routeIDs else { return stop("Audio output changed. Check your connections.") }
            let route = session.currentRoute
            let name = route.inputs.first?.portName ?? "Input"
            let destination = route.outputs.first?.portName ?? "Output"
            #endif
            running = true
            message = "\(name) (\(channels == 1 ? "mono" : "stereo")) → \(destination)"
        } catch {
            if !Task.isCancelled { stop(error.localizedDescription) }
        }
    }

    #if os(iOS)
    private func observeAudio(_ graph: AVAudioEngine, ports: [String]) {
        let center = NotificationCenter.default
        let events = [
            center.publisher(for: .AVAudioEngineConfigurationChange, object: graph),
            center.publisher(for: AVAudioSession.routeChangeNotification, object: session),
            center.publisher(for: AVAudioSession.interruptionNotification, object: session)
        ]
        audioEvents = Publishers.MergeMany(events)
            .receive(on: DispatchQueue.main)
            .sink { [weak self, weak graph] event in
                guard let self, let graph, graph === self.engine else { return }
                if event.name == AVAudioSession.interruptionNotification {
                    self.stop("Audio was interrupted. Start monitoring when ready.")
                } else if !graph.isRunning || !self.safeOutput || ports != self.routeIDs {
                    self.stop("Audio route changed. Check your connections before restarting.")
                }
            }
    }
    #endif

    func stop(_ reason: String = "Monitoring stopped.") {
        startTask?.cancel()
        startTask = nil
        starting = false
        running = false
        audioEvents = nil
        if let engine, let effect {
            engine.stop()
            engine.detach(effect)
        }
        engine = nil
        #if os(iOS)
        try? session.setActive(false, options: .notifyOthersOnDeactivation)
        #endif
        message = reason
    }
}

@main
struct SoftLotusApp: App {
    @StateObject private var player = Player()
    #if os(macOS)
    @State private var showingAudioSettings = false
    #endif
    @Environment(\.scenePhase) private var phase
    private let accent = Color(red: 105/255, green: 206/255, blue: 187/255)

    private var status: some View {
        HStack {
            Image(systemName: player.running ? "waveform" : "headphones")
                .foregroundStyle(accent)
            Text(player.message)
                .font(.subheadline)
                .foregroundStyle(.secondary)
            if player.needsSettings {
                Button("Settings") {
                    #if os(macOS)
                    if let url = URL(string: "x-apple.systempreferences:com.apple.preference.security?Privacy_Microphone") {
                        NSWorkspace.shared.open(url)
                    }
                    #else
                    if let url = URL(string: UIApplication.openSettingsURLString) {
                        UIApplication.shared.open(url)
                    }
                    #endif
                }
            }
            Spacer(minLength: 0)
        }
    }

    private var controls: some View {
        HStack(spacing: 14) {
            Picker("Input", selection: $player.stereo) {
                Text("Mono").tag(false)
                Text("Stereo").tag(true)
            }
            .pickerStyle(.segmented)
            .frame(maxWidth: 166)
            .disabled(player.running || player.starting)
            #if os(macOS)
            Button { showingAudioSettings = true } label: {
                Label("Audio Settings", systemImage: "gearshape")
                    .labelStyle(.iconOnly)
                    .frame(width: 24, height: 28)
            }
            .help(player.running ? "Stop monitoring to change audio settings" : "Audio Settings (⌘,)")
            .disabled(player.running || player.starting)
            #endif
            Button {
                if player.running { player.stop() }
                else { player.monitor() }
            } label: {
                Label(player.running ? "Stop" : "Monitor", systemImage: player.running ? "stop.fill" : "play.fill")
                    .frame(minWidth: 94, minHeight: 32)
            }
            .buttonStyle(.borderedProminent)
            .foregroundStyle(Color(red: 28/255, green: 32/255, blue: 38/255))
            .disabled(player.starting)
        }
    }

    @ViewBuilder private var monitorBar: some View {
        #if os(macOS)
        HStack(spacing: 16) {
            status.lineLimit(2)
            controls.fixedSize()
        }
        .frame(height: 48)
        #else
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 16) {
                status.fixedSize(horizontal: true, vertical: false)
                Spacer(minLength: 0)
                controls.fixedSize()
            }
            VStack(spacing: 8) {
                status
                controls
            }
        }
        #endif
    }

    @ViewBuilder private var content: some View {
        if let controller = player.editor {
            VStack(spacing: 0) {
                Editor(controller: controller)
                    .frame(maxWidth: .infinity, maxHeight: .infinity)
                monitorBar
                    .padding(.horizontal, 16)
                    .padding(.vertical, 8)
                    .background(Color(red: 40/255, green: 46/255, blue: 54/255))
            }
        } else if let message = player.failure {
            VStack(spacing: 16) {
                Text("Could not open Soft Lotus AUv3").font(.headline)
                Text(message).foregroundStyle(.secondary)
                Button("Retry") { Task { await player.load() } }
            }
            .padding()
        } else {
            ProgressView("Opening Soft Lotus")
        }
    }

    var body: some Scene {
        WindowGroup {
            content
                #if os(macOS)
                // Leave the full 960 x 552 editor above the 64-point monitor bar.
                .frame(minWidth: 860, idealWidth: 960, maxWidth: .infinity,
                       minHeight: 616, idealHeight: 616, maxHeight: .infinity)
                .sheet(isPresented: $showingAudioSettings) {
                    MacAudioPanel(settings: $player.audioSettings)
                }
                .onDisappear { player.background() }
                .onReceive(NotificationCenter.default.publisher(for: NSApplication.willTerminateNotification)) { _ in
                    player.background()
                }
                #else
                .frame(maxWidth: .infinity, maxHeight: .infinity)
                #endif
                .background(Color(red: 28/255, green: 32/255, blue: 38/255).ignoresSafeArea())
                .tint(accent)
                .preferredColorScheme(.dark)
                .task { await player.load() }
                .onChange(of: phase) { if $0 == .background { player.background() } }
        }
        #if os(macOS)
        // A single hosted AU view controller must belong to just one window.
        .commands {
            CommandGroup(replacing: .newItem) {}
            CommandGroup(replacing: .appSettings) {
                Button("Audio Settings…") { showingAudioSettings = true }
                    .keyboardShortcut(",", modifiers: .command)
                    .disabled(player.running || player.starting || player.editor == nil)
            }
        }
        #endif
    }
}

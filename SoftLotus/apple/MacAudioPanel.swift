import SwiftUI

struct MacAudioPanel: View {
    @Binding var settings: MacAudioSettings
    @Environment(\.dismiss) private var dismiss
    @State private var devices = MacAudioDevices()

    private var route: MacAudioRoute? { try? MacAudioRoute(settings, devices: devices) }

    var body: some View {
        VStack(alignment: .leading, spacing: 16) {
            HStack {
                Text("Audio Settings").font(.title2.bold())
                Spacer()
                Button { devices = .current() } label: {
                    Label("Refresh Devices", systemImage: "arrow.clockwise")
                }
            }
            Divider()
            Form {
                devicePicker(input: true, selection: $settings.inputUID)
                Picker("Input mode", selection: $settings.stereo) {
                    Text("Mono").tag(false)
                    Text("Stereo").tag(true)
                }
                .pickerStyle(.segmented)
                .onChange(of: settings.stereo) { _ in settings.inputChannel = 0 }
                channels(input: true, selection: $settings.inputChannel)
                devicePicker(input: false, selection: $settings.outputUID)
                channels(input: false, selection: $settings.outputChannel)
                if let route {
                    formatPicker("Sample rate", selection: $settings.sampleRate, choices: route.sampleRates,
                                 input: Int(route.input.rate), output: Int(route.output.rate), unit: "Hz")
                    formatPicker("Buffer size", selection: $settings.bufferFrames, choices: route.bufferSizes,
                                 input: route.input.frames, output: route.output.frames, unit: "frames")
                }
            }
            if let route, let message = route.problem {
                Text(message).foregroundStyle(.orange)
            } else if let latency = route?.bufferLatencyMS {
                Text("\(latency, specifier: "%.1f") ms estimated round trip")
                    .monospacedDigit()
            } else if route == nil {
                Text("Select an available input and output.").foregroundStyle(.orange)
            }
            Text("Monitor applies rate and buffer changes to both devices. This can affect other apps. The estimate includes only the input and output buffers.")
                .font(.callout).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            HStack {
                Button("Use Defaults") { settings = MacAudioSettings() }
                Spacer()
                Button("Done") { dismiss() }.keyboardShortcut(.defaultAction)
            }
        }
        .padding(24)
        .frame(width: 480)
        .onAppear { devices = .current() }
    }

    private func devicePicker(input: Bool, selection: Binding<String>) -> some View {
        let available = devices.devices.filter { input ? $0.inputs > 0 : $0.outputs > 0 }
        let current = input ? devices.input("") : devices.output("")
        return Picker(input ? "Input device" : "Output device", selection: selection) {
            Text(current.map { "System Default (\($0.name))" } ?? "System Default").tag("")
            if !selection.wrappedValue.isEmpty && !available.contains(where: { $0.uid == selection.wrappedValue }) {
                Text("Unavailable device").tag(selection.wrappedValue)
            }
            ForEach(available) { device in Text(device.name).tag(device.uid) }
        }
        .onChange(of: selection.wrappedValue) { _ in
            if input { settings.inputChannel = 0 } else { settings.outputChannel = 1 }
            // Avoid applying a previous device's format to a newly chosen one.
            settings.sampleRate = 0
            settings.bufferFrames = 0
        }
    }

    private func channels(input: Bool, selection: Binding<Int>) -> some View {
        let count = input ? devices.input(settings.inputUID)?.inputs ?? 0
                          : devices.output(settings.outputUID)?.outputs ?? 0
        let paired = count > 1 && (!input || settings.stereo)
        let starts = Array(stride(from: 1, through: paired ? count - 1 : count, by: paired ? 2 : 1))
        return Picker(input ? "Input channels" : "Output channels", selection: selection) {
            if input { Text("Automatic").tag(0) }
            if !(input && selection.wrappedValue == 0) && !starts.contains(selection.wrappedValue) {
                Text("Unavailable").tag(selection.wrappedValue)
            }
            ForEach(starts, id: \.self) { channel in
                Text(paired ? "\(channel) + \(channel + 1)" : "\(channel)").tag(channel)
            }
        }.disabled(count == 0)
    }

    private func formatPicker(_ label: String, selection: Binding<Int>, choices: [Int],
                              input: Int, output: Int, unit: String) -> some View {
        let values = input == output ? "\(input)" : "\(input) in / \(output) out"
        return Picker(label, selection: selection) {
            Text(input > 0 && output > 0 ? "Hardware (\(values) \(unit))" : "Hardware").tag(0)
            if selection.wrappedValue != 0 && !choices.contains(selection.wrappedValue) {
                Text("Unavailable").tag(selection.wrappedValue)
            }
            ForEach(choices, id: \.self) { value in Text("\(String(value)) \(unit)").tag(value) }
        }
    }
}

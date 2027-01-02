import Foundation

// The AU advertises a fixed natural height for each tab. Only the standalone
// host remembers window adjustments, independently of the audio session.
struct EditorSizing {
    private var currentTab: CGFloat = 552
    private var heights: [CGFloat: CGFloat] = [:]
    private var appliedHeight: CGFloat?

    mutating func frame(preferredHeight: CGFloat, window: CGRect, contentHeight: CGFloat,
                        visible: CGRect, fullScreen: Bool) -> CGRect? {
        guard !fullScreen, preferredHeight.isFinite, preferredHeight > 0,
              preferredHeight != currentTab, !visible.isEmpty else { return nil }

        // Include the monitor bar and the actual title bar on this window.
        let extra = window.height - contentHeight + 64
        if appliedHeight != window.height {
            heights[currentTab] = max(currentTab, window.height - extra)
        }
        currentTab = preferredHeight
        let height = min(visible.height, (heights[currentTab] ?? currentTab) + extra)
        // A screen limit is temporary. Don't remember it as a manual resize.
        appliedHeight = height
        let x = max(visible.minX, min(window.minX, visible.maxX - window.width))
        let y = max(visible.minY, min(window.maxY, visible.maxY) - height)
        return CGRect(x: x, y: y, width: window.width, height: height)
    }
}

#if os(macOS)
import AppKit
import SwiftUI

struct Editor: NSViewControllerRepresentable {
    let controller: NSViewController

    final class Coordinator {
        var observation: NSKeyValueObservation?
        var sizing = EditorSizing()
    }

    func makeCoordinator() -> Coordinator { Coordinator() }

    func makeNSViewController(context: Context) -> NSViewController {
        let coordinator = context.coordinator
        coordinator.observation = controller.observe(\.preferredContentSize) { [weak coordinator] source, _ in
            // The AU runs out of process. Let its size notification finish
            // before asking AppKit for a new layout of the hosted view.
            DispatchQueue.main.async { [weak source, weak coordinator] in
                guard let source, source.isViewLoaded, let window = source.view.window,
                      let screen = window.screen, let coordinator else { return }
                let current = window.frame
                if let target = coordinator.sizing.frame(
                    preferredHeight: source.preferredContentSize.height, window: current,
                    contentHeight: window.contentLayoutRect.height,
                    visible: screen.visibleFrame, fullScreen: window.styleMask.contains(.fullScreen)
                ), target != current {
                    window.setFrame(target, display: true)
                }
            }
        }
        return controller
    }

    func updateNSViewController(_ controller: NSViewController, context: Context) {}
}
#endif

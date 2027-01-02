import Foundation

@main
struct EditorSizingTests {
    static func main() {
        let desktop = CGRect(x: 0, y: 30, width: 1600, height: 1200)
        let basic = CGRect(x: 125, y: 400, width: 1050, height: 552 + 64 + 28)
        var sizing = EditorSizing()
        func switchTab(_ height: CGFloat, from frame: CGRect, screen: CGRect = desktop,
                       fullScreen: Bool = false) -> CGRect? {
            sizing.frame(preferredHeight: height, window: frame, contentHeight: frame.height - 28,
                         visible: screen, fullScreen: fullScreen)
        }

        precondition(switchTab(552, from: basic) == nil)
        precondition(switchTab(860, from: desktop, fullScreen: true) == nil)
        let advanced = switchTab(860, from: basic)!
        precondition(advanced.height == 860 + 64 + 28)
        precondition(advanced.maxY == basic.maxY && advanced.minX == basic.minX && advanced.width == basic.width)
        precondition(switchTab(860, from: advanced) == nil)
        precondition(switchTab(552, from: advanced) == basic)

        // Dragging the bottom edge changes just the current tab's height.
        let tallerBasic = CGRect(x: 125, y: 300, width: basic.width, height: basic.height + 100)
        precondition(switchTab(860, from: tallerBasic) == advanced)
        let tallerAdvanced = CGRect(x: 125, y: advanced.minY - 40, width: advanced.width, height: advanced.height + 40)
        precondition(switchTab(552, from: tallerAdvanced) == tallerBasic)

        // A smaller second display forces scrolling without losing either size.
        let screen = CGRect(x: -1280, y: -50, width: 1280, height: 800)
        let moved = CGRect(x: -1200, y: -50, width: basic.width, height: tallerBasic.height)
        let limited = switchTab(860, from: moved, screen: screen)!
        precondition(limited == CGRect(x: moved.minX, y: screen.minY, width: moved.width, height: screen.height))
        precondition(switchTab(552, from: limited, screen: screen)?.height == tallerBasic.height)
        precondition(switchTab(860, from: tallerBasic) == tallerAdvanced)
    }
}

#pragma once

// The launcher isolates the X11 clipboard and both instances' preset files.
inline void checkTextEntry (int argc, char** argv, EditorTestWindow& editor, const std::filesystem::path& library,
                            const clap_plugin_factory_t* factory, const clap_host_t& host,
                            const clap_plugin_t* first, auto require)
{
    constexpr int offset = 1000;
    EditorTestWindow other;
    require (other.open (argc, argv), "Cannot create a second text editor window");
    XMoveWindow (other.display, other.window, 24 + offset, 24);
    XSync (other.display, False);
    WindowContext context { other.display, other.window };
    auto secondHost = host;
    secondHost.host_data = &context;
    const auto* second = factory->create_plugin (factory, &secondHost, first->desc->id);
    require (second && second->init (second), "Cannot initialize the second instance");
    const auto* gui = static_cast<const clap_plugin_gui_t*> (second->get_extension (second, CLAP_EXT_GUI));
    clap_window_t parent {};
    parent.api = CLAP_WINDOW_API_X11;
    parent.x11 = other.window;
    require (gui && gui->create (second, CLAP_WINDOW_API_X11, false)
             && gui->set_parent (second, &parent) && gui->show (second), "Cannot open the second editor");

    auto* display = editor.display;
    int left = 24;
    const auto pump = [&] (int ticks = 3) {
        XSync (display, False);
        for (int i = 0; i < ticks; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (18));
            first->on_main_thread (first);
            second->on_main_thread (second);
        }
    };
    const auto mouse = [&] (int x, int y, int button = 1) {
        XTestFakeMotionEvent (display, -1, left + x, 24 + y, 0);
        pump();
        if (!button) return;
        XTestFakeButtonEvent (display, button, True, 0);
        XTestFakeButtonEvent (display, button, False, 10);
        pump (15);
    };
    const auto key = [&] (KeySym symbol, KeySym modifier = 0) {
        const auto code = XKeysymToKeycode (display, symbol);
        if (modifier) XTestFakeKeyEvent (display, XKeysymToKeycode (display, modifier), True, 0);
        XTestFakeKeyEvent (display, code, True, 0);
        XTestFakeKeyEvent (display, code, False, 0);
        if (modifier) XTestFakeKeyEvent (display, XKeysymToKeycode (display, modifier), False, 0);
        pump();
    };
    const auto command = [&] (int row) {
        mouse (340, 29, 3);
        mouse (340, row);
    };

    // Start from an actual UTF-8 file, independently of the host's input method.
    const std::string flower = "\xf0\x9f\x8c\xb8";
    const auto original = library / ("rose" + flower + ".xml");
    std::string xml (softlotus::factoryXML.front());
    xml.replace (xml.find ("Soft Lotus"), 10, "rose" + flower);
    std::ofstream (original, std::ios::binary) << xml;
    pump();
    mouse (340, 29);
    mouse (373, 74, 0); // User
    pump (12);
    mouse (426, 74);
    mouse (340, 29);
    mouse (340, 126); // Rename, entire name selected
    command (58); // Copy
    key (XK_End);
    key (XK_BackSpace);
    key (XK_Return);
    require (!std::filesystem::exists (original) && std::filesystem::exists (library / "rose.xml"),
             "Backspace did not remove exactly one supplementary character");

    // Call every command on the second control. A shared callback would
    // mutate the first instance instead of editing the visible selection.
    left += offset;
    mouse (340, 29);
    mouse (340, 94); // Save As
    key (XK_y);
    command (74); // Paste rose + flower
    key (XK_End);
    key (XK_Left);
    key (XK_Delete);
    key (XK_z, XK_Control_L); // Undo the full code point
    key (XK_End);
    key (XK_Left, XK_Shift_L);
    command (42); // Cut the flower
    key (XK_x);
    command (74); // Paste the flower after x
    key (XK_Return);
    const auto name = "yrosex" + flower;
    std::ifstream saved (library / (name + ".xml"), std::ios::binary);
    std::string contents (std::istreambuf_iterator<char> (saved), {});
    require (contents.find ("name=\"" + name + "\"") != std::string::npos,
             "Clipboard or undo lost a Unicode character or used another instance's text field");
    gui->destroy (second);
    second->destroy (second);
}

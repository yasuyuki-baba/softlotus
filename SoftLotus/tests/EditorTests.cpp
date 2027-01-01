#include <filesystem>
#include <fstream>
#include <cmath>
#include "CLAPState.h"
#include "ComparisonState.h"
#include "EditorTestWindow.h"
#include "HostEGL.h"
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <algorithm>
#include <barrier>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <thread>

struct WindowContext
{
    Display* display;
    Window window;
    bool dirty = false;
    uint32_t rescan = 0;
    int flushRequests = 0;
    bool denyResize = false;
    int resizeRequests = 0;

    static WindowContext& from (const clap_host_t* host) { return *static_cast<WindowContext*> (host->host_data); }
};

#include "TextEntryTests.h"

int main (int argc, char** argv)
{
    auto require = [] (bool ok, const char* message) {
        if (ok) return;
        std::cerr << message << '\n';
        std::exit (1);
    };
    EditorTestWindow editor;
    require (editor.open (argc, argv), "Could not open the isolated editor test window");
    const auto libraryPath = std::filesystem::path (argv[2]) / "Soft Lotus/Presets/User";
    auto* display = editor.display;
    const Window window = editor.window;
    WindowContext context {display, editor.parentGone ? 0 : window};
    context.denyResize = editor.mode == "--deny-resize";

    void* library = dlopen (argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::cerr << dlerror() << '\n'; return 1; }
    auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym (library, "clap_entry"));
    require (entry && entry->init (argv[1]), "CLAP entry initialization failed");
    auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory (CLAP_PLUGIN_FACTORY_ID));
    require (factory != nullptr, "CLAP factory unavailable");

    static const clap_host_gui_t hostGui {
        [] (const clap_host_t*) {},
        [] (const clap_host_t* host, uint32_t width, uint32_t height) {
            auto& state = WindowContext::from (host);
            ++state.resizeRequests;
            if (state.denyResize || !state.window) return false;
            XResizeWindow (state.display, state.window, width, height);
            XFlush (state.display);
            return true;
        },
        [] (const clap_host_t*) { return true; },
        [] (const clap_host_t*) { return true; },
        [] (const clap_host_t*, bool) {},
    };
    clap_host_t host {CLAP_VERSION, &context, "Soft Lotus Editor Tests", "Local", "", "1.0"};
    host.get_extension = [] (const clap_host_t*, const char* id) -> const void* {
        static const clap_host_state_t state {
            [] (const clap_host_t* host) { WindowContext::from (host).dirty = true; }
        };
        static const clap_host_params_t params {
            [] (const clap_host_t* host, uint32_t flags) { WindowContext::from (host).rescan |= flags; },
            [] (const clap_host_t*, clap_id, uint32_t) {},
            [] (const clap_host_t* host) { ++WindowContext::from (host).flushRequests; }
        };
        if (!std::strcmp (id, CLAP_EXT_STATE)) return &state;
        if (!std::strcmp (id, CLAP_EXT_PARAMS)) return &params;
        return std::strcmp (id, CLAP_EXT_GUI) == 0 ? &hostGui : nullptr;
    };
    host.request_restart = host.request_process = host.request_callback = [] (const clap_host_t*) {};
    auto* descriptor = factory->get_plugin_descriptor (factory, 0);
    require (descriptor, "Missing CLAP descriptor");
    const auto* plugin = factory->create_plugin (factory, &host, descriptor->id);
    require (plugin && plugin->init (plugin), "CLAP initialization failed");
    auto* gui = static_cast<const clap_plugin_gui_t*>(plugin->get_extension (plugin, CLAP_EXT_GUI));
    const bool floating = editor.mode == "--floating";
    require (gui && gui->create (plugin, CLAP_WINDOW_API_X11, floating), "CLAP editor creation failed");
    clap_window_t parent {};
    parent.api = CLAP_WINDOW_API_X11;
    parent.x11 = window;
    const auto shutdown = [&] {
        gui->destroy (plugin);
        plugin->destroy (plugin);
        entry->deinit();
        dlclose (library);
    };
    if (floating)
    {
        require (gui->show (plugin), "CLAP floating editor did not open");
        plugin->on_main_thread (plugin);
        require (editor.hasChildren (1), "Expected one floating CLAP editor");
        shutdown();
        require (editor.empty(), "CLAP left a floating editor");
        return 0;
    }
    if (editor.reject)
    {
        require (!gui->set_parent (plugin, &parent), "CLAP accepted an unsupported editor attachment");
        require (editor.empty(), "Failed CLAP attachment left a child window");
        shutdown();
        return 0;
    }
    if (editor.mode == "--restore-size")
    {
        // CLAP permits restoring a saved size before set_parent, without adjust_size.
        require (gui->set_scale (plugin, 1.25) && gui->can_resize (plugin) && gui->set_size (plugin, 1300, 825),
                 "CLAP rejected the saved size before attachment");
        XResizeWindow (display, window, 1300, 825);
        XSync (display, False);
    }
    HostEGL egl;
    require (egl.start (display, editor.mode), "Cannot create the CLAP host EGL context");
    require (gui->set_parent (plugin, &parent) && gui->show (plugin), "CLAP editor attach failed");
    if (editor.mode == "--text-entry")
    {
        checkTextEntry (argc, argv, editor, libraryPath, factory, host, plugin, require);
        shutdown();
        return 0;
    }
    if (egl.enabled())
    {
        require (egl.preserved(), "CLAP changed host EGL state on attachment");
        plugin->on_main_thread (plugin);
        require (egl.preserved(), "CLAP drew into the host EGL context");
        require (gui->set_scale (plugin, 1.25) && egl.preserved(), "CLAP scaling disturbed host EGL");
        shutdown();
        require (egl.preserved() && editor.empty(), "CLAP did not restore the host after closing");
        return 0;
    }
    if (editor.mode == "--reparent")
    {
        plugin->on_main_thread (plugin);
        Window original = 0, current = 0;
        require (editor.hasChildren (1, &original), "Missing original CLAP editor");
        require (gui->set_parent (plugin, &parent) && editor.hasChildren (1, &current) && current == original,
                 "Repeating set_parent replaced or duplicated the editor");
        EditorTestWindow other;
        require (other.open (3, argv), "Could not create a second host window");
        parent.x11 = other.window;
        require (!gui->set_parent (plugin, &parent), "CLAP accepted a new parent while visible");
        plugin->on_main_thread (plugin);
        require (other.empty() && editor.hasChildren (1, &current) && current == original,
                 "Rejected set_parent lost the original editor or created another one");
        require (gui->hide (plugin) && editor.empty(), "CLAP did not release the first parent");
        context.window = other.window;
        require (gui->set_parent (plugin, &parent) && gui->show (plugin), "CLAP reattachment after hide failed");
        plugin->on_main_thread (plugin);
        require (other.hasChildren (1) && editor.empty(), "CLAP did not attach to the second parent");
        shutdown();
        require (editor.empty() && other.empty(), "CLAP left a child after reattachment");
        return 0;
    }
    if (editor.destroyBeforeCleanup)
    {
        plugin->on_main_thread (plugin);
        require (editor.hasChildren (1), "Missing embedded CLAP editor");
        editor.destroyParent();
        context.window = 0;
        if (editor.mode == "--destroy-parent-scale")
            require (!gui->set_scale (plugin, 1.25), "CLAP accepted scaling a destroyed editor");
        if (editor.mode != "--destroy-parent") plugin->on_main_thread (plugin);
        shutdown();
        require (editor.empty(), "CLAP left a window after the host destroyed its parent");
        return 0;
    }
    const auto* params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    require (params, "Missing parameter extension");
    auto value = [&] (clap_id id) {
        double result = 0;
        require (params->get_value (plugin, id, &result), "Cannot read parameter");
        return result;
    };
    auto pump = [&] (int ticks = 3, std::barrier<>* playback = nullptr) {
        XSync (display, False);
        for (int i = 0; i < ticks; ++i)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (18));
            if (playback) playback->arrive_and_wait();
            plugin->on_main_thread (plugin);
        }
    };
    auto move = [&] (int x, int y) {
        XTestFakeMotionEvent (display, -1, 24 + x, 24 + y, 0);
        pump();
    };
    auto press = [&] (int button = 1) {
        XTestFakeButtonEvent (display, button, True, 0);
        XTestFakeButtonEvent (display, button, False, 10);
    };
    auto click = [&] (int x, int y) {
        move (x, y);
        press();
        pump();
    };
    if (editor.mode == "--preset-names")
    {
        // Equal-length names must produce distinct glyphs in the LCD even on
        // a system with no Japanese fonts. Keep all the sound settings identical.
        const std::string names[] = { "\xe6\xa1\x9c", "\xe8\x93\xae" }; // U+685C, U+84EE
        for (const auto& name : names)
        {
            std::string xml (softlotus::factoryXML.front());
            xml.replace (xml.find ("Soft Lotus"), 10, name);
            std::ofstream (libraryPath / (name + ".xml"), std::ios::binary) << xml;
        }
        pump();
        const auto select = [&] (int row) {
            click (340, 29);
            pump (18);
            move (373, 74); // User
            pump (12);
            click (426, 74 + 16 * row);
            pump (15);
            move (600, 100);
            CLAPState state;
            require (state.save (plugin) && checkedSession (state.bytes).session.user.name.data() == names[row],
                     "Wrong user preset selected");
            auto* image = XGetImage (display, window, 222, 12, 260, 34, AllPlanes, ZPixmap);
            require (image != nullptr, "Cannot read preset name display");
            std::string pixels (image->data, image->bytes_per_line * image->height);
            XDestroyImage (image);
            return pixels;
        };
        const auto first = select (0);
        require (first != select (1), "Japanese preset names render identically");
        shutdown();
        return 0;
    }
    auto key = [&] (KeySym symbol) {
        const auto code = XKeysymToKeycode (display, symbol);
        XTestFakeKeyEvent (display, code, True, 0);
        XTestFakeKeyEvent (display, code, False, 0);
    };
    auto size = [&] (unsigned width, unsigned height) {
        uint32_t w = 0, h = 0;
        require (gui->get_size (plugin, &w, &h) && w == width && h == height, "Unexpected CLAP editor size");
    };
    if (editor.mode == "--restore-size" || editor.mode == "--hidden-size" || context.denyResize)
    {
        pump();
        if (editor.mode == "--hidden-size")
        {
            require (gui->hide (plugin) && editor.empty(), "CLAP could not hide the editor");
            uint32_t width = 1100, height = 750;
            require (gui->adjust_size (plugin, &width, &height) && width == 1100 && height == 750,
                     "Unexpected CLAP size constraint while hidden");
            XResizeWindow (display, window, width, height);
            require (gui->set_size (plugin, width, height), "CLAP rejected a resize while hidden");
            size (width, height);
            require (editor.empty() && gui->show (plugin), "CLAP could not show the resized editor");
            pump();
            size (width, height);
            require (editor.fitsParent (width, height), "CLAP lost the size set while hidden");
        }
        else if (context.denyResize)
        {
            require (!gui->set_scale (plugin, 1.25) && context.resizeRequests == 1,
                     "CLAP accepted a scale denied by the host");
            click (881, 29); // Advanced normally requests a taller window.
            size (960, 552);
            require (context.resizeRequests == 2 && editor.fitsParent (960, 552),
                     "CLAP did not respect a rejected Advanced resize");
            constexpr auto mix = fxID (softlotus::effects::outputMix);
            const auto before = value (mix);
            move (798, 496); // Output Mix is the last row at minimum height.
            press (5);
            pump();
            require (value (mix) < before, "Advanced bottom row was inaccessible after resize rejection");
            XResizeWindow (display, window, 1100, 750);
            require (gui->set_size (plugin, 1100, 750), "CLAP refused a later host-driven resize");
            pump();
            size (1100, 750);
            require (context.resizeRequests == 2 && editor.fitsParent (1100, 750),
                     "CLAP requested a redundant resize or lost the new host size");
        }
        else
        {
            size (1300, 825);
            require (!context.resizeRequests && editor.fitsParent (1300, 825),
                     "CLAP changed the saved size on first display");
        }
        shutdown();
        require (editor.empty(), "CLAP left a child after resizing");
        return 0;
    }
    auto headerPixels = [&] (int x, unsigned width) {
        auto* image = XGetImage (display, window, x, 12, width, 34, AllPlanes, ZPixmap);
        require (image != nullptr, "Cannot read the header");
        std::string pixels (image->data, image->bytes_per_line * image->height);
        XDestroyImage (image);
        return pixels;
    };
    auto checkAbout = [&] (int height) {
        CLAPState before, after;
        require (before.save (plugin), "Cannot snapshot the sound before About");
        const auto original = headerPixels (24, 142);
        click (40, 29);
        const auto dimmed = headerPixels (24, 142);
        require (dimmed != original, "Clicking the lotus icon did not open About");
        move (480, height / 2);
        press (4);
        pump();
        require (headerPixels (24, 142) == dimmed, "Moving away dismissed About");
        key (XK_Escape);
        pump();
        require (headerPixels (24, 142) == original, "Escape did not dismiss About");
        click (108, 29);
        require (headerPixels (24, 142) == dimmed, "The wordmark did not reopen About");
        click (707, height / 2 - 127);
        require (headerPixels (24, 142) == original, "The About close button did not work");
        click (40, 29);
        click (648, 29); // Would change the comparison side if the click leaked through.
        require (headerPixels (24, 142) == original, "Clicking the backdrop did not dismiss About");
        require (after.save (plugin) && before.bytes == after.bytes, "About changed the session");
    };
    pump();
    size (960, 552);
    checkAbout (552);
    using namespace softlotus::effects;
    // Record the event order per host parameter, including both bindings of compound controls.
    using EventLog = std::array<std::string, fxID (fxParameterCount)>;
    auto readEvents = [&] (int capacity = -1, double* lastValue = nullptr) {
        struct Sink { int remaining; double* lastValue; EventLog log; };
        Sink sink { capacity, lastValue, {} };
        clap_input_events_t empty { nullptr, [] (const clap_input_events_t*) { return 0u; }, nullptr };
        clap_output_events_t events { &sink, [] (const clap_output_events_t* list, const clap_event_header_t* e) {
            auto& out = *static_cast<Sink*> (list->ctx);
            if (out.remaining == 0) return false;
            if (out.remaining > 0) --out.remaining;
            if (e->space_id != CLAP_CORE_EVENT_SPACE_ID) return true;
            const bool change = e->type == CLAP_EVENT_PARAM_VALUE;
            if (!change && e->type != CLAP_EVENT_PARAM_GESTURE_BEGIN && e->type != CLAP_EVENT_PARAM_GESTURE_END)
                return true;
            const auto id = change ? reinterpret_cast<const clap_event_param_value_t*> (e)->param_id
                                   : reinterpret_cast<const clap_event_param_gesture_t*> (e)->param_id;
            if (change && out.lastValue) *out.lastValue = reinterpret_cast<const clap_event_param_value_t*> (e)->value;
            if (id < fxID (fxParameterCount))
                out.log[id] +=
                    change ? 'V' : e->type == CLAP_EVENT_PARAM_GESTURE_BEGIN ? 'B' : 'E';
            return true;
        } };
        params->flush (plugin, &empty, &events);
        return sink.log;
    };
    auto checkSingleEdit = [&] (clap_id id, bool clicked = false) {
        const auto gesture = readEvents()[id];
        // The first click can open text entry or start a double-click without editing the value.
        if (gesture == "BVE" || (clicked && gesture == "BEBVE")) return;
        std::cerr << "Parameter " << id << " events: " << gesture << '\n';
        require (false, "Expected a single value within a complete host gesture");
    };
    auto checkDrag = [&] (const std::string& gesture) {
        require (gesture.size() >= 4 && gesture.front() == 'B' && gesture.back() == 'E'
                 && gesture.find_first_not_of ('V', 1) == gesture.size() - 1,
                 "Drag gesture was split or ignored");
    };
    auto checkFactoryRecall = [&] (auto recall) {
        readEvents();
        context.rescan = 0;
        context.dirty = false;
        recall();
        require ((context.rescan & CLAP_PARAM_RESCAN_VALUES) && context.dirty,
                 "Factory recall did not refresh host values and mark the session dirty");
        require (readEvents() == EventLog {}, "Factory navigation emitted individual automation events");
    };
    auto stepFactory = [&] (int x) {
        checkFactoryRecall ([&] { click (x, 29); pump (18); });
    };
    auto checkNavigation = [&] (int right) {
        stepFactory (right - 17);
        require (std::abs (value (fxID (shimmer)) - .68) < 1e-6, "Next did not recall Lotus Choir");
        stepFactory (right - 51);
        require (std::abs (value (fxID (shimmer))) < 1e-6, "Previous did not recall Soft Lotus");
    };
    auto undoPreset = [&] {
        context.dirty = false;
        click (487, 29);
        pump (18);
        require (context.dirty, "Preset undo did not mark the session dirty");
    };
    readEvents();
    // State restore must supersede a queued host change even without a UI tick.
    CLAPState initial;
    require (initial.save (plugin), "Cannot save initial editor state");
    auto automate = [&] (clap_id id, double amount, bool acceptOutput = true) {
        clap_event_param_value_t event {};
        event.header = { sizeof (event), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
        event.param_id = id;
        event.value = amount;
        event.note_id = event.port_index = event.channel = event.key = -1;
        clap_input_events_t in { &event, [] (const clap_input_events_t*) { return 1u; },
            [] (const clap_input_events_t* list, uint32_t) {
                return &static_cast<const clap_event_param_value_t*> (list->ctx)->header;
            } };
        clap_output_events_t out { &acceptOutput, [] (const clap_output_events_t* events, const clap_event_header_t*) {
            return *static_cast<bool*> (events->ctx);
        } };
        params->flush (plugin, &in, &out);
    };
    auto wheelShimmer = [&] (double expected) {
        move (708, 238);
        press (4);
        pump();
        require (std::abs (value (fxID (shimmer)) - expected) < 1e-6, "Wheel used an obsolete Shimmer value");
    };
    auto resetEditor = [&] {
        require (initial.load (plugin), "Cannot reset editor state");
        pump (8);
    };
    // Hold an active audio callback between two host events. The later
    // wheel edit must survive without dropping automation on another lane.
    require (plugin->activate (plugin, 48000, 1, 256), "Editor automation activation failed");
    float left[256] {}, right[256] {};
    float* channels[] { left, right };
    clap_audio_buffer_t io { channels, nullptr, 2, 0, 0 };
    clap_process_t block {};
    block.frames_count = 256;
    block.audio_inputs = block.audio_outputs = &io;
    block.audio_inputs_count = block.audio_outputs_count = 1;
    for (bool flush : { false, true })
    {
        PausedClapEvents incoming (fxID (shimmer), 0., fxID (outputMix), .8);
        incoming.points[0].header.flags = CLAP_EVENT_IS_LIVE;
        if (!flush) incoming.points[1].header.time = 128;
        double sent = -1.;
        clap_output_events_t sink { &sent, [] (const clap_output_events_t* list, const clap_event_header_t* event) {
            if (event->type == CLAP_EVENT_PARAM_VALUE)
            {
                const auto& change = *reinterpret_cast<const clap_event_param_value_t*> (event);
                if (change.param_id == fxID (shimmer)) *static_cast<double*> (list->ctx) = change.value;
            }
            return true;
        } };
        block.in_events = &incoming.events;
        block.out_events = &sink;
        std::thread audio ([&] {
            if (flush) params->flush (plugin, &incoming.events, &sink);
            else
            {
                require (plugin->start_processing (plugin), "Editor automation start failed");
                require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR, "Editor automation failed");
                plugin->stop_processing (plugin);
            }
        });
        incoming.paused.arrive_and_wait();
        wheelShimmer (.01);
        incoming.paused.arrive_and_wait();
        audio.join();
        require (std::abs (sent - .01) < 1e-6 && std::abs (value (fxID (shimmer)) - sent) < 1e-6,
                 "An older host event reverted a manual Shimmer edit");
        require (std::abs (value (fxID (outputMix)) - .8) < 1e-6, "Editing Shimmer discarded Mix automation");
        CLAPState saved;
        require (saved.save (plugin), "Cannot save the manual edit");
        const double stored = checkedSession (saved.bytes).active[fxID (shimmer)];
        require (std::abs (stored - 1.) < 1e-6, "Saved Shimmer disagrees with the host");
        resetEditor();
    }
    // Change programs, turn Mix and switch tabs while Shimmer is automated.
    // Synchronize before each display tick, outside process().
    {
        std::barrier<> playback { 2 };
        std::jthread audio ([&] (std::stop_token stop) {
            clap_event_param_value_t point {};
            point.header = { sizeof (point), 0, CLAP_CORE_EVENT_SPACE_ID, CLAP_EVENT_PARAM_VALUE, 0 };
            point.param_id = fxID (shimmer);
            point.note_id = point.port_index = point.channel = point.key = -1;
            clap_input_events_t events { &point, [] (const clap_input_events_t*) { return 1u; },
                [] (const clap_input_events_t* list, uint32_t) {
                    return &static_cast<const clap_event_param_value_t*> (list->ctx)->header;
                } };
            clap_output_events_t sink { nullptr, [] (const clap_output_events_t*, const clap_event_header_t*) { return true; } };
            block.in_events = &events;
            block.out_events = &sink;
            require (plugin->start_processing (plugin), "Cannot start live editor playback");
            for (;;)
            {
                playback.arrive_and_wait();
                if (stop.stop_requested()) break;
                for (int j = 0; j < 4; ++j)
                {
                    point.value = j * .25;
                    for (auto* channel : channels) std::fill_n (channel, block.frames_count, 0.f);
                    left[0] = right[0] = .25f;
                    block.steady_time += block.frames_count;
                    require (plugin->process (plugin, &block) != CLAP_PROCESS_ERROR, "Live editor playback failed");
                }
            }
            plugin->stop_processing (plugin);
        });
        const auto duringPlayback = [&] (int x, int y = 29, int button = 1) {
            move (x, y);
            press (button);
            pump (4, &playback);
        };
        duringPlayback (555); // Next
        require (std::abs (value (fxID (delayMix)) - .44) < 1e-6, "Live automation blocked Lotus Choir");
        duringPlayback (521); // Previous
        require (std::abs (value (fxID (delayMix)) - .70) < 1e-6, "Live automation blocked Soft Lotus");
        duringPlayback (860, 238, 5); // Mix wheel
        require (std::abs (value (fxID (outputMix)) - .99) < 1e-6, "Live automation lost a Mix edit");
        duringPlayback (881); // Advanced
        size (960, 860);
        duringPlayback (800); // Basic
        size (960, 552);
        audio.request_stop();
        playback.arrive_and_wait();
        audio.join();
    }
    plugin->deactivate (plugin);
    pump (8);
    wheelShimmer (.76);
    checkSingleEdit (fxID (shimmer));
    resetEditor();
    // A burst on one lane must not displace an update on another lane.
    for (int i = 0; i < 1024; ++i) automate (fxID (outputMix), (i % 100) * .01);
    automate (fxID (shimmer), .8);
    pump (8);
    wheelShimmer (.81);
    checkSingleEdit (fxID (shimmer));
    resetEditor();
    // Host updates while the knob is held must take effect after release.
    move (708, 238);
    XTestFakeButtonEvent (display, 1, True, 0);
    pump (8);
    automate (fxID (shimmer), .8);
    pump (8);
    XTestFakeButtonEvent (display, 1, False, 0);
    pump (8);
    readEvents();
    wheelShimmer (.81);
    checkSingleEdit (fxID (shimmer));
    resetEditor();
    // Simulate a full host output list at every boundary of a gesture.
    for (int capacity : { 0, 1, 2 })
    {
        wheelShimmer (.01);
        context.flushRequests = 0;
        const auto head = readEvents (capacity)[fxID (shimmer)];
        pump (8);
        require (context.flushRequests > 0, "Rejected event did not request another flush");
        const auto tail = readEvents()[fxID (shimmer)];
        require (static_cast<int> (head.size()) == capacity && head + tail == "BVE",
                 "Full event list lost or duplicated a gesture");
        require (readEvents() == EventLog {}, "Accepted events were replayed");
        resetEditor();
    }
    // While waiting to retry Shimmer, the host replaces it. Keep the Mix
    // gesture and the next manual Shimmer edit, even with the queue blocked.
    wheelShimmer (.01);
    require (readEvents (1)[fxID (shimmer)] == "B", "Missing begin before automation");
    move (860, 238);
    press (5);
    pump();
    automate (fxID (shimmer), .8, false);
    pump (8);
    require (std::abs (value (fxID (shimmer)) - .8) < 1e-6, "Host change lost while waiting to retry");
    wheelShimmer (.81);
    double latestEdit = -1.;
    const auto retried = readEvents (-1, &latestEdit);
    require (retried[fxID (shimmer)] == "EBVE" && retried[fxID (outputMix)] == "BVE"
             && std::abs (latestEdit - .81) < 1e-6, "Automation superseded the wrong queued edit");
    resetEditor();
    wheelShimmer (.01);
    require (readEvents (1)[fxID (shimmer)] == "B", "Missing begin before state load");
    resetEditor();
    require (readEvents()[fxID (shimmer)] == "E", "State load replayed a rejected value or lost its end");
    // Exhaust the 512-event UI queue mid-gesture and keep editing without
    // servicing flush requests. The final value and end must still arrive.
    for (bool restore : { false, true })
    {
        move (708, 238);
        for (int i = 0; i < 172; ++i)
        {
            const int button = i % 2 ? 5 : 4;
            XTestFakeButtonEvent (display, button, True, 0);
            XTestFakeButtonEvent (display, button, False, 0);
        }
        pump (12);
        const auto head = readEvents()[fxID (shimmer)];
        require (head.size() == 512 && head.ends_with ("BV"), "Expected a saturated edit queue");
        context.flushRequests = 0;
        if (restore) resetEditor();
        else pump (8);
        require (context.flushRequests > 0, "Deferred edit did not request another flush");
        double latest = -1;
        const auto tail = readEvents (-1, &latest)[fxID (shimmer)];
        require (restore ? tail == "E" : tail == "VE" && std::abs (latest) < 1e-6,
                 "Queue overflow lost the final edit, replayed an obsolete value or left a gesture open");
    }
    automate (fxID (shimmer), .8);
    require (initial.load (plugin), "Cannot restore with a pending UI update");
    pump (12);
    wheelShimmer (.01);
    // Delay the host's flush across a factory change and a subsequent valid edit.
    click (555, 29);
    pump (18);
    wheelShimmer (.69);
    require (readEvents()[fxID (shimmer)] == "BEBVE", "Factory recall replayed or discarded the wrong edit");
    wheelShimmer (.70);
    require (initial.load (plugin), "Cannot restore with a pending host edit");
    require (readEvents()[fxID (shimmer)] == "BE", "Restored session sent an obsolete value to the host");
    automate (fxID (shimmer), .4);
    pump (12);
    wheelShimmer (.41);
    auto invalid = initial;
    invalid.bytes.pop_back();
    require (!invalid.load (plugin), "Accepted an incomplete state during an edit");
    checkSingleEdit (fxID (shimmer));
    require (initial.load (plugin), "Cannot reset initial editor state");
    pump (12);
    click (404, 324);
    for (auto symbol : { XK_5, XK_comma, XK_6, XK_Return }) key (symbol);
    pump (10);
    double expectedDecay = 0;
    require (params->text_to_value (plugin, softlotus::decay, "5.6", &expectedDecay)
                 && std::abs (value (softlotus::decay) - expectedDecay) < 1e-6,
             "Basic Decay ignored the decimal comma");
    checkSingleEdit (softlotus::decay, true);
    move (860, 238);
    press (4);
    pump();
    require (readEvents() == EventLog {}, "Scrolling past full Mix emitted a gesture");
    press (5);
    pump();
    checkSingleEdit (fxID (outputMix));
    checkNavigation (572);
    const double speed = value (fxID (symSpeed)), depth = value (fxID (symDepth));
    const double modMix = value (fxID (symMix));
    // Accumulate sub-percent movements across display ticks while the label is rounded.
    const auto shift = XKeysymToKeycode (display, XK_Shift_L);
    move (100, 238);
    XTestFakeKeyEvent (display, shift, True, 0);
    XTestFakeButtonEvent (display, 1, True, 0);
    pump();
    for (int i = 0; i < 32; ++i)
    {
        XTestFakeRelativeMotionEvent (display, 0, -1, 0);
        pump (2);
    }
    XTestFakeButtonEvent (display, 1, False, 0);
    XTestFakeKeyEvent (display, shift, False, 0);
    pump();
    auto checkModulation = [&] (bool reset) {
        require (value (fxID (symSpeed)) == speed && value (fxID (symDepth)) == depth,
                 "Modulation changed Speed or Depth");
        const double mix = value (fxID (symMix));
        require (reset ? std::abs (mix - modMix) < 1e-6 : mix > modMix, "Unexpected Modulation Mix");
    };
    checkModulation (false);
    checkDrag (readEvents()[fxID (symMix)]);
    move (100, 238);
    press();
    press();
    pump (18);
    checkModulation (true);
    checkSingleEdit (fxID (symMix), true);
    press (4);
    pump();
    checkModulation (false);
    checkSingleEdit (fxID (symMix));
    press();
    press();
    pump();
    checkModulation (true);
    checkSingleEdit (fxID (symMix), true);

    const auto feedback = value (softlotus::feedback);
    move (252, 238);
    press (5);
    pump();
    require (std::abs (value (fxID (delayMix)) - .69) < 1e-6 && value (softlotus::feedback) == feedback,
             "Echo must edit only Delay Mix");
    checkSingleEdit (fxID (delayMix));
    press();
    press();
    pump();
    require (std::abs (value (fxID (delayMix)) - .70) < 1e-6, "Echo reset failed");
    checkSingleEdit (fxID (delayMix), true);

    const auto high = value (fxID (eqHigh)), low = value (fxID (eqLow)), hf = value (fxID (reverbHigh));
    move (556, 238);
    for (int i = 0; i < 6; ++i)
    {
        press (5);
        pump();
        checkSingleEdit (fxID (reverbHigh));
    }
    require (value (fxID (eqHigh)) == high && value (fxID (eqLow)) == low
             && std::abs (value (fxID (reverbHigh)) - 3. / 9.) < 1e-6,
             "Tone must step through High Decay without changing EQ");
    press();
    press();
    pump();
    require (std::abs (value (fxID (eqHigh)) - high) < 1e-6 && std::abs (value (fxID (eqLow)) - low) < 1e-6
             && std::abs (value (fxID (reverbHigh)) - hf) < 1e-6, "Tone reset missed a parameter");

    checkSingleEdit (fxID (reverbHigh), true);
    move (708, 238);
    press (4);
    pump();
    require (value (fxID (shimmer)) > 0, "Shimmer wheel ignored");
    checkSingleEdit (fxID (shimmer));
    press();
    press();
    pump();
    require (value (fxID (shimmer)) == 0., "Shimmer reset failed");
    checkSingleEdit (fxID (shimmer), true);

    // Edit A, compare to the initial sound, copy to B, then reload the same factory preset on B.
    const double decay = value (softlotus::decay);
    move (404, 238);
    press (4);
    pump();
    const double edited = value (softlotus::decay);
    require (edited != decay, "Decay wheel ignored");
    checkSingleEdit (softlotus::decay);
    // Shift-wheel should make a smaller change on continuous parameters.
    XTestFakeKeyEvent (display, shift, True, 0);
    press (4);
    XTestFakeKeyEvent (display, shift, False, 0);
    pump();
    const double fine = value (softlotus::decay) - edited;
    require (fine > 0 && fine < edited - decay, "Shift-wheel did not make a fine adjustment");
    XTestFakeKeyEvent (display, shift, True, 0);
    press (5);
    XTestFakeKeyEvent (display, shift, False, 0);
    pump();
    click (648, 29);
    require (std::abs (value (softlotus::decay) - decay) < 1e-6, "B did not start from the preset");
    click (606, 29);
    require (std::abs (value (softlotus::decay) - edited) < 1e-6, "A lost its edit");
    click (706, 29);
    pump (12);
    click (648, 29);
    require (std::abs (value (softlotus::decay) - edited) < 1e-6, "Copy to B failed");
    auto openSubmenu = [&] (int row) {
        click (340, 29);
        pump (18);
        move (373, row);
        pump (12);
    };
    auto selectFirst = [&] (int row) {
        openSubmenu (row);
        click (426, row);
        pump (12);
    };
    readEvents();
    selectFirst (58); // Factory > Soft Lotus
    require (std::abs (value (softlotus::decay) - decay) < 1e-6, "Factory reselection lost the original value");
    checkSingleEdit (softlotus::decay);
    click (606, 29);
    require (std::abs (value (softlotus::decay) - edited) < 1e-6, "Reloading B affected A");

    // B holds a same-slot undo. Browse two factory programs on A, then
    // recover both edits independently, including a new edit on B.
    CLAPState beforeBrowsing;
    require (beforeBrowsing.save (plugin), "Cannot save the A/B edits");
    wheelShimmer (.01);
    checkNavigation (572);
    const auto undoIcon = headerPixels (477, 20);
    undoPreset();
    require (std::abs (value (softlotus::decay) - edited) < 1e-6 && std::abs (value (fxID (shimmer)) - .01) < 1e-6,
             "Browsing unedited programs lost the edited sound on A");
    checkSingleEdit (fxID (shimmer));
    move (40, 29);
    const auto noUndo = headerPixels (477, 20);
    require (noUndo != undoIcon, "A consumed undo remained visible");
    click (648, 29);
    wheelShimmer (.01);
    undoPreset();
    require (std::abs (value (softlotus::decay) - edited) < 1e-6 && value (fxID (shimmer)) == 0.,
             "A preset change on A replaced the same-slot undo on B");
    undoPreset();
    require (std::abs (value (softlotus::decay) - decay) < 1e-6 && std::abs (value (fxID (shimmer)) - .01) < 1e-6,
             "Undo discarded a newer edit on B");
    require (beforeBrowsing.load (plugin), "Cannot restore the A/B edits");
    pump (8);
    click (648, 29);
    require (headerPixels (477, 20) == noUndo, "A session restore retained the old undo on B");
    click (606, 29);

    auto menu = [&] (int y) {
        click (340, 29);
        pump (18);
        click (340, y);
        pump (12);
    };
    // A host can load another user preset while a name is being entered.
    menu (94);
    for (auto symbol : { XK_o, XK_t, XK_h, XK_e, XK_r, XK_Return }) key (symbol);
    pump (10);
    const auto otherFile = libraryPath / "other.xml";
    CLAPState otherUser;
    require (std::filesystem::exists (otherFile) && otherUser.save (plugin), "Cannot save second user preset");

    menu (94); // Save As
    for (auto symbol : { XK_t, XK_e, XK_s, XK_t, XK_Return }) key (symbol);
    pump (10);
    const auto saved = libraryPath / "test.xml";
    require (std::filesystem::exists (saved), "Save As failed");
    CLAPState originalUser;
    require (originalUser.save (plugin), "Cannot save original user preset");
    const auto checkStaleName = [&] (int row, CLAPState& recalled) {
        menu (row);
        key (XK_End);
        key (XK_a);
        pump (5);
        require (recalled.load (plugin), "Cannot restore the session during name entry");
        pump (8);
        context.dirty = false;
        key (XK_Return);
        pump (10);
        CLAPState after;
        require (std::filesystem::exists (saved) && std::filesystem::exists (otherFile)
                 && !std::filesystem::exists (libraryPath / "testa.xml")
                 && !std::filesystem::exists (libraryPath / "a.xml") && !context.dirty
                 && after.save (plugin) && after.bytes == recalled.bytes,
                 "A stale name entry changed the library or the recalled session");
        require (originalUser.load (plugin), "Cannot restore original user preset");
        pump (8);
    };
    checkStaleName (126, otherUser); // Rename
    checkStaleName (94, otherUser); // Save As
    // Both sides can reference the same file, even with identical values.
    click (706, 29); // Copy A to B
    pump (12);
    click (648, 29);
    CLAPState otherSide;
    require (otherSide.save (plugin) && originalUser.load (plugin), "Cannot prepare opposite user side");
    pump (8);
    checkStaleName (126, otherSide);
    // Another instance can change a sound between opening the menu and selecting it.
    wheelShimmer (.01);
    CLAPState editedUser, recoveredUser;
    require (editedUser.save (plugin), "Cannot save the edited user sound");
    openSubmenu (74);
    {
        std::ifstream in (otherFile);
        std::string xml (std::istreambuf_iterator<char> (in), {});
        in.close();
        constexpr std::string_view original = "<shimmer>0</shimmer>";
        const auto offset = xml.find (original);
        require (offset != xml.npos, "Missing Shimmer in the saved user preset");
        xml.replace (offset, original.size(), "<shimmer>50</shimmer>");
        std::ofstream (otherFile) << xml;
    }
    click (426, 74);
    pump (12);
    require (std::abs (value (fxID (shimmer)) - .5) < 1e-6, "Menu recalled an obsolete user sound");
    undoPreset();
    require (recoveredUser.save (plugin) && recoveredUser.bytes == editedUser.bytes,
             "Undo failed to restore the user sound and its reference");
    require (originalUser.load (plugin), "Cannot restore original user preset after menu recall");
    pump (8);
    std::filesystem::remove (otherFile);
    // Match the factory sound while keeping the user reference. Selecting
    // Factory now changes only the session, with no parameter edits to send.
    move (404, 238);
    press();
    press();
    pump (10);
    require (std::abs (value (softlotus::decay) - decay) < 1e-6, "Decay reset failed");
    checkFactoryRecall ([&] { selectFirst (58); });
    selectFirst (74);
    require (std::abs (value (softlotus::decay) - edited) < 1e-6, "User preset recall failed");
    move (404, 238);
    press (4);
    pump();
    const double updated = value (softlotus::decay);
    require (updated != edited, "User edit failed");
    menu (110); // Save
    move (404, 238);
    press (5);
    pump();
    require (value (softlotus::decay) != updated, "Second user edit failed");
    selectFirst (74); // User > test
    require (std::abs (value (softlotus::decay) - updated) < 1e-6, "User reselection lost the saved value");
    menu (126); // Rename
    key (XK_End);
    key (XK_a);
    key (XK_Return);
    pump (10);
    require (!std::filesystem::exists (saved) && std::filesystem::exists (libraryPath / "testa.xml"),
             "Rename failed");

    // GTK runs a modal loop. Answer only the named confirmation on the private display.
    std::jthread confirm ([testDisplay = editor.name] (std::stop_token stop) {
        auto* d = XOpenDisplay (testDisplay);
        if (!d) return;
        for (int attempt = 0; attempt < 100 && !stop.stop_requested(); ++attempt)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (100));
            Window root, parent, *children = nullptr;
            unsigned count = 0;
            XQueryTree (d, DefaultRootWindow (d), &root, &parent, &children, &count);
            for (unsigned i = 0; i < count; ++i)
            {
                char* name = nullptr;
                XWindowAttributes attrs {};
                XGetWindowAttributes (d, children[i], &attrs);
                if (attrs.map_state != IsViewable || !XFetchName (d, children[i], &name)) continue;
                const bool match = std::strcmp (name, "Delete preset") == 0;
                XFree (name);
                if (!match) continue;
                XSetInputFocus (d, children[i], RevertToParent, CurrentTime);
                const auto alt = XKeysymToKeycode (d, XK_Alt_L), yes = XKeysymToKeycode (d, XK_y);
                XTestFakeKeyEvent (d, alt, True, 0);
                XTestFakeKeyEvent (d, yes, True, 0);
                XTestFakeKeyEvent (d, yes, False, 0);
                XTestFakeKeyEvent (d, alt, False, 0);
                XFlush (d);
                XFree (children);
                XCloseDisplay (d);
                return;
            }
            XFree (children);
        }
        XCloseDisplay (d);
    });
    menu (142); // Delete
    confirm.request_stop();
    confirm.join();
    for (const auto& entry : std::filesystem::directory_iterator (libraryPath))
        require (entry.path().filename() == ".softlotus.lock", "Delete left a preset or temporary file behind");

    click (881, 29);
    size (960, 860);
    checkAbout (860);
    require (std::abs (value (softlotus::decay) - updated) < 1e-6, "View change affected sound");
    CLAPState snapshot;
    require (snapshot.save (plugin), "Cannot save A/B state");
    readEvents();
    click (885, 526);
    for (auto symbol : { XK_1, XK_5, XK_Return }) key (symbol);
    pump (10);
    checkSingleEdit (softlotus::preDelay, true);
    click (275, 202);
    for (auto symbol : { XK_minus, XK_3, XK_0, XK_comma, XK_6, XK_Return }) key (symbol);
    pump (10);
    require (std::abs (value (fxID (compThreshold)) - 17. / 42.) < 1e-6,
             "Advanced Threshold should round -30,6 to -31 dB");
    click (146, 100);
    require (value (fxID (compOn)) == 0., "Signal flow did not bypass COMP");
    const auto threshold = value (fxID (compThreshold));
    click (221, 202);
    require (value (fxID (compThreshold)) == threshold, "Disabled threshold was editable");
    click (286, 160);
    require (value (fxID (compOn)) == 1., "COMP switch did not re-enable processing");
    readEvents();

    // The slider owns both the base threshold and the trim. The host should
    // see one continuous edit per parameter even when the drag crosses -48 dB.
    move (190, 202);
    XTestFakeButtonEvent (display, 1, True, 0);
    for (int x : { 182, 170, 160, 155, 151 }) move (x, 202);
    XTestFakeButtonEvent (display, 1, False, 0);
    pump();
    const auto drag = readEvents();
    for (auto id : { compThreshold, thresholdTrim }) checkDrag (drag[fxID (id)]);

    move (190, 202);
    press (4);
    pump();
    const auto wheel = readEvents();
    require (!wheel[fxID (compThreshold)].empty() || !wheel[fxID (thresholdTrim)].empty(), "Threshold wheel ignored");
    for (auto id : { compThreshold, thresholdTrim })
        require (wheel[fxID (id)].empty() || wheel[fxID (id)] == "BVE", "Unbalanced threshold wheel gesture");

    auto checkEdit = [&] (std::initializer_list<FXParameter> ids) {
        const auto log = readEvents();
        for (auto id : ids)
        {
            const auto& gesture = log[fxID (id)];
            if (gesture != "BVE") std::cerr << fxSpecs[id].id << " events: " << gesture << '\n';
            require (gesture == "BVE", "Expected one begin, value and end per changed parameter");
        }
    };
    auto choose = [&] (int x, int y, int firstRow, int index) {
        click (x, y);
        pump (18);
        click (x, firstRow + 16 * index);
        pump (12);
    };
    const auto manual = value (fxID (delayLeft));
    require (value (fxID (delaySync)) == 1., "Soft Lotus should open in Sync");
    click (835, 160);
    checkEdit ({ delaySync });
    require (value (fxID (delaySync)) == 0., "Cannot disable Sync");
    click (835, 160);
    checkEdit ({ delaySync });
    choose (825, 202, 235, 6);
    checkEdit ({ delayLeftNote });
    require (value (fxID (delayLeft)) == manual, "Note selection changed manual time");
    choose (230, 247, 280, 3);
    checkEdit ({ compInfiniteRatio });
    require (value (fxID (compInfiniteRatio)) == 1., "Infinite ratio unavailable");
    choose (230, 247, 280, 1);
    checkEdit ({ compRatio, compInfiniteRatio });
    require (value (fxID (compInfiniteRatio)) == 0. && std::abs (value (fxID (compRatio)) - 3. / 19.) < 1e-6, "Finite ratio failed");
    auto route = [&] (int row) { click (890, 100); click (708, 190 + 52 * row); };
    click (890, 100);
    click (146, 100);
    require (value (fxID (compOn)) == 1., "Closing routing toggled the stage behind it");
    require (value (fxID (reverbFirst)) == 1., "Soft Lotus should start with Reverb before Delay");
    route (0);
    checkEdit ({ reverbFirst });
    route (4);
    checkEdit ({ parallelOn });
    require (value (fxID (parallelOn)) == 1., "Parallel routing failed");
    const auto oldShare = value (fxID (reverbShare));
    move (805, 616);
    press (4);
    pump();
    const auto share = value (fxID (reverbShare));
    require (share != oldShare, "Parallel balance did not change");
    checkEdit ({ reverbShare });
    route (2);
    checkEdit ({ parallelOn, reverbFirst });
    require (value (fxID (parallelOn)) == 0. && value (fxID (reverbFirst)) == 1., "Reverse routing failed");
    click (770, 616);
    require (value (fxID (reverbShare)) == share, "Hidden parallel controls accepted an edit");
    choose (230, 616, 649, 3);
    checkEdit ({ reverbHigh });
    require (std::abs (value (fxID (reverbHigh)) - 3. / 9.) < 1e-6, "High Decay failed");
    click (800, 29);
    size (960, 552);
    move (556, 238);
    press (4);
    pump();
    checkEdit ({ reverbHigh });
    require (std::abs (value (fxID (reverbHigh)) - 4. / 9.) < 1e-6,
             "Basic Tone did not follow the Advanced High Decay selection");
    route (1);
    checkEdit ({ reverbFirst, modPre });
    route (5);
    checkEdit ({ parallelOn });
    require (value (fxID (reverbShare)) == share && value (fxID (modPre)) == 1.,
             "Basic parallel routing lost the stored balance or Symphonic position");
    route (0);
    checkEdit ({ parallelOn, modPre });
    route (2);
    checkEdit ({ reverbFirst });
    click (460, 100); // Reverse routing places Reverb before Delay.
    require (value (fxID (reverbOn)) == 0. && value (fxID (eqOn)) == 1., "Expected only Reverb bypassed");
    move (556, 238);
    press (5);
    pump();
    require (std::abs (value (fxID (reverbHigh)) - 4. / 9.) < 1e-6,
             "Tone must be disabled when Reverb is bypassed");
    move (708, 238);
    press (4);
    pump();
    require (value (fxID (shimmer)) == 0., "Shimmer must follow Reverb bypass");
    click (881, 29);
    const auto chainDelay = value (softlotus::preDelay), wetDelay = value (fxID (reverbDelay));
    click (808, 526);
    require (value (softlotus::preDelay) != chainDelay, "Chain PreDelay must work with Reverb off");
    click (200, 526);
    require (value (fxID (reverbDelay)) == wetDelay, "Reverb PreDelay must follow Reverb bypass");
    route (3);
    checkEdit ({ modPre });
    require (value (fxID (modPre)) == 1., "Routing did not place Symphonic first");
    require (snapshot.load (plugin), "A/B restore failed");
    pump (10);
    require (value (fxID (reverbFirst)) == 1. && value (fxID (modPre)) == 0., "State lost routing");
    click (648, 29);
    require (std::abs (value (softlotus::decay) - decay) < 1e-6, "State lost B");
    click (606, 29);
    require (std::abs (value (softlotus::decay) - updated) < 1e-6, "State lost A");
    XResizeWindow (display, window, 860, 720);
    require (gui->set_size (plugin, 860, 720), "Host resize rejected");
    pump();
    click (695, 29);
    size (860, 552);
    click (792, 29);
    size (860, 720);
    checkNavigation (472);
    context.rescan = 0;
    context.dirty = false;
    require (snapshot.load (plugin), "Cannot restore state after preset navigation");
    pump (10);
    require ((context.rescan & CLAP_PARAM_RESCAN_VALUES) && !context.dirty && readEvents() == EventLog {},
             "Host restore must refresh values without creating new edits");
    require (gui->set_scale (plugin, 2.), "HiDPI scale rejected");
    pump();
    size (1720, 1440);
    gui->hide (plugin);
    gui->destroy (plugin);
    require (gui->create (plugin, CLAP_WINDOW_API_X11, false) && gui->set_parent (plugin, &parent)
             && gui->show (plugin), "CLAP editor did not reopen");
    pump();
    size (1720, 1440);
    click (1390, 58);
    size (1720, 1104);
    require (std::abs (value (softlotus::decay) - updated) < 1e-6, "Reopening lost the current sound");
    gui->hide (plugin);
    gui->destroy (plugin);
    plugin->destroy (plugin);

    // A GUI-only host can omit its parameter extension. The plug-in should
    // still accept local edits and keep Undo across an editor reopen.
    host.get_extension = [] (const clap_host_t*, const char* id) -> const void* {
        return std::strcmp (id, CLAP_EXT_GUI) == 0 ? &hostGui : nullptr;
    };
    XResizeWindow (display, window, 960, 552);
    plugin = factory->create_plugin (factory, &host, descriptor->id);
    require (plugin && plugin->init (plugin), "GUI-only host initialization failed");
    gui = static_cast<const clap_plugin_gui_t*> (plugin->get_extension (plugin, CLAP_EXT_GUI));
    params = static_cast<const clap_plugin_params_t*> (plugin->get_extension (plugin, CLAP_EXT_PARAMS));
    auto openEditor = [&] {
        require (gui && params && gui->create (plugin, CLAP_WINDOW_API_X11, false)
                 && gui->set_parent (plugin, &parent) && gui->show (plugin), "GUI-only host could not open editor");
        pump (8);
    };
    openEditor();
    wheelShimmer (.01);
    click (555, 29);
    require (std::abs (value (fxID (shimmer)) - .68) < 1e-6, "GUI-only host could not recall Lotus Choir");
    gui->hide (plugin);
    gui->destroy (plugin);
    openEditor();
    click (487, 29);
    pump (8);
    require (std::abs (value (fxID (shimmer)) - .01) < 1e-6, "Reopening the editor lost the preset edit");
    gui->hide (plugin);
    shutdown();
}

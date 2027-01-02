#include "VST3AutomationTests.h"
#include "VST3Benchmark.h"
#include <algorithm>
#include <string>
#ifdef SOFTLOTUS_TEST_EDITOR
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"
#include "EditorTestWindow.h"
#include "HostEGL.h"
#include <X11/extensions/XTest.h>
#include <chrono>
#include <filesystem>
#else
struct EditorTestWindow;
#endif

namespace
{
void writeSession (MemoryStream& stream, std::vector<unsigned char> bytes, int32 bypass)
{
    require (stream.write (bytes.data(), static_cast<int32> (bytes.size()), nullptr) == kResultOk
             && stream.write (&bypass, sizeof (bypass), nullptr) == kResultOk
             && stream.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk, "Cannot prepare VST3 session");
}

int32 savedBypass (const MemoryStream& stream)
{
    int32 bypass;
    std::memcpy (&bypass, stream.getData() + vstSessionBytes (stream).size(), sizeof (bypass));
    return bypass;
}

#ifdef SOFTLOTUS_TEST_EDITOR
struct EditorFrame final : IPlugFrame
{
    explicit EditorFrame (EditorTestWindow& parent) : host (parent) { FUNKNOWN_CTOR }
    DECLARE_FUNKNOWN_METHODS
    EditorTestWindow& host;
    int requests = 0;
    bool deny = false;

    tresult PLUGIN_API resizeView (IPlugView* view, ViewRect* size) override
    {
        ++requests;
        if (deny) return kResultFalse;
        XResizeWindow (host.display, host.window, size->getWidth(), size->getHeight());
        XSync (host.display, False);
        return view->onSize (size);
    }
};
IMPLEMENT_FUNKNOWN_METHODS (EditorFrame, IPlugFrame, INLINE_UID_OF (IPlugFrame))

// Some hosts save undo state synchronously inside parameter gestures.
struct SessionHandler final : IComponentHandler
{
    explicit SessionHandler (IComponent& plugin) : component (plugin) { FUNKNOWN_CTOR }
    DECLARE_FUNKNOWN_METHODS
    using Bytes = std::vector<unsigned char>;
    IComponent& component;
    std::vector<Bytes> begins, values, ends;

    Bytes save() const
    {
        MemoryStream state;
        require (component.getState (&state) == kResultOk && state.getSize() > 0, "Cannot save VST3 editor state");
        const auto* data = reinterpret_cast<const unsigned char*> (state.getData());
        return { data, data + state.getSize() };
    }
    tresult PLUGIN_API beginEdit (ParamID) override { begins.push_back (save()); return kResultOk; }
    tresult PLUGIN_API performEdit (ParamID, ParamValue) override { values.push_back (save()); return kResultOk; }
    tresult PLUGIN_API endEdit (ParamID) override { ends.push_back (save()); return kResultOk; }
    tresult PLUGIN_API restartComponent (int32) override { return kResultOk; }
};
IMPLEMENT_FUNKNOWN_METHODS (SessionHandler, IComponentHandler, INLINE_UID_OF (IComponentHandler))

void checkEditorSession (IComponent& component, IEditController& controller, TimerLoop& loop, EditorTestWindow& editor)
{
    auto handler = owned (new SessionHandler (component));
    MemoryStream original, state;
    require (component.getState (&original) == kResultOk, "Cannot read the VST3 editor sound");
    writeSession (state, comparisonState (vstSessionBytes (original)), 0);
    require (component.setState (&state) == kResultOk
             && controller.setComponentHandler (handler) == kResultOk, "Cannot initialize VST3 editor comparison");
    const auto library = std::filesystem::path (std::getenv ("XDG_CONFIG_HOME")) / "Soft Lotus" / "Presets";
    std::filesystem::copy_file (library / "Factory" / "Soft Lotus.xml", library / "User" / "Soft Lotus.xml");
    auto pump = [&] (int ticks) {
        XSync (editor.display, False);
        while (ticks-- > 0)
        {
            std::this_thread::sleep_for (std::chrono::milliseconds (18));
            loop.timer->onTimer();
        }
    };
    auto click = [&] (int x, int y) {
        XTestFakeMotionEvent (editor.display, -1, 24 + x, 24 + y, 0);
        pump (2);
        XTestFakeButtonEvent (editor.display, 1, True, 0);
        XTestFakeButtonEvent (editor.display, 1, False, 10);
        pump (18);
    };
    auto check = [&] (auto action) {
        handler->begins.clear();
        handler->values.clear();
        handler->ends.clear();
        const auto before = handler->save();
        action();
        const auto after = handler->save();
        const auto n = handler->begins.size();
        require (n > 1 && before != after && n == handler->values.size() && n == handler->ends.size(),
                 "Expected multiple complete VST3 parameter gestures");
        for (size_t i = 0; i < n; ++i)
            require (handler->begins[i] == before && handler->values[i] == after && handler->ends[i] == after,
                     "A VST3 gesture exposed a partial preset or A/B state");
        return after;
    };
    pump (3);
    const auto beforeAbout = handler->save();
    click (40, 29);
    click (606, 29); // The backdrop should dismiss About without selecting A.
    require (handler->begins.empty() && beforeAbout == handler->save(), "About leaked a VST3 gesture");
    const auto onA = check ([&] { click (606, 29); }); // Switch from Bridge on B to edited Verse on A.
    check ([&] {
        click (340, 29);
        XTestFakeMotionEvent (editor.display, -1, 24 + 373, 24 + 74, 0);
        pump (12);
        click (426, 74); // User > Soft Lotus
    });
    require (check ([&] { click (487, 29); }) == onA, "VST3 Undo lost the edited sound or user reference");
}
#endif

void checkPlugin (const Module::PathChar* path, [[maybe_unused]] EditorTestWindow* editor = nullptr)
{
    Module module (path);
    auto factory = owned (module.symbol<IPluginFactory* (PLUGIN_API *)()> ("GetPluginFactory")());
    require (factory && factory->countClasses() == 1, "Unexpected number of VST3 classes");

    PFactoryInfo factoryInfo {};
    require (factory->getFactoryInfo (&factoryInfo) == kResultOk, "VST3 factory metadata is unavailable");
    require (std::string_view (factoryInfo.vendor) == "babab", "Unexpected VST3 vendor");
    require (std::string_view (factoryInfo.url) == "https://github.com/yasuyuki-baba/softlotus",
             "Unexpected VST3 project URL");
    require (std::string_view (factoryInfo.email).empty(), "Unexpected VST3 contact email");

    auto factory2 = getInterface<IPluginFactory2> (*factory, INLINE_UID_OF (IPluginFactory2));
    PClassInfo2 info {};
    require (factory2->getClassInfo2 (0, &info) == kResultOk
                 && std::string_view (info.version) == PLUG_VERSION_STR
                 && std::string_view (info.name) == "Soft Lotus Reverb", "Unexpected VST3 class");
    // The processor UID ends with the manufacturer and plug-in codes (BABA, Slts).
    constexpr TUID processorID = INLINE_UID (0xF2AEE70D, 0x00DE4F4E, 0x42414241, 0x536C7473);
    require (std::memcmp (info.cid, processorID, sizeof (TUID)) == 0, "Unexpected VST3 processor ID");

    const auto createComponent = [&] (FUnknown* host = nullptr)
    {
        void* result = nullptr;
        require (factory->createInstance (info.cid, INLINE_UID_OF (IComponent), &result) == kResultOk
                     && result != nullptr, "VST3 component could not be instantiated");
        auto component = owned (static_cast<IComponent*> (result));
        require (component->initialize (host) == kResultOk, "VST3 initialization failed");
        return component;
    };

#ifdef SOFTLOTUS_TEST_EDITOR
    if (editor)
    {
        // A missing host run loop would reject attachment before graphics initialization.
        auto loop = owned (new TimerLoop);
        auto component = createComponent (loop);
        auto controller = getInterface<IEditController> (*component, INLINE_UID_OF (IEditController));
        {
            auto view = owned (controller->createView (ViewType::kEditor));
            require (view && view->isPlatformTypeSupported (kPlatformTypeX11EmbedWindowID) == kResultTrue,
                     "VST3 X11 view unavailable");
            auto frame = owned (new EditorFrame (*editor));
            frame->deny = editor->mode == "--deny-resize";
            const bool restore = editor->mode == "--restore-size";
            HostEGL egl;
            require (egl.start (editor->display, editor->mode), "Cannot create the VST3 host EGL context");
            const bool useFrame = restore || frame->deny || egl.enabled();
            if (useFrame) require (view->setFrame (frame) == kResultOk, "Cannot set VST3 frame");
            if (restore)
            {
                ViewRect size (0, 0, 1100, 750);
                XResizeWindow (editor->display, editor->window, size.getWidth(), size.getHeight());
                XSync (editor->display, False);
                require (view->checkSizeConstraint (&size) == kResultOk && view->onSize (&size) == kResultOk,
                         "VST3 rejected the size before attachment");
            }
            const auto result = view->attached (reinterpret_cast<void*> (editor->window), kPlatformTypeX11EmbedWindowID);
            if (editor->reject)
                require (result == kResultFalse, "VST3 accepted an unsupported editor attachment");
            else
            {
                require (result == kResultOk && loop->timer && editor->hasChildren (1), "VST3 editor attach failed");
                require (egl.preserved(), "VST3 changed host EGL state on attachment");
                loop->timer->onTimer();
                if (editor->mode == "--session") checkEditorSession (*component, *controller, *loop, *editor);
                if (egl.enabled())
                {
                    require (egl.preserved(), "VST3 drew into the host EGL context");
                    auto scaler = getInterface<IPlugViewContentScaleSupport> (*view, INLINE_UID_OF (IPlugViewContentScaleSupport));
                    require (scaler->setContentScaleFactor (1.25f) == kResultOk && egl.preserved(),
                             "VST3 scaling disturbed host EGL");
                }
                auto checkSize = [&] (int width, int height) {
                    ViewRect size;
                    require (view->getSize (&size) == kResultOk && size.getWidth() == width && size.getHeight() == height
                             && editor->fitsParent (width, height), "VST3 size disagrees with the host frame");
                };
                auto clickTab = [&] (int x) {
                    XTestFakeMotionEvent (editor->display, -1, 24 + x, 24 + 29, 0);
                    XTestFakeButtonEvent (editor->display, 1, True, 0);
                    XTestFakeButtonEvent (editor->display, 1, False, 10);
                    XSync (editor->display, False);
                    loop->timer->onTimer();
                };
                if (restore)
                {
                    checkSize (1100, 750);
                    require (!frame->requests, "VST3 requested a resize on first display");
                    clickTab (1021); // Advanced
                    checkSize (1100, 860);
                    clickTab (940); // Basic keeps the height restored by the host.
                    checkSize (1100, 750);
                    require (frame->requests == 2, "Expected one VST3 resize per tab change");
                }
                if (frame->deny)
                {
                    auto scaler = getInterface<IPlugViewContentScaleSupport> (*view, INLINE_UID_OF (IPlugViewContentScaleSupport));
                    require (scaler->setContentScaleFactor (1.25f) == kResultFalse && frame->requests == 1,
                             "VST3 accepted scaling denied by the host");
                    checkSize (960, 552);
                    clickTab (881); // Advanced
                    require (frame->requests == 2, "VST3 Advanced did not request a resize");
                    checkSize (960, 552);
                    frame->deny = false;
                    require (scaler->setContentScaleFactor (1.25f) == kResultOk, "VST3 rejected the scale on retry");
                    loop->timer->onTimer();
                    checkSize (1200, 690);
                }
                // Exercise hosts that lose their X11 container before removed().
                if (editor->destroyBeforeCleanup)
                {
                    editor->destroyParent();
                    if (editor->mode == "--destroy-parent-scale")
                    {
                        auto scaler = getInterface<IPlugViewContentScaleSupport> (*view, INLINE_UID_OF (IPlugViewContentScaleSupport));
                        require (scaler->setContentScaleFactor (1.25f) == kResultFalse,
                                 "VST3 accepted scaling a destroyed editor");
                    }
                    if (editor->mode == "--destroy-parent-size")
                    {
                        ViewRect size (0, 0, 1032, 729);
                        view->onSize (&size);
                    }
                    if (editor->mode != "--destroy-parent" && loop->timer) loop->timer->onTimer();
                }
                require (view->removed() == kResultOk, "VST3 editor removal failed");
                require (egl.preserved(), "VST3 did not restore the host EGL context after closing");
                if (useFrame) view->setFrame (nullptr);
            }
            require (editor->empty(), "VST3 left a child window");
        }
        require (component->terminate() == kResultOk, "VST3 editor host termination failed");
        return;
    }
#endif

    if (softlotus::bench::HostBenchmark::enabled())
    {
        softlotus::bench::HostBenchmark suite ("vst3");
        benchmarkProcessing (suite, createComponent);
        return;
    }

    checkCombinedRamps (createComponent);

#if defined(__linux__)
    {
        auto loop = owned (new TimerLoop);
        auto component = createComponent (loop);
        checkSyncedBypass (*component, [&] {
            require (loop->timer, "Missing VST3 idle timer");
            loop->timer->onTimer();
        });
        require (component->terminate() == kResultOk, "VST3 synced delay termination failed");
    }
#endif
    {
        auto component = createComponent();
        checkSyncedBypass (*component, [] {});
        require (component->terminate() == kResultOk, "VST3 synced delay termination without idle failed");
    }

    {
        auto component = createComponent();
        auto controller = getInterface<IEditController> (*component, INLINE_UID_OF (IEditController));
        auto processor = getInterface<IAudioProcessor> (*component, INLINE_UID_OF (IAudioProcessor));
        require (controller->getParameterCount() == 43 + 2, "Expected 43 parameters plus program change and bypass");
        checkPreset (*controller, softlotus::factoryPresets.front(), "VST3 startup values differ from Soft Lotus");

        {
            auto view = owned (controller->createView (ViewType::kEditor));
            ViewRect size {};
            require (view && view->getSize (&size) == kResultOk
                         && size.getWidth() == 960 && size.getHeight() == 552,
                     "VST3 editor view or initial size is incorrect");
        }

        // The host's reset defaults are independent of the installed first program.
        const softlotus::FactoryPreset defaults { "", softlotus::defaultParameters() };
        for (int index = 0; index < controller->getParameterCount(); ++index)
        {
            ParameterInfo parameter {};
            require (controller->getParameterInfo (index, parameter) == kResultOk, "Missing VST3 parameter info");
            if (parameter.id >= 43) continue;
            const auto value = controller->normalizedParamToPlain (parameter.id, parameter.defaultNormalizedValue);
            require (std::abs (value - defaults.value (parameter.id)) < 0.02, "A VST3 parameter default changed");
        }

        require (controller->normalizedParamToPlain (softlotus::decay, 1.) == 40.,
                 "VST3 Decay must reach 40 seconds");
        for (auto separator : { u'.', u',' })
        {
            String128 text { u'5', separator, u'6', u' ', u's' };
            ParamValue normalized = 0;
            require (controller->getParamValueByString (softlotus::decay, text, normalized) == kResultOk
                         && std::abs (controller->normalizedParamToPlain (softlotus::decay, normalized) - 5.6) < 1e-6,
                     "VST3 truncated fractional Decay");
        }
        const auto checkText = [&] (softlotus::effects::FXParameter param, std::u16string_view input, double plain) {
            const auto id = static_cast<ParamID> (softlotus::parameterCount) + param;
            String128 text {};
            std::copy (input.begin(), input.end(), text);
            ParamValue result = .375;
            const auto status = controller->getParamValueByString (id, text, result);
            if (plain < 0)
                require (status == kResultFalse && result == .375, "VST3 accepted invalid text or changed the destination");
            else
                require (status == kResultOk && std::abs (controller->normalizedParamToPlain (id, result) - plain) < 1e-6,
                         "VST3 lost the parameter value while parsing text");
        };
        checkText (softlotus::effects::delaySync, u"ON", 1);
        checkText (softlotus::effects::delaySync, u" Off ", 0);
        checkText (softlotus::effects::delaySync, u"unknown", -1);
        checkText (softlotus::effects::delayRightNote, u"1/8d", 10);
        checkText (softlotus::effects::delayLeftNote, u"1/64", -1);
        checkText (softlotus::effects::delayLeftNote, u"", -1);
        checkText (softlotus::effects::outputMix, u"42,5 %", 42.5);
        for (auto input : { u"4,2.5", u"4,,2", u"nan", u"42 s", u"", u" ", u"\u0131" })
            checkText (softlotus::effects::outputMix, input, -1);
        for (int i = 0; i < softlotus::effects::fxParameterCount; ++i)
        {
            if (softlotus::effects::fxSpecs[i].step != .1f) continue;
            const auto id = static_cast<ParamID> (softlotus::parameterCount) + i;
            String128 text {};
            require (controller->getParamStringByValue (id, controller->plainParamToNormalized (id, 3.4), text) == kResultOk
                         && (std::u16string_view (text) == u"3.4" || std::u16string_view (text) == u"3,4"),
                     "VST3 did not display a tenths control with one decimal place");
            checkText (static_cast<softlotus::effects::FXParameter> (i), text, 3.4);
        }
        constexpr softlotus::Parameters changed { 40.f, 61, 52 };
        for (ParamID index = 0; index < changed.size(); ++index)
            require (controller->setParamNormalized (index, controller->plainParamToNormalized (index, changed[index]))
                         == kResultOk, "VST3 parameter update failed");

        constexpr ParamID mixID = static_cast<int> (softlotus::parameterCount) + softlotus::effects::outputMix;
        constexpr ParamID reverbMixID = static_cast<int> (softlotus::parameterCount) + softlotus::effects::reverbMix;
        constexpr ParamID infiniteRatioID = 29;
        const auto hasParameter = [&] (ParamID id, std::u16string_view name) {
            for (int index = 0; index < controller->getParameterCount(); ++index)
            {
                ParameterInfo info {};
                if (controller->getParameterInfo (index, info) == kResultOk && info.id == id)
                    return std::u16string_view (info.title) == name;
            }
            return false;
        };
        require (hasParameter (mixID, u"Output Mix") && hasParameter (reverbMixID, u"Reverb Mix")
                     && controller->getParamNormalized (mixID) == 1.0,
                 "VST3 mix controls or defaults are incorrect");
        require (hasParameter (infiniteRatioID, u"Compressor Infinite Ratio")
                     && controller->getParamNormalized (infiniteRatioID) == 0.0
                     && controller->setParamNormalized (infiniteRatioID, 1.0) == kResultOk,
                 "VST3 infinite compressor ratio or default is incorrect");
        for (ParamID id = 30; id < 43; ++id)
            require (controller->setParamNormalized (id, 1.0) == kResultOk, "Routing or Shimmer control update failed");
        require (controller->setParamNormalized (mixID, 0.37) == kResultOk, "VST3 Output Mix update failed");
        ShortStream state;
        require (component->getState (&state) == kResultOk && state.getSize() > 0, "VST3 state save failed");
        for (const auto result : { kResultOk, kResultFalse })
        {
            ShortStream stopped;
            stopped.limit = static_cast<int32> (state.getSize()) - 1;
            stopped.stopResult = result;
            require (component->getState (&stopped) != kResultOk && stopped.getSize() == stopped.limit,
                     "VST3 accepted an incomplete bypass word");
        }
        auto restored = createComponent();
        auto restoredController = getInterface<IEditController> (*restored, INLINE_UID_OF (IEditController));
        require (state.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&state) == kResultOk, "VST3 state restore failed");
        for (ParamID index = 0; index < changed.size(); ++index)
        {
            const auto value = restoredController->normalizedParamToPlain (
                index, restoredController->getParamNormalized (index));
            require (std::abs (value - changed[index]) < 0.02, "VST3 state lost a parameter");
        }
        require (std::abs (restoredController->getParamNormalized (mixID) - 0.37) < 0.001,
                 "VST3 state lost Output Mix");
        require (restoredController->getParamNormalized (infiniteRatioID) == 1.0,
                 "VST3 state lost infinite compressor ratio");
        for (ParamID id = 30; id < 43; ++id)
            require (restoredController->getParamNormalized (id) == 1, "New control lost on restore");
        bool selectedPreset = false;
        auto handler = owned (new ComponentHandler);
        require (controller->setComponentHandler (handler) == kResultOk, "VST3 rejected the host handler");
        for (int index = 0; index < controller->getParameterCount(); ++index)
        {
            ParameterInfo parameter {};
            if (controller->getParameterInfo (index, parameter) != kResultOk
                || !(parameter.flags & ParameterInfo::kIsProgramChange))
                continue;

            require (parameter.stepCount == static_cast<int> (softlotus::factoryPresets.size()) - 1,
                     "VST3 factory preset count is incorrect");
            const auto checkProgramText = [&] (std::u16string input, double expected) {
                ParamValue result = .375;
                const auto status = controller->getParamValueByString (parameter.id, input.data(), result);
                if (expected < 0.)
                    require (status == kResultFalse && result == .375, "Invalid VST3 program text changed the result");
                else
                    require (status == kResultOk && std::abs (result - expected) < 1e-12,
                             "VST3 program text mapped to the wrong normalized value");
            };
            checkProgramText (u" velvet haze ", .8);
            checkProgramText (u"0", 0.);
            checkProgramText (u"0.8000", .8);
            checkProgramText (u"0,8", .8);
            checkProgramText (u" 0,425 ", .425);
            checkProgramText (u"1", 1.);
            for (auto input : { u"", u"bad", u"Velvet Haze!", u"0.8garbage", u"0,8.0", u"nan", u"-0.1", u"1.7", u"4" })
                checkProgramText (input, -1.);
            for (size_t slot = 0; slot < softlotus::factoryPresets.size(); ++slot)
            {
                const auto& patch = softlotus::factoryPresets[slot];
                const auto normalized = static_cast<double> (slot) / parameter.stepCount;
                String128 text {};
                require (controller->getParamStringByValue (parameter.id, normalized, text) == kResultOk
                             && std::ranges::equal (std::u16string_view (text), std::string_view (patch.name)),
                         "VST3 program field did not display the factory preset name");
                checkProgramText (text, normalized);
                require (controller->setParamNormalized (parameter.id, normalized) == kResultOk,
                         "VST3 factory preset selection failed");
                require (handler->refreshes == static_cast<int> (slot + 1) && !handler->edited,
                         "VST3 program change must invalidate host values without recording edits");
                checkPreset (*controller, patch, "VST3 controller values are stale after program change");
                MemoryStream presetState;
                require (component->getState (&presetState) == kResultOk
                             && presetState.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                             && restored->setState (&presetState) == kResultOk, "Preset state restore failed");
                require (restoredController->getParamNormalized (parameter.id) == normalized,
                         "VST3 state lost the current preset slot");
                checkPreset (*restoredController, patch, "VST3 state lost factory preset values");
            }
            require (controller->setParamNormalized (mixID, .37) == kResultOk, "Preset edit failed");
            MemoryStream edited;
            require (component->getState (&edited) == kResultOk
                     && restoredController->setParamNormalized (parameter.id, 0.) == kResultOk
                     && edited.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&edited) == kResultOk
                     && restoredController->getParamNormalized (parameter.id) == 1.
                     && std::abs (restoredController->getParamNormalized (mixID) - .37) < .001,
                     "Restoring the last program lost its slot or overwrote edits");
            auto sound = checkedSession (vstSessionBytes (edited));
            // B is the edited last preset. A holds a different edited factory sound.
            auto& other = sound.session.other;
            sound.session.playingB = true;
            other.slot = 3;
            for (int id = 0; id < static_cast<int> (other.values.size()); ++id)
                other.values[id] = softlotus::factoryPresets[other.slot].value (id);
            other.values[mixID] = 54.;
            MemoryStream comparison, saved;
            writeSession (comparison, sessionBytes (sound), 1);
            require (restored->setState (&comparison) == kResultOk && restored->getState (&saved) == kResultOk
                     && sameState (saved, comparison) && restoredController->getParamNormalized (parameter.id) == 1.
                     && std::abs (restoredController->getParamNormalized (mixID) - .37) < .001,
                     "A/B recall lost the selected sound, alternate settings or bypass flag");

            // Both references are embedded in the session, independent of the preset library.
            other.reference.setName ("Verse");
            sound.session.user.setName ("Bridge & \xe8\x93\xae");
            other.reference.values = sound.session.user.values = other.values;
            sound.session.user.values[mixID] = 65.;
            MemoryStream custom, automated;
            writeSession (custom, sessionBytes (sound), 1);
            require (restored->setState (&custom) == kResultOk
                     && restoredController->setParamNormalized (mixID, .23) == kResultOk, "User A/B load failed");
            require (restored->getState (&automated) == kResultOk
                     && automated.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&automated) == kResultOk
                     && std::abs (restoredController->getParamNormalized (mixID) - .23) < .001,
                     "Host edit lost the edited mix");
            const auto updated = checkedSession (vstSessionBytes (automated));
            require (savedBypass (automated) == 1 && updated.session.selection() == sound.session.selection()
                     && updated.session.other.slot == other.slot && updated.session.other.values == other.values
                     && updated.session.other.reference == other.reference,
                     "Host edit lost the user reference or comparison");

            // A damaged active sound must not partially replace a valid session.
            const auto checkInvalid = [&] (MemoryStream& damaged) {
                MemoryStream after;
                require (restored->setState (&damaged) != kResultOk, "VST3 accepted an invalid state");
                require (std::abs (restoredController->getParamNormalized (mixID) - .23) < .001
                         && restored->getState (&after) == kResultOk && sameState (after, automated),
                         "Invalid state partially replaced the session");
            };
            const auto corrupt = [&] (const std::string& key, const char* invalid) {
                const auto bytes = vstSessionBytes (custom);
                std::string xml (bytes.begin(), bytes.end());
                const auto tag = xml.find ("<" + key + ">", xml.find ("<B "));
                require (tag != xml.npos, "No active VST3 parameter to corrupt");
                const auto start = tag + key.size() + 2;
                xml.replace (start, xml.find ('<', start) - start, invalid);
                MemoryStream damaged;
                writeSession (damaged, { xml.begin(), xml.end() }, 1);
                checkInvalid (damaged);
            };
            corrupt ("shimmer", "nan");
            corrupt ("decay", "41");
            // Neither a complete SLP5 record nor XML cut at that size may replace
            // the current A/B settings or apply the accompanying bypass word.
            MemoryStream legacy, invalidBypass, cut;
            const auto binary = legacySingleSound (sound.active, sound.session.slot);
            writeSession (legacy, binary, 0);
            checkInvalid (legacy);
            writeSession (invalidBypass, sessionBytes (sound), 2);
            checkInvalid (invalidBypass);
            auto partial = sessionBytes (sound);
            partial.resize (binary.size());
            writeSession (cut, partial, 0);
            checkInvalid (cut);
            MemoryStream truncated (custom.getData(), custom.getSize() - sizeof (int32));
            checkInvalid (truncated);

            require (comparison.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&comparison) == kResultOk, "Comparison reload failed");
            MemoryStream switched;
            require (restoredController->setParamNormalized (parameter.id, .5) == kResultOk
                     && restored->getState (&switched) == kResultOk, "Factory recall failed");
            const auto switchedSession = checkedSession (vstSessionBytes (switched)).session;
            require (switchedSession.playingB && switchedSession.other.slot == other.slot
                     && switchedSession.other.values == other.values && !switchedSession.other.reference
                     && savedBypass (switched) == 1,
                     "Factory recall overwrote the other side or bypass");
            MemoryStream single;
            require (edited.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                     && restored->setState (&edited) == kResultOk && restored->getState (&single) == kResultOk
                     && sameState (single, edited), "Single sound retained a stale comparison");
            require (controller->setParamNormalized (parameter.id, 1.0) == kResultOk,
                     "Failed to select Crystal Rain for tail test");
            selectedPreset = true;
            break;
        }
        require (selectedPreset, "VST3 factory preset parameter is missing");
        require (restored->terminate() == kResultOk, "Restored VST3 termination failed");

        for (const auto& [inputs, outputs] : { std::pair { 2, 2 }, std::pair { 1, 1 }, std::pair { 1, 2 } })
        {
            auto inputArrangement = inputs == 2 ? SpeakerArr::kStereo : SpeakerArr::kMono;
            auto outputArrangement = outputs == 2 ? SpeakerArr::kStereo : SpeakerArr::kMono;
            require (processor->setBusArrangements (&inputArrangement, 1, &outputArrangement, 1) == kResultOk,
                     "VST3 bus arrangement rejected");
            constexpr int frames = 256;
            const double rate = inputs == 2 ? 48000. : outputs == 1 ? 44100. : 96000.;
            ProcessSetup setup { kRealtime, kSample32, frames, rate };
            require (processor->setupProcessing (setup) == kResultOk
                         && component->activateBus (kAudio, kInput, 0, true) == kResultOk
                         && component->activateBus (kAudio, kOutput, 0, true) == kResultOk
                         && component->setActive (true) == kResultOk
                         && processor->setProcessing (true) == kResultOk, "VST3 setup failed");
            // Crystal Rain's 3 s reverb dominates the echoes at 120 BPM. Include 12 dB compressor, 9 dB EQ and 2 dB parallel gain.
            const auto tail = static_cast<uint32> (std::ceil ((4.75 * (1. + (23. + 24.) / 90.) + .03 + .1) * rate));
            require (processor->getLatencySamples() == 0 && processor->getTailSamples() == tail,
                     "VST3 latency or tail is wrong");

            std::array<float, frames> input {}, left {}, right {};
            input.front() = 0.5f;
            float* in[] { input.data(), inputs == 2 ? input.data() : nullptr };
            float* out[] { left.data(), right.data() };
            AudioBusBuffers inputBus, outputBus;
            inputBus.numChannels = inputs;
            outputBus.numChannels = outputs;
            inputBus.channelBuffers32 = in;
            outputBus.channelBuffers32 = out;
            ProcessData block;
            block.processMode = kRealtime;
            block.symbolicSampleSize = kSample32;
            block.numSamples = frames;
            block.numInputs = block.numOutputs = 1;
            block.inputs = &inputBus;
            block.outputs = &outputBus;
            if (outputs == 2)
            {
                // The last state word is the host bypass flag. Mono must reach both outputs.
                MemoryStream normal, bypassed;
                int32 enabled = 1;
                require (component->getState (&normal) == kResultOk && normal.getSize() >= sizeof (int32)
                         && bypassed.write (normal.getData(), static_cast<int32> (normal.getSize() - sizeof (int32)), nullptr) == kResultOk
                         && bypassed.write (&enabled, sizeof (enabled), nullptr) == kResultOk
                         && bypassed.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                         && component->setState (&bypassed) == kResultOk, "VST3 bypass setup failed");
                std::array<float, frames> second {};
                second[7] = -.875f;
                if (inputs == 2) in[1] = second.data();
                require (processor->process (block) == kResultOk && left == input && right == (inputs == 2 ? second : input),
                         "VST3 bypass changed the dry signal");
                if (inputs == 2) in[1] = input.data();
                require (normal.seek (0, IBStream::kIBSeekSet, nullptr) == kResultOk
                         && component->setState (&normal) == kResultOk, "VST3 bypass release failed");
            }
            bool heardTail = false, heardSpread = false;
            for (int i = 0; i < 100; ++i)
            {
                require (processor->process (block) == kResultOk, "VST3 processing failed");
                heardTail |= std::any_of (left.begin(), left.end(), [] (float v) { return std::abs (v) > 1e-6f; });
                heardSpread |= right != left && std::any_of (right.begin(), right.end(), [] (float v) { return std::abs (v) > 1e-6f; });
                input.fill (0);
            }
            require (heardTail, "VST3 impulse produced no return");
            if (inputs == 1 && outputs == 2) require (heardSpread, "VST3 mono input lost stereo spread");
            require (processor->setProcessing (false) == kResultOk && component->setActive (false) == kResultOk,
                     "VST3 deactivation failed");
        }
        require (controller->setParamNormalized (mixID, 0.) == kResultOk && processor->getTailSamples() == 0,
                 "VST3 dry mix should update the tail before processing resumes");
        require (component->terminate() == kResultOk, "VST3 termination failed");
    }
    std::cout << "VST3 metadata, state, mono/stereo processing, latency and tail passed\n";
}
}

#ifdef _WIN32
int wmain (int argc, wchar_t** argv)
#else
int main (int argc, char** argv)
#endif
{
    try
    {
#ifdef SOFTLOTUS_TEST_EDITOR
        if (argc > 2)
        {
            EditorTestWindow editor;
            require (editor.open (argc, argv), "Could not open the isolated editor test window");
            checkPlugin (argv[1], &editor);
            return 0;
        }
#endif
        require (argc == 2, "The VST3 module path is required");
        checkPlugin (argv[1]);
        return 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}

#pragma once

#include "Palette.h"
#ifdef SOFTLOTUS_IPAD
#include "IPadEditor.h"
#endif
#include "../PresetPaths.h"
#include "../SoftLotus.h"
#include "IControls.h"
#include "IVPresetManagerControls.h"
#include <optional>
#include <utility>

// Derive the marker from the live host values, including bypassed stages
// and the secondary parameters of compound controls.
class HeaderPresetControl final : public iplug::igraphics::IVBakedPresetManagerControl
{
public:
    using IVBakedPresetManagerControl::IVBakedPresetManagerControl;

    void sync (SoftLotus& plugin, const softlotus::FactoryPreset& preset, bool canUndo)
    {
        if (undoButton->IsHidden() == canUndo)
        {
            undoButton->Hide (!canUndo);
            OnResize();
        }

        const bool changed = preset.modified ([&] (int id) { return plugin.GetParam (id)->Value(); });
        auto* button = presetButton();
        const float width = button->GetRECT().W() - 12.f;
        if (width != lastWidth || changed != lastChanged || lastName != preset.name)
        {
            lastName = preset.name;
            lastWidth = width;
            lastChanged = changed;
            const auto style = button->GetStyle();
            iplug::igraphics::IRECT measured;
            const char* marker = changed ? " *" : "";
            label = lastName + marker;
            // Leave room for the edit marker and never split a UTF-8 code point.
            size_t end = lastName.size();
            while (end && GetUI()->MeasureText (style.labelText, label.c_str(), measured) > width)
            {
                do { --end; } while (end && (lastName[end] & 0xc0) == 0x80);
                label = lastName.substr (0, end) + "..." + marker;
            }
        }
        if (label != button->GetLabelStr()) button->SetLabelStr (label.c_str());
    }

    void OnResize() override
    {
        MakeRects (mRECT);
        auto bounds = GetWidgetBounds();
#ifdef SOFTLOTUS_IPAD
        constexpr float buttonWidth = 44.f;
#else
        constexpr float buttonWidth = 34.f;
#endif
        const auto next = bounds.ReduceFromRight (buttonWidth);
        const auto previous = bounds.ReduceFromRight (buttonWidth);
        // Keep the arrow targets fixed when Undo appears or disappears.
        const auto undo = undoButton && !undoButton->IsHidden() ? bounds.ReduceFromRight (buttonWidth) : iplug::igraphics::IRECT {};
        ForAllChildrenFunc ([&] (int index, IControl* child) {
            if (child == undoButton)
            {
                child->SetTargetAndDrawRECTs (undo);
                return;
            }
            const auto control = static_cast<ESubControl> (index);
            child->SetTargetAndDrawRECTs (control == ESubControl::LeftButton ? previous
                                          : control == ESubControl::RightButton ? next : bounds);
        });
    }

    void OnAttached() override
    {
        IVBakedPresetManagerControl::OnAttached();
        using namespace iplug::igraphics;
        undoButton = AddChildControl (new UndoButton (IRECT {}, [this] (IControl* control) {
            control->SetValue (0.);
            plugin().undoPresetChange();
        }, "", GetStyle()));
        undoButton->SetTooltip ("Undo preset change")->Hide (true);
        const auto lcd = presetButton()->GetStyle();
        presetButton()->SetStyle (lcd.WithColor (kFG, softlotus::ui::palette::display)
          .WithColor (kFR, softlotus::ui::palette::border)
          .WithLabelText (lcd.labelText.WithFGColor (softlotus::ui::palette::displayInk).WithSize (16.f)));
        SetTextEntryLength (48);
        const auto bindStep = [this] (ESubControl button, int step) {
            // Capture the sound at the click, before automation or another click
            // can change it during the button animation.
            auto* arrow = GetChild (static_cast<int> (button));
            arrow->SetAnimationEndActionFunction (nullptr);
            arrow->SetActionFunction ([this, step] (IControl* control) {
                SplashClickActionFunc (control);
                auto& p = plugin();
                p.recallFactoryFromUI ((p.sessionSnapshot().slot + step + p.NPresets()) % p.NPresets());
            });
        };
        bindStep (ESubControl::LeftButton, -1);
        bindStep (ESubControl::RightButton, 1);
        presetButton()->SetAnimationEndActionFunction ([this] (IControl*) { openMenu(); });
    }

    void OnPopupMenuSelection (iplug::igraphics::IPopupMenu* selection, int) override
    {
        if (!selection || !selection->GetChosenItem()) return;
        const int action = selection->GetChosenItem()->GetTag();
        handle ([&] {
            auto& p = plugin();
            if (action >= firstUser + static_cast<int> (users.size()))
            {
                const auto& issue = issues.at (action - firstUser - users.size());
                const auto message = issue.file + "\n\n" + issue.reason;
                alert ("Preset file issue", message.c_str());
            }
            else if (action >= firstUser)
                p.recallUserFromUI (menuDirectory, users.at (action - firstUser));
            else if (action >= firstFactory)
                p.recallFactoryFromUI (action - firstFactory);
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
            else if (action == chooseFolder)
                softlotus::presets::promptForUserFolder (GetUI()->GetWindow());
            else if (action == forgetFolder)
                softlotus::presets::forgetUserFolder (softlotus::presets::root());
#endif
            else if (p.sessionSnapshot().selection() != menuTarget)
                return;
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
            else if (action == saveAs && menuDirectory.empty())
            {
                softlotus::presets::promptForUserFolder (GetUI()->GetWindow(),
                    [this, target = menuTarget] (const std::filesystem::path& directory) {
                        handle ([&] {
                            if (plugin().sessionSnapshot().selection() != target) return;
                            softlotus::presets::userFolder().requireSameDirectory (directory);
                            beginNameEntry ({ directory, target, UserEdit::saveAs });
                        });
                    });
            }
#endif
            else if (menuDirectory.empty())
                return;
            else if (action == saveAs || (action == renamePreset && menuTarget.user))
                beginNameEntry ({ menuDirectory, menuTarget, action == saveAs ? UserEdit::saveAs : UserEdit::rename });
            else if (action == save && menuTarget.user)
                p.editUserPreset (menuDirectory, menuTarget, UserEdit::save);
            else if (action == removePreset && menuTarget.user)
            {
                using namespace iplug::igraphics;
                const std::string message = std::string ("Delete ") + menuTarget.user.name.data() + " from the preset library?";
                const auto erase = [this, directory = menuDirectory, target = menuTarget] {
                    handle ([&] { plugin().editUserPreset (directory, target, UserEdit::erase); });
                };
#ifdef SOFTLOTUS_IPAD
                softlotus::ui::ipad::message (*GetUI(), "Delete preset", message.c_str(), erase);
#else
                GetUI()->ShowMessageBox (message.c_str(), "Delete preset", kMB_YESNO,
                    [erase] (EMsgBoxResult result) { if (result == kYES) erase(); });
#endif
            }
        });
    }

    void OnTextEntryCompletion (const char* text, int) override
    {
        const auto pending = std::exchange (naming, std::nullopt);
        if (!pending || !text || !*text) return;
        handle ([&] { plugin().editUserPreset (pending->directory, pending->target, pending->action, text); });
    }

private:
    class UndoButton final : public iplug::igraphics::IVButtonControl
    {
    public:
        using IVButtonControl::IVButtonControl;
        void DrawWidget (iplug::igraphics::IGraphics& g) override
        {
            IVButtonControl::DrawWidget (g);
            const float x = mWidgetBounds.MW(), y = mWidgetBounds.MH();
            const auto& ink = softlotus::ui::palette::accent;
            g.DrawArc (ink, x, y + 1.f, 6.5f, -50.f, 200.f, nullptr, 1.8f);
            g.FillTriangle (ink, x - 7.f, y, x - 6.5f, y - 7.f, x, y - 2.f);
        }
    };
    iplug::igraphics::IControl* undoButton = nullptr;
    using UserEdit = SoftLotus::UserEdit;
    struct PendingName
    {
        std::filesystem::path directory;
        SoftLotus::Selection target;
        UserEdit action;
    };
    using Menu = iplug::igraphics::IPopupMenu;
    enum
    {
        saveAs, save, renamePreset, removePreset,
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
        chooseFolder, forgetFolder,
#endif
        firstFactory, firstUser = firstFactory + softlotus::factoryPresets.size()
    };
    std::string lastName, label;
    float lastWidth = -1;
    bool lastChanged = false;
    Menu menu;
    std::vector<softlotus::UserPreset> users;
    std::vector<softlotus::PresetIssue> issues;
    SoftLotus::Selection menuTarget;
    std::filesystem::path menuDirectory;
    std::optional<PendingName> naming;

    SoftLotus& plugin() { return *dynamic_cast<SoftLotus*> (GetDelegate()); }

    iplug::igraphics::IVButtonControl* presetButton()
    {
        return static_cast<iplug::igraphics::IVButtonControl*> (GetChild (static_cast<int> (ESubControl::PresetMenu)));
    }

    void alert (const char* title, const char* body)
    {
#ifdef SOFTLOTUS_IPAD
        softlotus::ui::ipad::message (*GetUI(), title, body);
#else
        GetUI()->ShowMessageBox (body, title, iplug::igraphics::kMB_OK);
#endif
    }

    template<class Action> void handle (Action action)
    {
        try { action(); }
        catch (const std::exception& e)
        {
            alert ("Soft Lotus presets", e.what());
        }
    }

    void beginNameEntry (PendingName pending)
    {
        naming = std::move (pending);
        const bool saving = naming->action == UserEdit::saveAs;
        const char* name = saving ? "" : naming->target.user.name.data();
#ifdef SOFTLOTUS_IPAD
        softlotus::ui::ipad::prompt (*GetUI(), saving ? "Save preset as" : "Rename preset",
            name, false, [this] (const char* input) { OnTextEntryCompletion (input, iplug::kNoValIdx); });
#else
        GetUI()->CreateTextEntry (*this, iplug::igraphics::IText (16.f), mRECT, name);
#endif
    }

    void openMenu()
    {
        auto& p = plugin();
        menuTarget = p.sessionSnapshot().selection();
        menu.Clear();
        users.clear();
        issues = p.factoryIssues;
        menuDirectory.clear();
        bool needsFolder = false;
        try
        {
            const auto folder = softlotus::presets::userFolder();
            needsFolder = !folder.selected();
            if (!needsFolder)
            {
                users = softlotus::presets::Library (folder.directory).list (&issues);
                menuDirectory = folder.directory;
            }
        }
        catch (const std::exception& e)
        {
            issues.push_back ({ "User folder", softlotus::presets::issueReason (e) });
        }
        auto* factory = new Menu();
        menu.AddItem ("Factory", factory);
        for (int i = 0; i < p.NPresets(); ++i)
            factory->AddItem (new Menu::Item (p.GetPresetName (i), 0, firstFactory + i))
                ->SetChecked (!menuTarget.user && menuTarget.slot == i);
        if (needsFolder)
            menu.AddItem ("User (no folder selected)", -1, Menu::Item::kDisabled);
        else
        {
            auto* personal = new Menu();
            menu.AddItem ("User", personal);
            if (users.empty())
                personal->AddItem (menuDirectory.empty() ? "User folder unavailable" : "No user presets", -1, Menu::Item::kDisabled);
            for (int i = 0; i < static_cast<int> (users.size()); ++i)
                personal->AddItem (new Menu::Item (users[i].name.data(), 0, firstUser + i))->SetChecked (users[i] == menuTarget.user);
        }
        const bool stored = std::find (users.begin(), users.end(), menuTarget.user) != users.end();
        menu.AddSeparator();
        menu.AddItem (new Menu::Item ("Save As...", 0, saveAs))->SetEnabled (needsFolder || !menuDirectory.empty());
        menu.AddItem (new Menu::Item ("Save", 0, save))->SetEnabled (stored);
        menu.AddItem (new Menu::Item ("Rename...", 0, renamePreset))->SetEnabled (stored);
        menu.AddItem (new Menu::Item ("Delete...", 0, removePreset))->SetEnabled (stored);
#ifdef SOFTLOTUS_MAC_PRESET_FOLDER
        menu.AddSeparator();
        menu.AddItem (new Menu::Item ("Choose User Preset Folder...", 0, chooseFolder));
        menu.AddItem (new Menu::Item ("Forget User Preset Folder", 0, forgetFolder))->SetEnabled (!needsFolder);
#endif
        if (!issues.empty())
        {
            auto* files = new Menu();
            menu.AddSeparator();
            menu.AddItem ("File issues", files);
            int tag = firstUser + static_cast<int> (users.size());
            for (const auto& issue : issues)
                files->AddItem (new Menu::Item (issue.file.c_str(), 0, tag++));
        }
        // Keep the preset list in the same place with and without Undo.
        const auto anchor = presetButton()->GetRECT().Union (undoButton->GetRECT());
        GetUI()->CreatePopupMenu (*this, menu, anchor);
    }
};

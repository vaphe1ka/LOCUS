#include "app/native_menu_ui.h"
#include "app/executable_directory.h"

#include "app/menu_ui.h"
#include "app/viewport.h"
#include "app/rml_ui_text.h"
#include "app/rml_ui_fonts.h"
#include "app/rml_layout_geometry.h"
#include "app/rml_modal_focus.h"
#include "app/results_keyboard_input.h"
#include "app/skin_controls.h"
#include "core/utf8.h"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Input.h>
#include <RmlUi/Core/StyleTypes.h>

#include "raylib.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>

namespace locus::app {
namespace {

int Modifiers() {
    int result = 0;
    if (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))
        result |= Rml::Input::KM_SHIFT;
    if (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL))
        result |= Rml::Input::KM_CTRL;
    if (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT))
        result |= Rml::Input::KM_ALT;
    return result;
}

Rml::Input::KeyIdentifier ToRmlKey(int raylibKey) {
    using namespace Rml::Input;
    if (raylibKey >= KEY_A && raylibKey <= KEY_Z)
        return static_cast<KeyIdentifier>(KI_A + raylibKey - KEY_A);
    if (raylibKey >= KEY_ZERO && raylibKey <= KEY_NINE)
        return static_cast<KeyIdentifier>(KI_0 + raylibKey - KEY_ZERO);
    switch (raylibKey) {
        case KEY_BACKSPACE: return KI_BACK;
        case KEY_DELETE: return KI_DELETE;
        case KEY_ENTER: return KI_RETURN;
        case KEY_KP_ENTER: return KI_NUMPADENTER;
        case KEY_TAB: return KI_TAB;
        case KEY_SPACE: return KI_SPACE;
        case KEY_ESCAPE: return KI_ESCAPE;
        case KEY_LEFT: return KI_LEFT;
        case KEY_RIGHT: return KI_RIGHT;
        case KEY_UP: return KI_UP;
        case KEY_DOWN: return KI_DOWN;
        case KEY_HOME: return KI_HOME;
        case KEY_END: return KI_END;
        case KEY_PAGE_UP: return KI_PRIOR;
        case KEY_PAGE_DOWN: return KI_NEXT;
        case KEY_LEFT_SHIFT: return KI_LSHIFT;
        case KEY_RIGHT_SHIFT: return KI_RSHIFT;
        case KEY_LEFT_CONTROL: return KI_LCONTROL;
        case KEY_RIGHT_CONTROL: return KI_RCONTROL;
        case KEY_LEFT_ALT: return KI_LMENU;
        case KEY_RIGHT_ALT: return KI_RMENU;
        default: return KI_UNKNOWN;
    }
}
constexpr int kUiKeys[] = {
    KEY_BACKSPACE, KEY_DELETE, KEY_ENTER, KEY_KP_ENTER,
    KEY_TAB, KEY_SPACE, KEY_ESCAPE,
    KEY_LEFT, KEY_RIGHT, KEY_UP, KEY_DOWN, KEY_HOME, KEY_END,
    KEY_PAGE_UP, KEY_PAGE_DOWN,
    KEY_LEFT_SHIFT, KEY_RIGHT_SHIFT,
    KEY_LEFT_CONTROL, KEY_RIGHT_CONTROL,
    KEY_LEFT_ALT, KEY_RIGHT_ALT
};

bool LoadUiFontFace() {
    namespace fs = std::filesystem;
    const char* preferred[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
#endif
    };
    std::string regularPath;
    for (const char* path : preferred) {
        if (!fs::exists(fs::u8path(path))) continue;
        if (!Rml::LoadFontFace(path, "Locus", Rml::Style::FontStyle::Normal,
                               Rml::Style::FontWeight::Normal)) continue;
        regularPath = path;
        const fs::path regular = fs::u8path(path);
        const fs::path bold = regular.parent_path() /
            (regular.filename() == "segoeui.ttf" ? "segoeuib.ttf" :
             regular.filename() == "arial.ttf" ? "arialbd.ttf" :
             regular.filename() == "DejaVuSans.ttf" ? "DejaVuSans-Bold.ttf" :
             "LiberationSans-Bold.ttf");
        if (fs::exists(bold))
            Rml::LoadFontFace(bold.u8string(), "Locus",
                Rml::Style::FontStyle::Normal,
                Rml::Style::FontWeight::Bold);
        break;
    }
    if (regularPath.empty()) return false;

    // UTF-8 is not sufficient by itself: the selected font must contain
    // the Unicode arrows/rotation glyphs. The icon family is deliberately
    // separate from ordinary UI typography.
    const char* symbolFonts[] = {
#ifdef _WIN32
        "C:/Windows/Fonts/seguisym.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
#else
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation2/LiberationSans-Regular.ttf",
#endif
    };
    bool iconFontLoaded = false;
    for (const char* path : symbolFonts) {
        if (fs::exists(fs::u8path(path)) &&
            Rml::LoadFontFace(path, "LocusIcons",
                Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, true)) {
            iconFontLoaded = true;
            break;
        }
    }
    if (!iconFontLoaded)
        Rml::LoadFontFace(regularPath, "LocusIcons",
            Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal);
    if(!LoadUiFallbackFonts(ExecutableDirectory()/"assets"/"fonts"))
        std::cerr<<"LOCUS_UI Unicode fallback collection incomplete\n";
    return true;
}

} // namespace

NativeMenuUi::~NativeMenuUi() { Shutdown(); }

bool NativeMenuUi::Initialize() {
    // Successful initialization is all-or-nothing. The desktop distribution
    // ships every document, and partial UI capability is not a supported
    // runtime mode. The explicit legacy build remains a separate build.
    if (Available()) return true;
    if (GetScreenWidth() <= 0 || GetScreenHeight() <= 0) return false;
    Rml::SetFileInterface(&files_);
    Rml::SetSystemInterface(&system_);
    Rml::SetRenderInterface(&renderer_);
    if (!Rml::Initialise()) return false;
    if (!LoadUiFontFace()) {
        std::cerr << "RMLUI_FONT_UNAVAILABLE\n";
        Rml::Shutdown();
        renderer_.ReleaseAllTextures();
        return false;
    }
    context_ = Rml::CreateContext("locus-menu", {
        GetScreenWidth(), GetScreenHeight()});
    if (!context_) {
        Rml::Shutdown();
        renderer_.ReleaseAllTextures();
        return false;
    }
    const auto directory=ExecutableDirectory()/"assets"/"ui"/"rml";
    const auto load=[&](Rml::Context& context,const char* name,
                        Rml::ElementDocument*& document) {
        const auto file=directory/name;
        document=context.LoadDocument(file.generic_u8string());
        if (!document) {
            std::cerr<<"RMLUI_DOCUMENT_LOAD_FAILED "<<file.generic_u8string()<<'\n';
            return false;
        }
        document->AddEventListener("click",this);
        document->Hide();
        return true;
    };
    struct RequiredPage {
        const char* name;
        Rml::ElementDocument*& document;
    };
    const RequiredPage pages[]={
        {"play.rml",document_},{"home.rml",homeDocument_},
        {"profile.rml",profileDocument_},{"online.rml",onlineDocument_},
        {"settings.rml",settingsDocument_},{"editor.rml",editorDocument_},
        {"results.rml",resultsDocument_},{"skins.rml",skinDocument_}
    };
    for (const auto& page:pages) {
        if (!load(*context_,page.name,page.document)) {
            Shutdown();
            return false;
        }
    }
    // Global prompts use a separate context so input cannot reach controls
    // underneath the modal, including the gameplay/editor canvas.
    confirmationContext_=Rml::CreateContext("locus-confirmation",
        {GetScreenWidth(),GetScreenHeight()});
    if (!confirmationContext_ ||
        !load(*confirmationContext_,"confirmation.rml",confirmationDocument_)) {
        std::cerr<<"RMLUI_CONFIRMATION_UNAVAILABLE\n";
        Shutdown();
        return false;
    }
    // Only attach screen presenters after all required documents exist.
    document_->AddEventListener("change",this);
    editorDocument_->AddEventListener("change",this);
    editorDocument_->AddEventListener("focus",this,true);
    editorDocument_->AddEventListener("blur",this,true);
    skinDocument_->AddEventListener("focus",this,true);
    skinDocument_->AddEventListener("blur",this,true);
    confirmationDocument_->AddEventListener("change",this);
    playPresenter_.Attach(document_);
    onlinePresenter_.Attach(onlineDocument_);
    settingsPresenter_.Attach(settingsDocument_);
    editorPresenter_.Attach(editorDocument_);
    resultsPresenter_.Attach(resultsDocument_);
    skinPresenter_.Attach(skinDocument_);
    confirmation_.Attach(confirmationDocument_);
    context_->Update();
    return true;
}

void NativeMenuUi::Shutdown() {
    ReleaseOnlineThumbnail();
    confirmation_.Attach(nullptr);
    if (confirmationContext_) {
        if (confirmationDocument_) {
            confirmationDocument_->RemoveEventListener("click",this);
            confirmationDocument_->RemoveEventListener("change",this);
        }
        confirmationContext_->UnloadAllDocuments();
        Rml::RemoveContext("locus-confirmation");
        confirmationContext_ = nullptr;
        confirmationDocument_ = nullptr;
    }
    confirmationPressed_ = false;
    if (context_) {
        if (document_) {
            document_->RemoveEventListener("click", this);
            document_->RemoveEventListener("change", this);
        }
        if (homeDocument_) homeDocument_->RemoveEventListener("click", this);
        if (profileDocument_) profileDocument_->RemoveEventListener("click",this);
        profileDocument_=nullptr;
        if(onlineDocument_) onlineDocument_->RemoveEventListener("click",this);
        onlinePresenter_.Attach(nullptr);
        onlineDocument_=nullptr;
        lastOnlineVisible_=false;
        if (settingsDocument_)
            settingsDocument_->RemoveEventListener("click", this);
        settingsPresenter_.Attach(nullptr);
        settingsDocument_ = nullptr;
        if (editorDocument_) {
            editorDocument_->RemoveEventListener("click", this);
            editorDocument_->RemoveEventListener("change", this);
            editorDocument_->RemoveEventListener("focus",this,true);
            editorDocument_->RemoveEventListener("blur",this,true);
        }
        editorPresenter_.Attach(nullptr);
        editorDocument_ = nullptr;
        if (resultsDocument_) resultsDocument_->RemoveEventListener("click", this);
        resultsPresenter_.Attach(nullptr);
        resultsDocument_ = nullptr;
        if (skinDocument_) {
            skinDocument_->RemoveEventListener("click",this);
            skinDocument_->RemoveEventListener("focus",this,true);
            skinDocument_->RemoveEventListener("blur",this,true);
        }
        skinPresenter_.Attach(nullptr);
        skinDocument_ = nullptr;
        playPresenter_.Attach(nullptr);
        document_ = nullptr;
        homeDocument_ = nullptr;
        context_->UnloadAllDocuments();
        Rml::RemoveContext("locus-menu");
        context_ = nullptr;
        Rml::Shutdown();
        renderer_.ReleaseAllTextures();
    }
    visiblePage_ = Page::None;
    lastWidth_ = lastHeight_ = -1;
    lastDensity_ = -1.0f;
    pendingHomeAction_=HomeAction::None;
    editorPointerRouter_.Reset();

}

void NativeMenuUi::Activate(Page page) {
    if (visiblePage_ == page) return;
    if(visiblePage_==Page::Online)ReleaseOnlineThumbnail();
    if(visiblePage_==Page::Home){privacyPanelOpen_=false;privacyOpenOwner_.clear();}
    editorPointerRouter_.Reset();
    // Never keep keyboard focus in a document that is about to be hidden.
    // Otherwise Enter/Space on the next screen may target stale controls.
    if (context_) {
        if (auto* focused = context_->GetFocusElement()) focused->Blur();
    }
    if (document_) document_->Hide();
    if (homeDocument_) homeDocument_->Hide();
    if (profileDocument_) profileDocument_->Hide();
    if (onlineDocument_) onlineDocument_->Hide();
    if (settingsDocument_) settingsDocument_->Hide();
    if (editorDocument_) editorDocument_->Hide();
    if (resultsDocument_) resultsDocument_->Hide();
    if (skinDocument_) skinDocument_->Hide();
    visiblePage_ = page;
    if (page == Page::Home && homeDocument_) {
        homeDocument_->Show();
        lastHomeNotice_.clear();
        if (auto* notice = homeDocument_->GetElementById("home-notice"))
            notice->SetInnerRML("");
    } else if (page == Page::Online && onlineDocument_) {
        onlineDocument_->Show();
        onlinePresenter_.Attach(onlineDocument_);
    } else if (page == Page::Profile && profileDocument_) {
        profileDocument_->Show();
        profileRevision_=~std::uint64_t(0);
    } else if (page == Page::Play && document_) {
        document_->Show();
        playPresenter_.Attach(document_);
    } else if (page == Page::Settings && settingsDocument_) {
        settingsDocument_->Show();
        settingsPresenter_.Attach(settingsDocument_);
    } else if (page == Page::Skin && skinDocument_) {
        skinDocument_->Show();
        skinPresenter_.Attach(skinDocument_);
    } else if (page == Page::Results && resultsDocument_) {
        resultsDocument_->Show();
        resultsPresenter_.Attach(resultsDocument_);
    } else if (page == Page::Editor && editorDocument_) {
        editorDocument_->Show();
        editorPresenter_.Attach(editorDocument_);
        lastEditorLayoutTab_ = -1;
    }
    ::SetMouseCursor(MOUSE_CURSOR_DEFAULT);
}

bool NativeMenuUi::ShowingProfile() const noexcept { return visiblePage_==Page::Profile; }

bool NativeMenuUi::ShowingScreen(Screen screen) const noexcept {
    switch (screen) {
        case Screen::Home: return ShowingHome();
        case Screen::SongSelect: return ShowingPlay();
        case Screen::Settings: return ShowingSettings();
        case Screen::Editor: return ShowingEditor();
        case Screen::Results: return ShowingResults();
        case Screen::Skin: return ShowingSkin();
        case Screen::Profile: return ShowingProfile();
        case Screen::Online: return ShowingOnline();
        case Screen::Play:
        case Screen::Listen: return false;
    }
    return false;
}

bool NativeMenuUi::ShowingHome() const noexcept {
    return visiblePage_ == Page::Home;
}

bool NativeMenuUi::ShowingPlay() const noexcept {
    return visiblePage_ == Page::Play;
}

bool NativeMenuUi::ShowingSettings() const noexcept {
    return visiblePage_ == Page::Settings;
}
bool NativeMenuUi::ShowingEditor() const noexcept {
    return visiblePage_ == Page::Editor;
}
bool NativeMenuUi::EditorTextFocused() const noexcept {
    const auto* focus = context_ ? context_->GetFocusElement() : nullptr;
    return ShowingEditor() && focus &&
        (focus->GetTagName()=="input"||focus->GetTagName()=="textarea");
}
bool NativeMenuUi::ShowingResults() const noexcept {
    return visiblePage_ == Page::Results;
}
bool NativeMenuUi::ShowingSkin() const noexcept {
    return visiblePage_ == Page::Skin;
}
Rectangle NativeMenuUi::SkinColorWheelBounds() const noexcept {
    if (!ShowingSkin() || !skinDocument_) return {};
    return RmlElementBounds(skinDocument_->GetElementById("skin-wheel-canvas"));
}
Rectangle NativeMenuUi::SkinColorWheelClipBounds() const noexcept {
    if (!ShowingSkin() || !skinDocument_) return {};
    if (auto* controls = skinDocument_->GetElementById("skin-controls")) {
        return RmlElementBounds(controls->GetParentNode());
    }
    return {};
}
Rectangle NativeMenuUi::SkinPreviewBounds() const noexcept {
    if (!ShowingSkin() || !skinDocument_) return {};
    return RmlElementBounds(skinDocument_->GetElementById("skin-preview-canvas"));
}

Rectangle NativeMenuUi::HomeWordmarkBounds() const noexcept {
    if (!ShowingHome() || !homeDocument_) return {};
    return RmlElementBounds(homeDocument_->GetElementById("home-wordmark"));
}

void NativeMenuUi::Hide() {
    if (visiblePage_ == Page::None) return;
    Activate(Page::None);
}

void NativeMenuUi::ProcessEvent(Rml::Event& event) {
    auto* target = event.GetTargetElement();
    if (!target) return;
    if (ShowingConfirmation()) {
        if (event.GetType()=="click") confirmation_.Click(target);
        if (event.GetType()=="change") confirmation_.Change(target,event.GetParameter<Rml::String>("value",""));
        return;
    }
    if (visiblePage_ == Page::Home) {
        if (event.GetType() != "click") return;
        while (target && !target->HasAttribute("data-action"))
            target = target->GetParentNode();
        if (!target) return;
        const std::string action =
            target->GetAttribute<Rml::String>("data-action", "");
        if (action == "home-play") pendingHomeAction_=HomeAction::Play;
        else if (action == "home-editor") pendingHomeAction_=HomeAction::Editor;
        else if (action == "home-skins") pendingHomeAction_=HomeAction::Skins;
        else if (action == "home-settings") pendingHomeAction_=HomeAction::Settings;
        else if (action == "home-exit") pendingHomeAction_=HomeAction::Exit;
        else if (action == "home-profile") pendingHomeAction_=HomeAction::Profile;
        else if (action == "home-account") pendingHomeAction_=HomeAction::Account;
        else if (action == "home-online") pendingHomeAction_=HomeAction::Online;
        else if (action == "home-privacy") pendingHomeAction_=HomeAction::Privacy;
        else if (action == "privacy-back") pendingHomeAction_=HomeAction::PrivacyBack;
        else if (action == "privacy-refresh") pendingHomeAction_=HomeAction::PrivacyRefresh;
        else if (action == "privacy-export") pendingHomeAction_=HomeAction::PrivacyExport;
        else if (action == "privacy-delete") pendingHomeAction_=HomeAction::PrivacyDeletion;
        else if (action == "manage-login") pendingHomeAction_=HomeAction::ManageLogin;
        return;
    }
    if (visiblePage_ == Page::Online) {
        if(event.GetType()=="click") onlinePresenter_.Click(target);
        return;
    }
    if (visiblePage_ == Page::Profile) {
        if (event.GetType()!="click") return;
        while (target && !target->HasAttribute("data-action")) target=target->GetParentNode();
        if (!target) return;
        const auto action=target->GetAttribute<Rml::String>("data-action","");
        if (action=="profile-prev") profilePageDelta_=-1;
        else if (action=="profile-next") profilePageDelta_=1;
        return;
    }
    if (visiblePage_ == Page::Settings) {
        settingsPresenter_.ProcessEvent(event);
        return;
    }
    if (visiblePage_ == Page::Editor) {
        editorPresenter_.ProcessEvent(event);
        return;
    }
    if (visiblePage_ == Page::Results) {
        resultsPresenter_.ProcessEvent(event);
        return;
    }
    if (visiblePage_ == Page::Skin) {
        skinPresenter_.ProcessEvent(event);
        return;
    }
    if (visiblePage_ == Page::Play) playPresenter_.ProcessEvent(event);
}

bool NativeMenuUi::RefreshLayoutMetrics() {
    const int width = GetScreenWidth(), height = GetScreenHeight();
    bool layoutChanged = false;
    if (width != lastWidth_ || height != lastHeight_) {
        layoutChanged = true;
        context_->SetDimensions({std::max(1,width),std::max(1,height)});
        if (confirmationContext_)
            confirmationContext_->SetDimensions({std::max(1,width),std::max(1,height)});
        lastWidth_ = width; lastHeight_ = height;
    }
    // Both native contexts and custom canvases share a readable UI scale.
    // Window size contributes to density, never to fixed element coordinates.
    const float density = NativeUiDensity(width, height, GetWindowScaleDPI().x);
    if (std::abs(density - lastDensity_) > 0.01f) {
        context_->SetDensityIndependentPixelRatio(density);
        if (confirmationContext_) confirmationContext_->SetDensityIndependentPixelRatio(density);
        lastDensity_ = density;
        layoutChanged = true;
    }
    return layoutChanged;
}

void NativeMenuUi::PumpInput(bool dispatchKeyboard, bool forceLayout,
                             bool dispatchEnter) {
    // Resolve new dimensions and DPI before dispatching pointer events.
    if (RefreshLayoutMetrics() || forceLayout) context_->Update();
    DispatchInput(dispatchKeyboard, true, true, dispatchEnter);
}

void NativeMenuUi::DispatchInput(bool dispatchKeyboard, bool dispatchButtons,
                                 bool dispatchWheel, bool dispatchEnter) {
    const int mods = Modifiers();
    const auto mouse = GetMousePosition();
    context_->ProcessMouseMove(static_cast<int>(mouse.x),
                               static_cast<int>(mouse.y), mods);
    if (dispatchButtons && IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
        context_->ProcessMouseButtonDown(0, mods);
    if (dispatchButtons && IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
        context_->ProcessMouseButtonUp(0, mods);
    const float wheel = GetMouseWheelMove();
    if (dispatchWheel && wheel != 0) context_->ProcessMouseWheel(-wheel, mods);
    // Exclusive key capture, manual offset and calibration must never leak
    // their keyboard events into RmlUi buttons or navigation.
    if (!dispatchKeyboard) return;
    for (int key = KEY_A; key <= KEY_Z; ++key) {
        const auto name = ToRmlKey(key);
        if (IsKeyPressed(key)) context_->ProcessKeyDown(name, mods);
        if (IsKeyReleased(key)) context_->ProcessKeyUp(name, mods);
    }
    for (int key = KEY_ZERO; key <= KEY_NINE; ++key) {
        const auto name = ToRmlKey(key);
        if (IsKeyPressed(key)) context_->ProcessKeyDown(name, mods);
        if (IsKeyReleased(key)) context_->ProcessKeyUp(name, mods);
    }
    for (const int key : kUiKeys) {
        if (!dispatchEnter && (key == KEY_ENTER || key == KEY_KP_ENTER)) continue;
        const auto name = ToRmlKey(key);
        if (IsKeyPressed(key)) context_->ProcessKeyDown(name, mods);
        if (IsKeyReleased(key)) context_->ProcessKeyUp(name, mods);
    }
    int codepoint = 0;
    while ((codepoint = GetCharPressed()) != 0) {
        const auto scalar=static_cast<std::uint32_t>(codepoint);
        if(core::utf8::IsControl(scalar))continue;
        const auto text=core::utf8::Encode(scalar);
        if(!text.empty())context_->ProcessTextInput(text);
    }
}

void NativeMenuUi::UpdateEditor(EditorUiState& ui, FrameInput& input,
                                const std::string& title, bool dirty,
                                double rate, bool playing,
                                long long songTimeMs,
                                const core::ChartEditor& draft,
                                const GameSettings& settings,
                                const EditorSetView& setView) {
    if (!EditorAvailable()) return;
    Activate(Page::Editor);
    // The document now fills the actual context. No per-widget resize
    // arithmetic or virtual-canvas offsets are written into RCSS.
    editorPresenter_.BeginFrame(ui, input);
    editorPresenter_.Sync(ui, title, dirty, rate, playing, songTimeMs,
                          &draft, &settings, &setView);
    const bool tabChanged = lastEditorLayoutTab_ != static_cast<int>(ui.tab);
    if (RefreshLayoutMetrics() || tabChanged) context_->Update();
    lastEditorLayoutTab_ = static_cast<int>(ui.tab);
    ReadEditorLayout(ui);
    const auto pointer = ui.layout.coordinates.ToVirtual(GetMousePosition());
    const bool pressed = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
    const bool held = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
    const bool released = IsMouseButtonReleased(MOUSE_BUTTON_LEFT);
    const auto dispatch = editorPointerRouter_.Route(
        ui.layout, pointer, pressed, held, released, ui.comparisonPickerOpen);
    if (ui.tab==EditorTab::Set && ui.requestDifficultyTitleFocus) {
        auto* name=dynamic_cast<Rml::ElementFormControlInput*>(
            editorDocument_->GetElementById("editor-difficulty-title"));
        if(name && !name->HasAttribute("disabled") && name->Focus()) {
            name->Select();
            ui.requestDifficultyTitleFocus=false;
        }
    }
    // Native fields own all text input. Canvas gestures may still commit
    // the field by blurring it before the semantic command is dispatched.
    const bool nativeTyping = EditorTextFocused();
    if (nativeTyping) {
        // Text owns keyboard only. Pointer presses must still reach
        // the clicked control or the canvas on the same gesture.
        const auto pointer = input.editor;
        input.editor = EditorControls{};
        input.editor.textOwnsKeyboard=true;
        input.editor.mouse=pointer.mouse;
        input.editor.mouseClick = pointer.mouseClick;
        input.editor.mouseHeld = pointer.mouseHeld;
        input.editor.mouseReleased = pointer.mouseReleased;
        input.editor.mouseWheel = pointer.mouseWheel;
        SuppressGlobalMenuShortcuts(input);
        if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
            if (auto* focus = context_->GetFocusElement()) {
                const auto mouse = GetMousePosition();
                if (!CheckCollisionPointRec(mouse, RmlElementBounds(focus)))
                    focus->Blur();
            }
        }
    }
    if (pressed && !dispatch.nativeButtons && !nativeTyping)
        if (auto* focus = context_->GetFocusElement()) focus->Blur();
    // Route the entire physical gesture to one owner BEFORE Rml receives
    // events. In particular, a comparison-popup dismissal cannot produce
    // a native click on release, and a native click cannot author a note.
    const bool multiline=EditorTextFocused()&&context_->GetFocusElement()->GetTagName()=="textarea";
    const bool enter=IsKeyPressed(KEY_ENTER)||IsKeyPressed(KEY_KP_ENTER);
    const bool commitMultiline=multiline&&enter&&(Modifiers()&Rml::Input::KM_CTRL);
    DispatchInput(nativeTyping && EditorTextFocused() && !ui.comparisonPickerOpen,
                  dispatch.nativeButtons, dispatch.nativeWheel,!multiline);
    // RmlUi's multiline widget receives newline through text input,
    // not its no-op LineBreak key handler. Raylib does not emit a text
    // character for Enter, so explicitly dispatch one on the native path.
    if (nativeTyping && EditorTextFocused()) {
        if (IsKeyPressed(KEY_ESCAPE)) editorPresenter_.CancelFocusedField();
        else if (enter&&(!multiline||commitMultiline))
            context_->GetFocusElement()->Blur();
        else if(enter&&context_->GetFocusElement()->GetTagName()=="textarea")
            context_->ProcessTextInput(Rml::String("\n"));
    }
    if (ui.comparisonPickerOpen) {
        auto* panel = editorDocument_->GetElementById("editor-compare-panel");
        if (IsKeyPressed(KEY_TAB))
            MoveRmlModalFocus(panel,context_->GetFocusElement(),
                IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))
            ActivateRmlModalButton(panel,context_->GetFocusElement());
    } else if (!nativeTyping) {
        if (IsKeyPressed(KEY_TAB)) {
            // Tab belongs to native focus traversal.
            context_->ProcessKeyDown(Rml::Input::KI_TAB,Modifiers());
        }
        if (auto* focus = context_->GetFocusElement();
            focus && focus->GetTagName() == "button" &&
            (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) {
            if (ui.tab == EditorTab::Set &&
                focus->GetAttribute<Rml::String>("data-action", "") == "set-difficulty" &&
                focus->GetAttribute<Rml::String>("data-id", "") == ui.setSelectedId)
                input.editor.enterChart = true;
            else
                focus->Click();
            input.editor.enter = false;
        }
    }
    if (dispatch.nativeButtons) {
        input.editor.mouseClick = false;
        input.editor.mouseHeld = false;
        input.editor.mouseReleased = false;
        if (pressed || held || released) input.startPressed = false;
        if (pressed) input.backPressed = false;
    }
    if (dispatch.nativeWheel) input.editor.mouseWheel = 0.0f;
    input.editor.mouse = pointer;
    // The later SyncEditor call publishes the post-command render
    // geometry; this input frame uses the pre-dispatch snapshot.
    editorPresenter_.EndFrame();
}
void NativeMenuUi::ReadEditorLayout(EditorUiState& ui) const noexcept {
    EditorLayoutSnapshot snapshot;
    snapshot.native = true;
    snapshot.coordinates = ViewportTransform::NativeUi(lastDensity_);
    const auto slot = [&](const char* id) -> Rectangle {
        return snapshot.coordinates.ToVirtualBounds(
            RmlElementBounds(editorDocument_->GetElementById(id)));
    };
    snapshot.overview = slot("editor-overview-slot");
    snapshot.timeline = ui.tab == EditorTab::Route ? slot("editor-note-ruler") : Rectangle{};
    snapshot.preview = ui.tab == EditorTab::Route ? slot("editor-preview-slot") : Rectangle{};
    ui.layout = snapshot;
}

void NativeMenuUi::SyncEditor(EditorUiState& ui,
                              const std::string& title,const std::string& status,bool dirty,
                              double rate, bool playing,
                              long long songTimeMs,
                              const core::ChartEditor& draft,
                              const GameSettings& settings,
                              const EditorSetView& setView) {
    if (!ShowingEditor() || !EditorAvailable()) return;
    RefreshLayoutMetrics(); // also refresh during modal/transition-only frames
    editorPresenter_.Sync(ui,title,dirty,rate,playing,songTimeMs,
                          &draft,&settings,&setView);
    editorPresenter_.SyncStatus(ui,status);
    context_->Update();
    ReadEditorLayout(ui);
}

void NativeMenuUi::UpdateSettings(GameSettings& settings, SettingsUi& ui,
                                  FrameInput& input, MenuEvents& events,
                                  bool exclusiveKeyboardInput) {
    if (!SettingsAvailable()) return;
    Activate(Page::Settings);
    settingsPresenter_.BeginFrame(settings, ui, input, events);
    settingsPresenter_.Sync();
    const bool keyboard = !exclusiveKeyboardInput &&
        ui.capturing < 0 && !ui.editingGlobalOffset && !ui.calibrationOpen;
    PumpInput(keyboard);
    if (keyboard) {
        if (auto* focus = context_->GetFocusElement();
            focus && focus->GetTagName() == "button" &&
            (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)))
            focus->Click();
    }
    // A focused Settings action must not trigger global menu shortcuts.
    if (ui.capturing >= 0 || ui.editingGlobalOffset || ui.calibrationOpen) {
        SuppressGlobalMenuShortcuts(input);
    } else if (auto* focus = context_->GetFocusElement();
               focus && focus->GetTagName() == "button") {
        // Keep keyboard Back, but never activate another screen's shortcuts
        // while a control is focused.
        SuppressGlobalMenuShortcuts(input, true);
    }
    settingsPresenter_.Sync();
    context_->Update();
    settingsPresenter_.EndFrame();
}

void NativeMenuUi::SyncPrivacy(const HomeMenuUi& home) {
    if(privacyPanelOpen_&&(privacyOpenOwner_!=home.privacyOwner||!home.accountSettingsAvailable)){
        privacyPanelOpen_=false;privacyOpenOwner_.clear();
    }
    const bool open=privacyPanelOpen_;
    auto element=[this](const char* id){return homeDocument_->GetElementById(id);};
    const bool buttonVisible=!open&&home.accountSettingsAvailable;
    if(lastPrivacyButton_!=buttonVisible){
        element("home-privacy")->SetProperty("display",buttonVisible?"inline-block":"none");
        lastPrivacyButton_=buttonVisible;
    }
    if(lastPrivacyOpen_!=open){
        element("home-main")->SetProperty("display",open?"none":"flex");
        element("home-privacy-panel")->SetProperty("display",open?"flex":"none");
        lastPrivacyOpen_=open;
        lastPrivacyRevision_=~std::uint64_t(0);
        lastManagementRevision_=~std::uint64_t(0);
    }
    if(!open)return;
    const auto& management=home.management;
    if(lastManagementRevision_!=management.revision||lastManagementEnabled_!=home.managementEnabled){
        using M=account::ManagementPhase;
        lastManagementRevision_=management.revision;lastManagementEnabled_=home.managementEnabled;
        const bool busy=management.phase==M::Queued||management.phase==M::Running;
        auto* button=element("home-manage-login");
        if(home.managementEnabled&&!busy)button->RemoveAttribute("disabled");
        else button->SetAttribute("disabled",true);
        UpdateRmlText(element("home-management-status"),busy?"OPENING BROWSER":
            management.phase==M::Opened?"CONTINUE IN YOUR BROWSER":
            management.phase==M::Failed?"IDENTITY CONSOLE UNAVAILABLE":"");
    }
    const auto& view=home.privacy;
    if(lastPrivacyRevision_==view.revision&&lastPrivacyEnabled_==home.privacyEnabled)return;
    lastPrivacyRevision_=view.revision;lastPrivacyEnabled_=home.privacyEnabled;
    using P=account::MapFetchPhase;using S=account::PrivacyState;using F=online::FetchStatus;
    const bool busy=view.phase==P::Queued||view.phase==P::Running;
    const bool ready=view.phase==P::Succeeded&&view.playerId==home.privacyOwner&&view.page.has_value();
    auto enable=[&](const char* id,bool value){
        auto* button=element(id);if(value)button->RemoveAttribute("disabled");else button->SetAttribute("disabled",true);
    };
    auto receiptText=[](const std::optional<account::PrivacyReceipt>& receipt){
        if(!receipt)return std::string("NO REQUEST");
        const auto state=receipt->state==S::Pending?"PENDING":receipt->state==S::Fulfilled?"FULFILLED":"DECLINED";
        return std::string(state)+" / "+receipt->id;
    };
    UpdateRmlText(element("home-privacy-export-state"),ready?"EXPORT: "+receiptText(view.page->exportRequest):"EXPORT: STATUS UNKNOWN");
    UpdateRmlText(element("home-privacy-deletion-state"),ready?"DELETION: "+receiptText(view.page->deletionRequest):"DELETION: STATUS UNKNOWN");
    auto available=[](const std::optional<account::PrivacyReceipt>& receipt){
        return !receipt||(receipt->state!=S::Pending&&receipt->version<2147483646);
    };
    enable("home-privacy-export",home.privacyEnabled&&ready&&available(view.page->exportRequest));
    enable("home-privacy-delete",home.privacyEnabled&&ready&&available(view.page->deletionRequest));
    enable("home-privacy-refresh",home.privacyEnabled&&!busy);
    std::string status=busy?"CHECKING SERVER":ready?"RESOLVED REQUESTS CAN BE RENEWED AFTER 24 HOURS":
        view.phase==P::Failed?(view.status==F::RateLimited?"REQUEST LIMITED / REFRESH LATER":"STATUS UNCONFIRMED / REFRESH BEFORE RETRY"):
        "REFRESH STATUS TO CONTINUE";
    if(!home.privacyEnabled)status=home.privacyOwner.empty()?"SIGN IN TO REQUEST GAME DATA":"WAIT FOR ACCOUNT SESSION";
    UpdateRmlText(element("home-privacy-status"),status);
}

void NativeMenuUi::UpdateHome(FrameInput& input, const std::string& status,
                              const HomeMenuUi& home, MenuEvents& events, bool canBrowseOnline) {
    if (!HomeAvailable()) return;
    const auto& profileLabel = home.profile.label;
    Activate(Page::Home);
    pendingHomeAction_=HomeAction::None;
    if (profileLabel!=lastProfileLabel_) {
        if (auto* element=homeDocument_->GetElementById("home-profile-label"))
            UpdateRmlText(element,profileLabel);
        lastProfileLabel_=profileLabel;
    }
    const auto& accountView = home.account;
    if (accountView.visible != lastAccountView_.visible || accountView.action != lastAccountView_.action ||
        accountView.button != lastAccountView_.button || accountView.status != lastAccountView_.status) {
        if (auto* panel = homeDocument_->GetElementById("home-account-panel"))
            panel->SetProperty("display", accountView.visible ? "flex" : "none");
        if (auto* button = homeDocument_->GetElementById("home-account")) {
            if (accountView.action == account::Action::None) button->SetAttribute("disabled",true);
            else button->RemoveAttribute("disabled");
            UpdateRmlText(button, accountView.button);
        }
        if (auto* label = homeDocument_->GetElementById("home-account-status"))
            UpdateRmlText(label, accountView.status);
        lastAccountView_ = accountView;
    }
    SyncPrivacy(home);
    const bool onlineVisible=canBrowseOnline&&OnlineAvailable()&&!privacyPanelOpen_;
    if(onlineVisible!=lastOnlineVisible_) {
        if(auto* button=homeDocument_->GetElementById("home-online"))
            button->SetProperty("display",onlineVisible?"inline-block":"none");
        lastOnlineVisible_=onlineVisible;
    }
    const bool failed = status.find("FAILED") != std::string::npos ||
        status.find("UNAVAILABLE") != std::string::npos ||
        status.find("NOT SAVED") != std::string::npos;
    const std::string notice = failed ? status : "";
    if (notice != lastHomeNotice_) {
        if (auto* element = homeDocument_->GetElementById("home-notice"))
            UpdateRmlText(element,notice);
        lastHomeNotice_ = notice;
    }
    PumpInput();
    // RmlUi activates focused buttons with Space; support Enter as well,
    // without allowing the Home default shortcut to steal focus activation.
    if (auto* focus = context_->GetFocusElement();
        focus && focus->GetTagName() == "button" &&
        (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)))
        focus->Click();
    const bool privacyBack=input.backPressed;
    if (auto* focused = context_->GetFocusElement();
        focused && focused->GetTagName() == "button")
        SuppressGlobalMenuShortcuts(input);
    if(privacyPanelOpen_){
        const bool back=privacyBack||pendingHomeAction_==HomeAction::PrivacyBack;
        SuppressGlobalMenuShortcuts(input);
        if(back){privacyPanelOpen_=false;privacyOpenOwner_.clear();pendingHomeAction_=HomeAction::None;SyncPrivacy(home);}
    }
    auto privacy=[&](account::PrivacyAction action){
        if(!home.privacyEnabled||home.privacyOwner.empty())return;
        events.privacyAction=action;events.privacyOwner=home.privacyOwner;events.privacyRevision=home.privacy.revision;
    };
    switch (pendingHomeAction_) {
        case HomeAction::Privacy:
            if(home.accountSettingsAvailable){
                privacyPanelOpen_=true;privacyOpenOwner_=home.privacyOwner;SyncPrivacy(home);
                privacy(account::PrivacyAction::Refresh);
            }
            break;
        case HomeAction::PrivacyBack:privacyPanelOpen_=false;privacyOpenOwner_.clear();SyncPrivacy(home);break;
        case HomeAction::PrivacyRefresh:if(privacyPanelOpen_)privacy(account::PrivacyAction::Refresh);break;
        case HomeAction::PrivacyExport:if(privacyPanelOpen_)privacy(account::PrivacyAction::Export);break;
        case HomeAction::PrivacyDeletion:if(privacyPanelOpen_)privacy(account::PrivacyAction::Deletion);break;
        case HomeAction::ManageLogin:
            if(privacyPanelOpen_&&home.managementEnabled)events.manageAccount=true;
            break;
        case HomeAction::Play: input.requestedScreen = Screen::SongSelect; break;
        case HomeAction::Editor: input.requestedScreen = Screen::Editor; break;
        case HomeAction::Skins: input.requestedScreen = Screen::Skin; break;
        case HomeAction::Settings: input.requestedScreen = Screen::Settings; break;
        case HomeAction::Exit: input.closeRequested = true; break;
        case HomeAction::Profile: input.requestedScreen=Screen::Profile; break;
        case HomeAction::Online:
            if(onlineVisible) input.requestedScreen=Screen::Online;
            break;
        case HomeAction::Account:
            if (accountView.visible) events.accountAction = accountView.action;
            break;
        case HomeAction::None: break;
    }
    // Enter on a focused button cannot double-trigger the Home PLAY shortcut.
    const auto* focus = context_->GetFocusElement();
    if (pendingHomeAction_!=HomeAction::None ||
        (focus && focus->GetTagName() == "button"))
        input.startPressed = false;
    context_->Update();
}

CatalogCommand NativeMenuUi::UpdateOnline(FrameInput& input,const account::OnlineBrowserView& view,
    std::string_view playbackError) {
    if(!OnlineAvailable())return {};
    Activate(Page::Online);
    const bool changed=onlinePresenter_.Sync(view.session,view.catalog,view.fetch,view.launch,playbackError,
        view.queue,view.history,view.leaderboard,view.profile,view.ranking,view.review);
    PumpInput(true,changed,false);
    auto* focus=context_->GetFocusElement();
    const bool typing=focus&&focus->GetTagName()=="input";
    const bool enter=IsKeyPressed(KEY_ENTER)||IsKeyPressed(KEY_KP_ENTER);
    if(typing){
        if(enter&&focus->GetId()!="online-review-reason")onlinePresenter_.Search();
        if(IsKeyPressed(KEY_ESCAPE))focus->Blur();
    }else if(focus&&focus->GetTagName()=="button"&&!focus->HasAttribute("disabled")&&enter)
        focus->Click();
    SuppressGlobalMenuShortcuts(input,!typing);
    SyncOnlineThumbnail();
    context_->Update();
    if(input.backPressed) { onlinePresenter_.TakeCommand(); return {}; }
    return onlinePresenter_.TakeCommand();
}

void NativeMenuUi::UpdateProfile(FrameInput& input,PlayerProfileView& view) {
    if (!ProfileAvailable()) return;
    Activate(Page::Profile);
    profilePageDelta_=0;
    PumpInput();
    if (auto* focus=context_->GetFocusElement();
        focus && focus->GetTagName()=="button" &&
        (IsKeyPressed(KEY_ENTER)||IsKeyPressed(KEY_KP_ENTER))) focus->Click();
    const int keys=static_cast<int>(IsKeyPressed(KEY_RIGHT))-static_cast<int>(IsKeyPressed(KEY_LEFT));
    view.StepPage(profilePageDelta_?profilePageDelta_:keys);
    input.startPressed=false;
    if (profileRevision_!=view.revision || profilePage_!=view.page) {
        const auto set=[&](const std::string& id,const std::string& value) {
            if (auto* e=profileDocument_->GetElementById(id)) UpdateRmlText(e,value);
        };
        const auto show=[&](const std::string& id,bool visible) {
            if (auto* e=profileDocument_->GetElementById(id)) e->SetProperty("display",visible?"flex":"none");
        };
        const bool ready=view.state==ProfileLoadState::Ready;
        set("profile-summary",view.label);
        set("profile-count",ready?"BEST SCORES / "+std::to_string(view.snapshot.summary.ratedDifficulties):"BEST SCORES");
        set("profile-empty",ready && view.snapshot.bestScores.empty()?"No rated scores yet.":"");
        for (std::size_t i=0;i<PlayerProfileView::kRows;++i) {
            const auto suffix=std::to_string(i);
            const auto index=view.page*PlayerProfileView::kRows+i;
            const bool visible=ready && index<view.snapshot.bestScores.size();
            show("profile-row-"+suffix,visible);
            if (!visible) continue;
            const auto& item=view.snapshot.bestScores[index];
            set("profile-rank-"+suffix,std::to_string(index+1));
            set("profile-title-"+suffix,item.result.songTitle+" / "+item.result.chartTitle);
            set("profile-mods-"+suffix,FormatRunMods(item.result));
            set("profile-acc-"+suffix,TextFormat("%.2f%%",item.result.grades.AccuracyPercent()));
            set("profile-pp-"+suffix,TextFormat("%.1f PP",item.pp));
        }
        set("profile-page",ready?std::to_string(view.page+1)+" / "+std::to_string(view.PageCount()):"");
        const auto disable=[&](const char* id,bool disabled) {
            if (auto* e=profileDocument_->GetElementById(id)) {
                if (disabled) e->SetAttribute("disabled",true);
                else e->RemoveAttribute("disabled");
            }
        };
        disable("profile-prev",!ready || view.page==0);
        disable("profile-next",!ready || view.page+1>=view.PageCount());
        profileRevision_=view.revision;
        profilePage_=view.page;
    }
    context_->Update();
}

MenuEvents NativeMenuUi::Update(const SongLibrary& library, SongSelectUi& ui,
                                FrameInput& input) {
    if (!Available()) return {};
    if (visiblePage_ != Page::Play) {
        Activate(Page::Play);
        playPresenter_.SetSearch(ui.search);
    }
    const float oldDensity = lastDensity_;
    const auto scroll = playPresenter_.ReadScrollPosition(oldDensity);
    if (RefreshLayoutMetrics()) {
        context_->Update();
        if (oldDensity > 0.0f && oldDensity != lastDensity_)
            playPresenter_.RestoreScrollPosition(scroll,lastDensity_);
    }
    playPresenter_.BeginFrame(library,ui,lastDensity_);
    playPresenter_.Sync();
    // The library presenter owns Enter (including keypad Enter). A modal
    // also owns Tab and text/arrow events: never route them to the library.
    const bool modsWereOpen = ui.modsOpen;
    auto* overlay = document_->GetElementById("mods-overlay");
    auto* close = document_->GetElementById("mods-close");
    // Resolve real viewport geometry before distinguishing a row tap
    // from a drag. A delayed tap produces one native click on release.
    context_->Update();
    const auto mouse=GetMousePosition();
    const auto treePointer=playPresenter_.RouteTreePointer(mouse.x,mouse.y,
        IsMouseButtonPressed(MOUSE_BUTTON_LEFT),IsMouseButtonDown(MOUSE_BUTTON_LEFT),
        IsMouseButtonReleased(MOUSE_BUTTON_LEFT));
    DispatchInput(!modsWereOpen,treePointer.nativeButtons,true,false);
    if (treePointer.clickOnRelease) {
        context_->ProcessMouseButtonDown(0,Modifiers());
        context_->ProcessMouseButtonUp(0,Modifiers());
        input.startPressed=false;
    }
    playPresenter_.DragScroll(mouse.x,mouse.y,IsMouseButtonPressed(MOUSE_BUTTON_RIGHT),
                             IsMouseButtonDown(MOUSE_BUTTON_RIGHT));
    if (modsWereOpen) {
        if (!ui.modsOpen) {
            // A pointer dismissal must not activate the now-hidden button
            // or fall through to a library shortcut in the same frame.
            SuppressGlobalMenuShortcuts(input);
        } else {
            FocusRmlModalControlIfOutside(overlay,close);
            auto* focus = context_->GetFocusElement();
            if (IsKeyPressed(KEY_TAB)) {
                MoveRmlModalFocus(overlay,focus,
                    IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
            } else if (RmlFocusWithin(overlay,focus) &&
                       focus->GetTagName()=="input") {
                // Preserve native range-widget keyboard handling without
                // forwarding Tab or typed characters to the background.
                const int modifiers = Modifiers();
                for (const int key : {KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN,KEY_HOME,KEY_END}) {
                    if (!IsKeyPressed(key) && !IsKeyPressedRepeat(key)) continue;
                    const auto code = ToRmlKey(key);
                    context_->ProcessKeyDown(code,modifiers);
                    context_->ProcessKeyUp(code,modifiers);
                }
            } else if (IsKeyPressed(KEY_SPACE)) {
                input.startPressed=true;
            }
            if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT) ||
                IsMouseButtonReleased(MOUSE_BUTTON_LEFT))
                input.startPressed=false;
        }
    }
    playPresenter_.ProcessKeyboard(input);
    playPresenter_.Sync();
    context_->Update();
    if (ui.modsOpen) FocusRmlModalControlIfOutside(overlay,close);
    else playPresenter_.FocusSelectedDifficulty();
    return playPresenter_.EndFrame();
}

MenuEvents NativeMenuUi::UpdateSkin(Skin& draft, SkinUi& ui,
                                      FrameInput& input) {
    MenuEvents events;
    if (!SkinAvailable()) return events;
    Activate(Page::Skin);
    const auto fileShortcut = SkinFileShortcut(input);
    const bool backShortcut = input.backPressed;
    SuppressGlobalMenuShortcuts(input);
    skinPresenter_.BeginFrame(draft, ui, input, events);
    skinPresenter_.Sync();
    const bool modalWasOpen = !ui.pendingDeleteProfile.empty();
    auto* modal = skinDocument_->GetElementById("skin-delete-panel");
    auto* cancel = skinDocument_->GetElementById("skin-delete-cancel");
    if (modalWasOpen && !RmlFocusWithin(modal,context_->GetFocusElement())) {
        context_->Update();
        FocusRmlModalControlIfOutside(modal,cancel);
    }
    PumpInput(!modalWasOpen);
    skinPresenter_.UpdatePointer(SkinColorWheelBounds());
    auto* focus = context_->GetFocusElement();
    const bool editing = focus && focus->GetTagName() == "input";
    if (modalWasOpen || !ui.pendingDeleteProfile.empty()) {
        // The confirmation is exclusive, including keyboard activation.
        if (modalWasOpen && !ui.pendingDeleteProfile.empty()) {
            if (IsKeyPressed(KEY_Y)) events.skinCommand = SkinCommand::DeleteProfile;
            else if (IsKeyPressed(KEY_N) || IsKeyPressed(KEY_ESCAPE)) {
                ui.pendingDeleteProfile.clear();
                ui.notice = "SKIN DELETION CANCELED";
                ui.noticeError = false;
            } else if (IsKeyPressed(KEY_TAB))
                MoveRmlModalFocus(modal,focus,
                    IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT));
            else if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))
                ActivateRmlModalButton(modal,focus);
        }
    } else if (editing && IsKeyPressed(KEY_ESCAPE)) {
        skinPresenter_.FinishFocusedText(false);
    } else if (editing && (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) {
        skinPresenter_.FinishFocusedText(true);
    } else if (!editing) {
        if (focus && focus->GetTagName() == "button" &&
            (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER))) {
            if (!focus->HasAttribute("disabled")) focus->Click();
        } else if (events.skinCommand == SkinCommand::None) {
            if (backShortcut) input.backPressed = true;
            else events.skinCommand = fileShortcut;
        }
    }
    skinPresenter_.Sync();
    context_->Update();
    if (!ui.pendingDeleteProfile.empty())
        FocusRmlModalControlIfOutside(modal,cancel);
    skinPresenter_.EndFrame();
    return events;
}

MenuEvents NativeMenuUi::UpdateResults(FrameInput& input,
    const RunResult* selected, const core::GradeCounts& grades, int total,
    const std::string& chartTitle, bool historical, const SongSelectUi& history,const online::VerifiedScore* verified) {
    MenuEvents events;
    if (!ResultsAvailable()) return events;
    Activate(Page::Results);
    const float oldDensity = lastDensity_;
    const float scrollDp = resultsPresenter_.ReadScrollDp(oldDensity);
    if (RefreshLayoutMetrics()) {
        context_->Update();
        if (oldDensity > 0.0f && oldDensity != lastDensity_)
            resultsPresenter_.RestoreScrollDp(scrollDp,lastDensity_);
    }
    const auto keyboard = TakeResultsKeyboard(input);
    resultsPresenter_.BeginFrame(selected, grades, total, chartTitle,
                                 historical, history, input, events, verified);
    resultsPresenter_.Sync();
    PumpInput(true,true,false);
    bool consumed = input.startPressed || input.openEditorPressed ||
                    events.viewResultIndex >= 0 || events.watchReplay;
    if (!consumed && keyboard.activate) {
        if (auto* focus = context_->GetFocusElement();
            focus && focus->GetTagName() == "button") {
            consumed = true;
            if (!focus->HasAttribute("disabled")) focus->Click();
        }
    }
    ApplyResultsKeyboard(input,keyboard,historical,consumed);
    context_->Update();
    resultsPresenter_.Sync();
    context_->Update();
    resultsPresenter_.EndFrame();
    return events;
}

void NativeMenuUi::SyncConfirmation(const ConfirmationView& view) {
    if (!ConfirmationAvailable()) return;
    const bool wasVisible = confirmation_.Visible();
    const bool changed = !confirmation_.SamePrompt(view);
    if (changed) {
        confirmationPressed_ = false;
        editorPointerRouter_.Reset();
        if (wasVisible) {
            // Retire the old overlay's pointer capture before its replacement.
            confirmationContext_->ProcessMouseMove(-1,-1,Modifiers());
            confirmationContext_->ProcessMouseButtonUp(0,Modifiers());
            confirmation_.TakeChoice();
        }
        if (view.visible && !wasVisible) confirmationDocument_->Show();
    }
    const bool modelChanged = confirmation_.Sync(view);
    if (view.visible && !wasVisible) {
        // Cancel a press in the underlying context without losing its text
        // focus; Cancel on the dialog returns to the same editing control.
        // ProcessEvent already routes exclusively to the visible overlay.
        context_->ProcessMouseMove(-1,-1,Modifiers());
        context_->ProcessMouseButtonUp(0,Modifiers());
    }
    if (!view.visible) {
        if (wasVisible) confirmationDocument_->Hide();
        return;
    }
    const bool metricsChanged = RefreshLayoutMetrics();
    if (metricsChanged) context_->Update();
    if (modelChanged || metricsChanged || changed) confirmationContext_->Update();
    confirmation_.FocusCancelIfOutside();
}

ConfirmationChoice NativeMenuUi::UpdateConfirmation(const ConfirmationView& view) {
    SyncConfirmation(view);
    if (!ShowingConfirmation()) return ConfirmationChoice::None;
    const int mods = Modifiers();
    const auto mouse = GetMousePosition();
    confirmationContext_->ProcessMouseMove(static_cast<int>(mouse.x),static_cast<int>(mouse.y),mods);
    if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT)) {
        confirmationPressed_ = true;
        confirmationContext_->ProcessMouseButtonDown(0,mods);
    }
    // A release belonging to the button that opened the modal is not
    // confirmation input. Require a fresh press in this context.
    if (IsMouseButtonReleased(MOUSE_BUTTON_LEFT) && confirmationPressed_) {
        confirmationPressed_ = false;
        confirmationContext_->ProcessMouseButtonUp(0,mods);
    }
    const float wheel = GetMouseWheelMove();
    if (wheel != 0) confirmationContext_->ProcessMouseWheel(-wheel,mods);
    auto* panel = confirmation_.Panel();
    auto* focus = confirmationContext_->GetFocusElement();
    if (IsKeyPressed(KEY_TAB)) {
        if (MoveRmlModalFocus(panel,focus,IsKeyDown(KEY_LEFT_SHIFT)||IsKeyDown(KEY_RIGHT_SHIFT)) && view.taiko)
            confirmationContext_->GetFocusElement()->ScrollIntoView({Rml::ScrollAlignment::Nearest});
    } else if (IsKeyPressed(KEY_ENTER)||IsKeyPressed(KEY_KP_ENTER))
        ActivateRmlModalButton(panel,focus);
    focus = confirmationContext_->GetFocusElement();
    const bool numberFocused=focus && focus->HasAttribute("data-weight-text");
    if (numberFocused) {
        for (const auto key:{KEY_LEFT,KEY_RIGHT,KEY_HOME,KEY_END,KEY_BACKSPACE,KEY_DELETE,KEY_A,KEY_C,KEY_V,KEY_X}) {
            if (!IsKeyPressed(key) && !IsKeyPressedRepeat(key)) continue;
            const auto code=ToRmlKey(key);
            confirmationContext_->ProcessKeyDown(code,mods);
            confirmationContext_->ProcessKeyUp(code,mods);
        }
        int cp=0;
        while ((cp=GetCharPressed())!=0)
            if ((cp>='0' && cp<='9') || cp=='.' || cp==',' || cp=='e' || cp=='E' || cp=='-' || cp=='+')
                confirmationContext_->ProcessTextInput(Rml::String(1,static_cast<char>(cp)));
    } else if (focus && focus->HasAttribute("data-weight")) {
        for (const auto key:{KEY_LEFT,KEY_RIGHT}) {
            if (!IsKeyPressed(key) && !IsKeyPressedRepeat(key)) continue;
            const auto code=key==KEY_LEFT ? Rml::Input::KI_LEFT : Rml::Input::KI_RIGHT;
            confirmationContext_->ProcessKeyDown(code,mods);
            confirmationContext_->ProcessKeyUp(code,mods);
        }
    }
    const bool accelerators = !numberFocused &&
        !(mods & (Rml::Input::KM_CTRL | Rml::Input::KM_ALT));
    const auto keyboard = ChooseConfirmation(view,accelerators && IsKeyPressed(KEY_S),
        accelerators && IsKeyPressed(KEY_Y),(accelerators && IsKeyPressed(KEY_N))||IsKeyPressed(KEY_ESCAPE));
    const auto pointer = confirmation_.TakeChoice();
    if (accelerators && keyboard==ConfirmationChoice::None && pointer==ConfirmationChoice::None)
        confirmation_.TaikoShortcuts(IsKeyPressed(KEY_S),IsKeyPressed(KEY_G),IsKeyPressed(KEY_R));
    confirmationContext_->Update();
    if (keyboard==ConfirmationChoice::Approve && !confirmation_.CanApprove())
        return ConfirmationChoice::None;
    return keyboard != ConfirmationChoice::None ? keyboard : pointer;
}

void NativeMenuUi::RenderConfirmation() {
    if (!ShowingConfirmation()) return;
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    confirmationContext_->Render();
    renderer_.EnableScissorRegion(false);
    EndBlendMode();
}

void NativeMenuUi::ReleaseOnlineThumbnail() noexcept {
    if(onlineThumbnail_.id)UnloadTexture(onlineThumbnail_);
    onlineThumbnail_={};
    onlineThumbnailPage_.reset();
}
void NativeMenuUi::SyncOnlineThumbnail(){
    const auto page=onlinePresenter_.ThumbnailPage();
    if(page==onlineThumbnailPage_)return;
    ReleaseOnlineThumbnail();
    onlineThumbnailPage_=page;
    if(!page)return;
    // Fixed verified RGB raster prepared by the account worker. No file
    // access, image decoding or content hashing in the render path.
    Image image{};
    image.data=const_cast<char*>(page->thumbnailRgb.data());
    image.width=online::ThumbnailWidth;image.height=online::ThumbnailHeight;
    image.mipmaps=1;image.format=PIXELFORMAT_UNCOMPRESSED_R8G8B8;
    onlineThumbnail_=LoadTextureFromImage(image);
    if(onlineThumbnail_.id)SetTextureFilter(onlineThumbnail_,TEXTURE_FILTER_BILINEAR);
}
void NativeMenuUi::DrawOnlineThumbnail(){
    if(!ShowingOnline()||!onlineThumbnail_.id||!onlineDocument_||
        onlinePresenter_.ThumbnailPage()!=onlineThumbnailPage_)return;
    const auto bounds=RmlElementBounds(onlineDocument_->GetElementById("online-thumbnail"));
    if(bounds.width<=0||bounds.height<=0)return;
    const float scale=std::min(bounds.width/online::ThumbnailWidth,bounds.height/online::ThumbnailHeight);
    const float w=online::ThumbnailWidth*scale,h=online::ThumbnailHeight*scale;
    DrawTexturePro(onlineThumbnail_,{0,0,float(online::ThumbnailWidth),float(online::ThumbnailHeight)},
        {bounds.x+(bounds.width-w)*0.5f,bounds.y+(bounds.height-h)*0.5f,w,h},{0,0},0,WHITE);
}

void NativeMenuUi::Render() {
    if (!context_ || visiblePage_ == Page::None) return;
    BeginBlendMode(BLEND_ALPHA_PREMULTIPLY);
    context_->Render();
    renderer_.EnableScissorRegion(false);
    EndBlendMode();
    DrawOnlineThumbnail();
}

} // namespace locus::app

#include "core/chart_difficulty.h"
#include "core/performance.h"
#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/ElementText.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/RenderInterface.h>
#include <RmlUi/Core/StyleTypes.h>
#include "app/rml_ui_text.h"
#include "app/native_catalog_ui.h"
#include "app/native_settings_ui.h"
#include "app/menu_controller.h"
#include "app/menu_ui.h"
#include "app/ui_scale.h"
#include "app/rml_modal_focus.h"
#include "app/rml_confirmation.h"
#include "app/rml_native_files.h"
#include "rml_test_support.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace {

using locus::tests::NullRenderer;
using locus::tests::TestFontAvailable;

bool HasButtonLabels(Rml::Element* root) {
    if (!root) return true;
    if (root->GetTagName() == "button") {
        bool wrapped = false;
        for (int i = 0; i < root->GetNumChildren(); ++i) {
            if (auto* child = root->GetChild(i);
                child && child->GetTagName() == "span" &&
                child->IsClassSet("button-label")) {
                wrapped = true;
                break;
            }
        }
        // A geometric icon-only control has a descriptive title and is
        // covered by an explicit geometry/visibility check below.
        if (root->IsClassSet("icon-only") &&
            !root->GetAttribute<Rml::String>("title","").empty()) wrapped=true;
        if (!wrapped) {
            std::cerr << "RML_LAYOUT_FAIL: button missing text wrapper: "
                      << root->GetId() << '\n';
            return false;
        }
    }
    for (int i = 0; i < root->GetNumChildren(); ++i)
        if (!HasButtonLabels(root->GetChild(i))) return false;
    return true;
}

bool Check(bool condition, const char* reason) {
    if (!condition) std::cerr << "RML_LAYOUT_FAIL: " << reason << '\n';
    return condition;
}

// Visibility alone is insufficient: a caption can render at the bottom
// border even while every element has a valid positive layout rectangle.
// Check RmlUi's final physical line-box geometry, not source CSS strings.
bool LabelCentered(Rml::Element* button, float tolerance = 3.0f) {
    if (!button) return false;
    Rml::Element* label = nullptr;
    for (int i = 0; i < button->GetNumChildren(); ++i) {
        auto* child = button->GetChild(i);
        if (child && child->IsClassSet("button-label")) {
            label = child;
            break;
        }
    }
    if (!label) return false;
    const float labelCenter = label->GetAbsoluteTop() + 
                              label->GetOffsetHeight() * 0.5f;
    const float buttonCenter = button->GetAbsoluteTop() +
                               button->GetOffsetHeight() * 0.5f;
    if (std::abs(labelCenter - buttonCenter) > tolerance) {
        std::cerr << "RML_LAYOUT_FAIL: off-center label on "
                  << button->GetId() << " (delta="
                  << (labelCenter - buttonCenter) << ")\n";
        return false;
    }
    return true;
}

bool SymbolCentered(Rml::Element* button,Rml::Element* symbol,float tolerance=3.0f) {
    return button && symbol && symbol->GetDisplay()!=Rml::Style::Display::None &&
        symbol->GetOffsetWidth()>0 && symbol->GetOffsetHeight()>0 &&
        std::abs(symbol->GetAbsoluteLeft()+symbol->GetOffsetWidth()*0.5f-
            button->GetAbsoluteLeft()-button->GetOffsetWidth()*0.5f)<=tolerance &&
        std::abs(symbol->GetAbsoluteTop()+symbol->GetOffsetHeight()*0.5f-
            button->GetAbsoluteTop()-button->GetOffsetHeight()*0.5f)<=tolerance;
}

} // namespace

int main(int argc, char** argv) {
    const auto root = std::filesystem::current_path();
    (void)argc; (void)argv;
    const auto uiPath = [&](const char* file) { return (root / "assets/ui/rml" / file).generic_u8string(); };
    locus::app::RmlNativeFiles files;
    Rml::SetFileInterface(&files);
    NullRenderer renderer;
    Rml::SetRenderInterface(&renderer);
    if (!Rml::Initialise()) return 1;
    bool ok = true;
    // A valid CSS rectangle cannot prove readable UI. Load a real font and
    // require actual textured glyph geometry from RmlUi's render stage.
    ok &= Check(TestFontAvailable(), "RmlUi can load an installed font face");
    auto* context = Rml::CreateContext("headless-layout", {1280, 720});
    if (!context) { Rml::Shutdown(); return 1; }
    const std::string path = uiPath("play.rml");
    auto* document = context->LoadDocument(path);
    ok &= Check(document != nullptr, "native PLAY document parses");
    if (document) {
        document->Show();
        context->Update();
        ok &= Check(HasButtonLabels(document),
                    "PLAY buttons contain explicit text elements");
        renderer.texturedDraws = 0;
        context->Render();
        ok &= Check(renderer.texturedDraws > 0,
                    "PLAY font glyphs produce textured render geometry");
        auto* left = document->GetElementById("details");

        auto* right = document->GetElementById("library");
        auto* search = document->GetElementById("search");
        auto* results = document->GetElementById("results-scroll");
        auto* metric = document->GetElementById("metric-speed");
        ok &= Check(left && right && search && results && metric &&
                    !document->GetElementById("search-field") &&
                    !document->GetElementById("set-button") &&
                    !document->GetElementById("heading") && left->GetAbsoluteTop() < 20.0f,
                    "PLAY has separate summary, metrics and real action controls");
        // RmlUi supplies no user-agent CSS. Without explicit display:block
        // on divs, summary values form a single overlapping inline row.
        for (const char* id : {"song-title", "song-author",
                               "song-meta", "chart-title", "chart-notes"}) {
            auto* element = document->GetElementById(id);
            ok &= Check(element && element->GetDisplay() ==
                                      Rml::Style::Display::Block,
                        "PLAY metadata fields must have block layout");
        }
        if (left && right) {
            ok &= Check(left->GetOffsetHeight() > 680.0f &&
                        right->GetOffsetHeight() > 680.0f,
                        "PLAY uses full height without a navigation header");
            const float x0 = left->GetAbsoluteLeft();
            const float x1 = right->GetAbsoluteLeft();
            const float w1 = right->GetOffsetWidth();
            ok &= Check(x1 >= x0 + left->GetOffsetWidth() &&
                        x1 + w1 <= 1280.1f && w1 > 400.0f,
                        "1280x720: left/right flex panels have no overlap");

            context->SetDimensions({1920, 810});
            context->Update();
            const float wideRight = right->GetOffsetWidth();
            ok &= Check(wideRight > w1 + 200.0f &&
                        right->GetAbsoluteLeft() +
                            wideRight <= 1920.1f,
                        "ultrawide: list grows with available space");

            context->SetDimensions({800, 540});
            context->Update();
            const float narrow = right->GetOffsetWidth();
            ok &= Check(narrow > 0 &&
                        right->GetAbsoluteLeft() + narrow <= 800.1f,
                        "800-wide window: no horizontal overflow");
        }
        if (search && results)
            ok &= Check(search->GetOffsetHeight() > 20.0f &&
                        results->GetOffsetHeight() >= 0,
                        "search has focusable layout; results can scroll");
    }
    // HOME uses the shared context and adaptive buttons, not fixed hitboxes.
    auto* home = context->LoadDocument(uiPath("home.rml"));
    ok &= Check(home != nullptr, "native HOME document parses");
    if (home) {
        if (document) document->Hide();
        home->Show();
        context->SetDimensions({960, 540});
        context->Update();
        auto* wordmark = home->GetElementById("home-wordmark");
        ok &= Check(HasButtonLabels(home),
                    "HOME buttons contain explicit text elements");
        renderer.texturedDraws = 0;
        context->Render();
        ok &= Check(renderer.texturedDraws > 0,
                    "HOME button labels produce textured glyph geometry");

        ok &= Check(wordmark != nullptr, "HOME wordmark is present");
        if (wordmark) {
            ok &= Check(wordmark->GetTagName() == "div",
                        "HOME logo is raylib-backed, not an unloaded RmlUi image");
            std::ifstream image("assets/ui/wordmark.png", std::ios::binary);
            std::array<unsigned char, 24> header{};
            image.read(reinterpret_cast<char*>(header.data()), header.size());
            constexpr std::array<unsigned char, 8> png = {
                0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a};
            const auto dimension = [&](int i) {
                return (static_cast<unsigned int>(header[i]) << 24) |
                       (static_cast<unsigned int>(header[i + 1]) << 16) |
                       (static_cast<unsigned int>(header[i + 2]) << 8) |
                       static_cast<unsigned int>(header[i + 3]);
            };
            ok &= Check(image.gcount() == static_cast<std::streamsize>(header.size()) &&
                        std::equal(png.begin(), png.end(), header.begin()) &&
                        dimension(16) == 460 && dimension(20) == 136,
                        "Approved 460x136 PNG wordmark exists and is intact");
        }
        auto* actions = home->GetElementById("home-actions");
        auto* play = home->GetElementById("home-play");
        auto* editor = home->GetElementById("home-editor");
        auto* exit = home->GetElementById("home-exit");
        auto* accountPanel = home->GetElementById("home-account-panel");
        auto* accountButton = home->GetElementById("home-account");
        auto* localProfile = home->GetElementById("home-profile");
        ok &= Check(accountPanel && accountButton && localProfile, "HOME online and local controls");
        if (accountPanel && accountButton && localProfile) {
            accountPanel->SetProperty("display","flex");
            context->Update();
            ok &= Check(accountButton->GetAbsoluteLeft() >= localProfile->GetAbsoluteLeft()+localProfile->GetOffsetWidth() &&
                accountButton->GetAbsoluteLeft()+accountButton->GetOffsetWidth() <= 960.1f &&
                LabelCentered(accountButton), "online button fits beside local profile");
            accountPanel->SetProperty("display","none");
            context->Update();
        }
        ok &= Check(actions && play && editor && exit,
                    "HOME has real navigation controls");
        if (play && editor && exit && wordmark) {
            ok &= Check(LabelCentered(play) && LabelCentered(editor) &&
                        LabelCentered(exit),
                        "HOME button captions are vertically centered");
            // Direct text updates must preserve the button's child node and
            // focusable identity, even when captions contain markup characters.
            auto* label = play->GetChild(0);
            const std::string literal = u8"Карта <tag> & \"quote\" 'apostrophe'";
            const std::string escaped = u8"Карта &lt;tag&gt; &amp; &quot;quote&quot; &#39;apostrophe&#39;";
            ok &= Check(locus::app::EscapeRml(literal)==escaped,
                        "shared RML escaping preserves UTF-8 and protects text/attributes");
            locus::app::UpdateRmlText(play,literal);
            auto* text = label ? dynamic_cast<Rml::ElementText*>(label->GetChild(0)) : nullptr;
            ok &= Check(play->GetChild(0) == label && label &&
                        label->IsClassSet("button-label") && text && text->GetText()==literal,
                        "RmlUi literal text update preserves UTF-8 and button DOM identity");
            locus::app::UpdateRmlText(play, "PLAY");
            auto* first = home->FindNextTabElement(home, true);
            auto* second = first ? home->FindNextTabElement(first, true)
                                 : nullptr;
            ok &= Check(first == play && second == editor,
                        "HOME keyboard Tab reaches PLAY then EDITOR");
            ok &= Check(play->GetOffsetWidth() > 100.0f &&
                        editor->GetAbsoluteLeft() >=
                            play->GetAbsoluteLeft() + play->GetOffsetWidth() &&
                        exit->GetAbsoluteLeft() + exit->GetOffsetWidth() <= 960.1f,
                        "960x540: HOME actions fit");
            context->SetDimensions({800, 450});
            context->Update();
            ok &= Check(editor->GetAbsoluteLeft() >=
                            play->GetAbsoluteLeft() + play->GetOffsetWidth() &&
                        exit->GetAbsoluteLeft() + exit->GetOffsetWidth() <= 800.1f,
                        "800x450: HOME actions fit");
            context->SetDimensions({1536, 960});
            context->SetDensityIndependentPixelRatio(locus::app::NativeUiDensity(1536,960,1));
            context->Update();
            ok &= Check(play->GetOffsetHeight() >= 120.0f &&
                        wordmark->GetOffsetWidth() >= 550.0f &&
                        wordmark->GetAbsoluteTop() + wordmark->GetOffsetHeight() <=
                            play->GetAbsoluteTop() - 70.0f,
                        "1536x960 at OS DPI 100%: real UI scale keeps Home readable");
            context->SetDimensions({1920,1200});
            context->SetDensityIndependentPixelRatio(locus::app::NativeUiDensity(1920,1200,1));
            context->Update();
            ok &= Check(play->GetOffsetHeight() >= 155.0f && wordmark->GetOffsetWidth() >= 720.0f &&
                        LabelCentered(play),
                        "1920x1200 at OS DPI 100%: Home controls remain proportional");
            context->SetDimensions({1920, 810});
            context->SetDensityIndependentPixelRatio(1.5f);
            context->Update();
            ok &= Check(actions->GetOffsetWidth() > 0 &&
                        exit->GetAbsoluteLeft() + exit->GetOffsetWidth() <= 1920.1f,
                        "1920x810: HOME actions fit");
        }
    }
    // SETTINGS shares the same context, with independent scrolling bindings.
    auto* settingsDoc = context->LoadDocument(uiPath("settings.rml"));
    ok &= Check(settingsDoc != nullptr, "native SETTINGS document parses");
    if (settingsDoc) {
        if (home) home->Hide();
        settingsDoc->Show();
        context->SetDimensions({960, 540});
        context->SetDensityIndependentPixelRatio(1.f);
        context->Update();
        auto* left = settingsDoc->GetElementById("settings-display");
        ok &= Check(HasButtonLabels(settingsDoc),
                    "SETTINGS buttons contain explicit text elements");
        renderer.texturedDraws = 0;
        context->Render();
        ok &= Check(renderer.texturedDraws > 0,
                    "SETTINGS font glyphs produce textured render geometry");

        auto* right = settingsDoc->GetElementById("settings-bindings");
        auto* bindings = settingsDoc->GetElementById("bind-scroll");
        auto* modal = settingsDoc->GetElementById("settings-calibration");
        auto* volume = settingsDoc->GetElementById("value-volume");
        ok &= Check(left && right && bindings && modal && volume,
                    "SETTINGS contains Display, Audio, bindings and calibration");
        if (right)
            ok &= Check(right->GetAbsoluteTop() < 20.0f &&
                        right->GetOffsetHeight() > 470.0f,
                        "SETTINGS uses space reclaimed from navigation header");
        if (modal) {
            auto* apply = settingsDoc->GetElementById("calibration-apply");
            locus::app::SetRmlModalVisibility(modal,true);
            context->Update();
            ok &= Check(apply && apply->Focus() &&
                        locus::app::RmlFocusWithin(modal,context->GetFocusElement()),
                        "calibration starts close regression with nested focus");
            locus::app::SetRmlModalVisibility(modal,false);
            context->Update();
            ok &= Check(!locus::app::RmlFocusWithin(modal,context->GetFocusElement()),
                        "closing calibration releases focus before hiding");
        }
        // Exercise the production presenter, not a copied markup fixture.
        {
            using namespace locus::app;
            NativeSettingsUi presenter;
            GameSettings settings;
            SettingsUi ui;
            FrameInput input;
            MenuEvents events;
            presenter.Attach(settingsDoc);
            presenter.BeginFrame(settings,ui,input,events);
            presenter.Sync();
            context->Update();
            auto* list=settingsDoc->GetElementById("bind-list");
            auto* bindingRow=list ? list->GetChild(0) : nullptr;
            auto* button=bindingRow ? bindingRow->GetChild(1) : nullptr;
            ok &= Check(bindingRow && right &&
                        bindingRow->GetOffsetWidth()>right->GetOffsetWidth()*.65f &&
                        HasButtonLabels(list),
                        "production settings rows fill the panel with explicit labels");
            auto* name=bindingRow ? bindingRow->GetChild(0) : nullptr;
            ok &= Check(name && name->GetDisplay()==Rml::Style::Display::Block &&
                        name->GetOffsetWidth()>30.0f,
                        "production binding name has nonzero block layout");
            ok &= Check(button && button->Focus(),"binding accepts keyboard focus");
            ui.capturing=0;
            presenter.Sync();
            context->Update();
            ok &= Check(button && list->GetChild(0)->GetChild(1)==button &&
                        button->IsClassSet("capturing") &&
                        context->GetFocusElement()==button,
                        "capturing a key retains row and focus");
            settings.keys[0]=KEY_W;
            ui.capturing=-1;
            presenter.Sync();
            context->Update();
            ok &= Check(button && list->GetChild(0)->GetChild(1)==button &&
                        !button->IsClassSet("capturing") &&
                        context->GetFocusElement()==button,
                        "rebinding updates the existing button rather than rebuilding the list");
            presenter.EndFrame();
            presenter.Attach(nullptr);
        }
        if (left && right) {
            ok &= Check(right->GetAbsoluteLeft() > left->GetAbsoluteLeft() &&
                        right->GetAbsoluteLeft() +
                            right->GetOffsetWidth() <= 960.1f,
                        "960x540: SETTINGS columns fit side by side");
            context->SetDimensions({1536, 960});
            context->SetDensityIndependentPixelRatio(1.6f);
            context->Update();
            ok &= Check(right->GetAbsoluteLeft() +
                            right->GetOffsetWidth() <= 1536.1f,
                        "1536x960: SETTINGS scales without overflow");
        }
    }
    // Editor shell allocates real flex regions for the raylib renderer.
    auto* editorDoc = context->LoadDocument(uiPath("editor.rml"));
    ok &= Check(editorDoc != nullptr, "EDITOR shell parses");
    if (editorDoc) {
        if (settingsDoc) settingsDoc->Hide();
        editorDoc->Show();
        context->SetDimensions({960, 540});
        context->SetDensityIndependentPixelRatio(1.0f);
        context->Update();
        auto* canvas = editorDoc->GetElementById("editor-canvas");
        for (const char* id : {"editor-tool-mirror-h", "editor-tool-mirror-v",
                               "editor-tool-rotate-ccw", "editor-tool-rotate-cw",
                               "editor-tool-test", "editor-pad-7",
                               "editor-pad-0", "editor-pad-1",
                               "editor-pad-4"}) {
            ok &= Check(LabelCentered(editorDoc->GetElementById(id)),
                        "EDITOR label centered inside its RmlUi button");
        }
        for (const char* id : {"editor-tool-mirror-h", "editor-tool-mirror-v",
                               "editor-tool-rotate-ccw", "editor-tool-rotate-cw",
                               "editor-tool-test", "editor-pad-7", "editor-pad-0",
                               "editor-pad-4", "editor-pad-3", "editor-pad-1",
                               "editor-pad-6", "editor-pad-2", "editor-pad-5"}) {
            const auto* icon = editorDoc->GetElementById(id);
            ok &= Check(icon != nullptr, "vector glyph button exists");
        }
        auto* transport=editorDoc->GetElementById("editor-preview-play");
        auto* triangle=editorDoc->GetElementById("editor-play-symbol");
        auto* pause=editorDoc->GetElementById("editor-pause-symbol");
        auto* pauseLeft=editorDoc->GetElementById("editor-pause-left");
        auto* pauseRight=editorDoc->GetElementById("editor-pause-right");
        ok &= Check(SymbolCentered(transport,triangle) && pause &&
            pause->GetDisplay()==Rml::Style::Display::None,"PLAY triangle is centered and pause hidden");
        if (transport && pause && pauseLeft && pauseRight && triangle) {
            transport->SetClass("preview-running",true);
            context->Update();
            ok &= Check(SymbolCentered(transport,pause) &&
                triangle->GetDisplay()==Rml::Style::Display::None &&
                pauseLeft->GetOffsetWidth()>=4.0f && pauseRight->GetOffsetWidth()>=4.0f &&
                pauseLeft->GetAbsoluteLeft()+pauseLeft->GetOffsetWidth()<pauseRight->GetAbsoluteLeft() &&
                std::abs(pauseLeft->GetOffsetHeight()-pauseRight->GetOffsetHeight())<1.0f,
                "PAUSE has two visible separated bars instead of narrow font glyph");
            transport->SetClass("preview-running",false);
            context->Update();
        }
        ok &= Check(HasButtonLabels(editorDoc),
                    "EDITOR controls have text labels or descriptive geometric icons");
        renderer.texturedDraws = 0;
        context->Render();
        ok &= Check(renderer.texturedDraws > 0,
                    "EDITOR tools and transport labels produce glyph geometry");

        auto* set = editorDoc->GetElementById("editor-set-ui");
        auto* route = editorDoc->GetElementById("editor-route-ui");
        auto* audio = editorDoc->GetElementById("editor-set-audio");
        auto* footer = editorDoc->GetElementById("editor-footer-playback");
        auto* rate = editorDoc->GetElementById("editor-preview-rate");
        ok &= Check(rate && rate->GetTagName() == "input" &&
                    rate->GetAttribute<Rml::String>("maxlength", "") == "3",
                    "EDITOR rate is a numeric-entry input, not a dropdown button");
        if (auto* control = dynamic_cast<Rml::ElementFormControlInput*>(rate)) {
            // Real RmlUi text editing must support replacing the value in one
            // gesture and a temporarily empty field (unlike the old immediate
            // clamp-on-change behavior).
            auto* parent = control->GetParentNode();
            ok &= Check(parent && std::abs(
                            control->GetAbsoluteLeft() +
                            control->GetOffsetWidth() * 0.5f -
                            (parent->GetAbsoluteLeft() +
                             parent->GetOffsetWidth() * 0.5f)) < 2.0f,
                        "EDITOR rate field is centered horizontally");
            ok &= Check(control->Focus(), "EDITOR rate input accepts focus");
            control->Select();
            int first = -1, last = -1;
            Rml::String selection;
            control->GetSelection(&first, &last, &selection);
            ok &= Check(first == 0 && last == 3 && selection == "100",
                        "EDITOR rate can select the entire initial value");
            control->SetValue("");
            ok &= Check(control->GetValue().empty(),
                        "EDITOR rate permits an empty intermediate value");
            control->SetValue("50");
            ok &= Check(control->GetValue() == "50",
                        "EDITOR rate accepts replacement without retained digits");
            control->Blur();
        }
        auto* time = editorDoc->GetElementById("editor-preview-time");
        auto* compass = editorDoc->GetElementById("editor-route-pad");
        auto* toolrail = editorDoc->GetElementById("editor-route-tools");
        ok &= Check(canvas && !editorDoc->GetElementById("editor-header") && set && route && audio &&
                    footer && rate && time && compass && toolrail,
                    "EDITOR has separate setup/authoring views and transport controls");
        if (footer && canvas) {
            ok &= Check(compass && toolrail &&
                compass->GetOffsetWidth() > 170.0f &&
                toolrail->GetAbsoluteLeft() + toolrail->GetOffsetWidth() <
                    compass->GetAbsoluteLeft(),
                "EDITOR ROUTE native compass and toolrail are separate");
            ok &= Check(footer->GetAbsoluteTop() > 470.0f && footer->GetAbsoluteTop()+footer->GetOffsetHeight() <= 540.1f,
                        "960x540: editor transport stays at the bottom");
            if (set && route) {
                set->SetProperty("display", "flex");
                route->SetProperty("display", "none");
                if (auto* status = editorDoc->GetElementById("editor-status"))
                    status->SetProperty("display", "block");
                context->Update();
                auto* metadata = editorDoc->GetElementById("editor-set-metadata");
                auto* difficulties = editorDoc->GetElementById("editor-set-difficulties");
                auto* name = editorDoc->GetElementById("editor-difficulty-title");
                ok &= Check(metadata && difficulties && name &&
                    metadata->GetAbsoluteLeft() < 20.0f &&
                    difficulties->GetAbsoluteLeft()+difficulties->GetOffsetWidth() <= 960.1f &&
                    audio && audio->GetAbsoluteLeft() >= metadata->GetAbsoluteLeft()+metadata->GetOffsetWidth() &&
                    audio->GetAbsoluteLeft()+audio->GetOffsetWidth() <= difficulties->GetAbsoluteLeft() &&
                    !editorDoc->GetElementById("editor-setup-enter") &&
                    metadata->GetAbsoluteTop() < 20.0f &&
                    metadata->GetOffsetHeight() > 425.0f,
                    "SONG SETUP uses three nonoverlapping native panels without an open button");
                auto* preview = editorDoc->GetElementById("editor-preview-ms");
                auto* attach = editorDoc->GetElementById("editor-attach-audio");
                auto* tempo = editorDoc->GetElementById("editor-tempo-list");
                auto* add = editorDoc->GetElementById("editor-tempo-add");
                ok &= Check(preview && preview->GetTagName() == "input" &&
                    attach && tempo && add && LabelCentered(attach) && LabelCentered(add) &&
                    tempo->GetAbsoluteTop() + tempo->GetOffsetHeight() <= add->GetAbsoluteTop()+1.0f,
                    "AUDIO & TIMING uses shared input/button controls and a bounded scroll list");
                // Simulate the same full-width setup sizing that the native
                // window adapter supplies on a 1280-wide logical viewport.
                const float originalWidth = audio->GetOffsetWidth();
                context->SetDimensions({1280, 540});

                context->Update();
                ok &= Check(audio->GetOffsetWidth() > originalWidth + 85.0f &&
                    difficulties->GetAbsoluteLeft()+difficulties->GetOffsetWidth() <= 1280.1f &&
                    metadata->GetAbsoluteLeft() < 20.0f,
                    "ultrawide Song Setup columns grow with actual window width");

            }
            context->SetDimensions({1536, 960});
            context->SetDensityIndependentPixelRatio(locus::app::NativeUiDensity(1536,960,1));
            context->Update();
            auto* setupName = editorDoc->GetElementById("editor-difficulty-title");
            auto* attachAudio = editorDoc->GetElementById("editor-attach-audio");
            auto* transportPlay = editorDoc->GetElementById("editor-preview-play");
            ok &= Check(footer->GetAbsoluteTop() < 960.0f &&
                        audio->GetAbsoluteTop() < 75.0f &&
                        setupName && setupName->GetOffsetHeight() >= 42.0f &&
                        attachAudio && attachAudio->GetOffsetHeight() >= 47.0f &&
                        transportPlay && transportPlay->GetOffsetHeight() >= 63.0f &&
                        LabelCentered(attachAudio) &&
                        SymbolCentered(transportPlay,editorDoc->GetElementById("editor-play-symbol")),
                        "1536x960 at OS DPI 100%: setup fields and transport are readable");
            set->SetProperty("display", "none");
            route->SetProperty("display", "flex");
            if (auto* status = editorDoc->GetElementById("editor-status"))
                status->SetProperty("display", "none");
            context->SetDensityIndependentPixelRatio(1.0f);
            context->SetDimensions({960,540});
            context->Update();
            auto* slot = editorDoc->GetElementById("editor-preview-slot");
            auto* ruler = editorDoc->GetElementById("editor-note-ruler");
            auto* overview = editorDoc->GetElementById("editor-overview-slot");
            if (slot && ruler && overview) {
                const float w = slot->GetOffsetWidth(), h = slot->GetOffsetHeight();
                context->SetDimensions({1280,720});
                context->Update();
                ok &= Check(slot->GetOffsetWidth() > w+300 && slot->GetOffsetHeight() > h+160 &&
                            ruler->GetAbsoluteTop()+ruler->GetOffsetHeight() <= slot->GetAbsoluteTop() &&
                            slot->GetAbsoluteTop()+slot->GetOffsetHeight() <= overview->GetAbsoluteTop(),
                            "native canvas slots grow in both dimensions and never overlap");
                const auto bottom = [](Rml::Element* e) {
                    return e->GetAbsoluteTop() + e->GetOffsetHeight();
                };
                const auto right = [](Rml::Element* e) {
                    return e->GetAbsoluteLeft() + e->GetOffsetWidth();
                };
                const auto inside = [&](Rml::Element* e, int width, int height) {
                    return e && e->GetOffsetWidth() > 0 && e->GetOffsetHeight() > 0 &&
                        e->GetAbsoluteLeft() >= -1.0f && e->GetAbsoluteTop() >= -1.0f &&
                        right(e) <= width+1.0f && bottom(e) <= height+1.0f;
                };
                struct Sample { int width, height; float monitorDpi; bool stacked; };
                for (const auto& sample : std::array<Sample,8>{{
                    {800,450,1.0f,false}, {1920,810,1.0f,false},
                    {1536,960,1.0f,false}, {1920,1200,1.0f,false},
                    {1920,1080,1.0f,false}, {2560,1080,1.0f,false},
                    {800,450,2.0f,false}, {900,1200,2.0f,true}}}) {
                    context->SetDimensions({sample.width,sample.height});
                    context->SetDensityIndependentPixelRatio(locus::app::NativeUiDensity(
                        sample.width,sample.height,sample.monitorDpi));
                    context->Update();
                    auto* compare = editorDoc->GetElementById("editor-tool-compare");
                    auto* options = editorDoc->GetElementById("editor-route-options");
                    ok &= Check(inside(slot,sample.width,sample.height) &&
                        inside(ruler,sample.width,sample.height) &&
                        inside(overview,sample.width,sample.height) &&
                        inside(compass,sample.width,sample.height) &&
                        inside(toolrail,sample.width,sample.height) &&
                        inside(compare,sample.width,sample.height) &&
                        inside(options,sample.width,sample.height) &&
                        bottom(ruler) <= slot->GetAbsoluteTop()+1.0f &&
                        bottom(slot) <= overview->GetAbsoluteTop()+1.0f,
                        "editor canvases and tools stay inside the viewport at each density/aspect");
                    if (sample.width >= 1536) {
                        auto* pad = editorDoc->GetElementById("editor-pad-4");
                        ok &= Check(compare && compare->GetOffsetHeight() >= 60.0f &&
                            pad && pad->GetOffsetHeight() >= 80.0f &&
                            ruler->GetOffsetHeight() >= 68.0f &&
                            slot->GetOffsetHeight() > sample.height*.65f,
                            "large 100%-DPI editor has readable tools and a large remaining canvas");
                    }
                    if (sample.stacked)
                        ok &= Check(bottom(toolrail) <= slot->GetAbsoluteTop()+1.0f &&
                            bottom(slot) <= compass->GetAbsoluteTop()+1.0f &&
                            slot->GetOffsetWidth() > sample.width*.8f,
                            "portrait editor reflows tools and inspector around the full-width preview");
                    else
                        ok &= Check(right(toolrail) <= slot->GetAbsoluteLeft()+1.0f &&
                            right(slot) <= compass->GetAbsoluteLeft()+1.0f,
                            "landscape editor keeps independent side rails");
                    auto* layer = editorDoc->GetElementById("editor-compare-layer");
                    auto* panel = editorDoc->GetElementById("editor-compare-panel");
                    auto* list = editorDoc->GetElementById("editor-compare-list");
                    auto* done = editorDoc->GetElementById("editor-compare-done");
                    if (layer && panel && list && done) {
                        layer->SetProperty("display","flex");
                        list->SetInnerRML("<div style='height:800dp; flex:0 0 800dp;'>ROWS</div>");
                        context->Update();
                        ok &= Check(inside(panel,sample.width,sample.height) &&
                            inside(done,sample.width,sample.height) &&
                            bottom(list) <= done->GetAbsoluteTop()+1.0f &&
                            list->GetScrollHeight()>list->GetClientHeight(),
                            "native compare modal stays inside viewport with scrollable rows");
                        list->SetInnerRML(
                            "<button id='compare-disabled' disabled=''><span class='button-label'>EDIT</span></button>"
                            "<button id='compare-add'><span class='button-label'>ADD</span></button>");
                        context->Update();
                        auto* add = editorDoc->GetElementById("compare-add");
                        ok &= Check(add && locus::app::MoveRmlModalFocus(panel,toolrail,false) &&
                            context->GetFocusElement()==add &&
                            locus::app::MoveRmlModalFocus(panel,add,false) &&
                            context->GetFocusElement()==done &&
                            locus::app::MoveRmlModalFocus(panel,done,false) &&
                            context->GetFocusElement()==add &&
                            locus::app::MoveRmlModalFocus(panel,add,true) &&
                            context->GetFocusElement()==done &&
                            !locus::app::RmlFocusWithin(panel,toolrail),
                            "shared modal focus wraps, skips disabled controls and excludes background");
                        if (auto* focus = context->GetFocusElement()) focus->Blur();
                        layer->SetProperty("display","none");
                        context->Update();
                    } else ok &= Check(false,"native compare modal exists");
                }
                // Portrait Song Setup must remain usable by scrolling the
                // actual container; no hidden fixed-coordinate inputs.
                route->SetProperty("display", "none");
                set->SetProperty("display", "flex");
                if (auto* status = editorDoc->GetElementById("editor-status"))
                    status->SetProperty("display", "block");
                context->Update();
                auto* meta = editorDoc->GetElementById("editor-set-metadata");
                auto* difficulties = editorDoc->GetElementById("editor-set-difficulties");
                ok &= Check(meta && difficulties && bottom(meta) <= audio->GetAbsoluteTop()+1.0f &&
                    bottom(audio) <= difficulties->GetAbsoluteTop()+1.0f &&
                    set->GetScrollHeight() > set->GetClientHeight() &&
                    inside(overview,900,1200),
                    "narrow Song Setup stacks its panels in a scrollable workspace");
                set->SetScrollTop(set->GetScrollHeight());
                context->Update();
                ok &= Check(set->GetScrollTop() > 0 &&
                    bottom(difficulties) <= bottom(set)+2.0f,
                    "scrolling reaches the last difficulty management actions");
            } else ok &= Check(false, "editor exposes all three canvas slots");
        }
    }
    auto* resultsDoc = context->LoadDocument(uiPath("results.rml"));
    ok &= Check(resultsDoc != nullptr, "native RESULTS document parses");
    if (resultsDoc) {
        if (editorDoc) editorDoc->Hide();
        resultsDoc->Show();
        context->SetDimensions({960, 540});
        context->SetDensityIndependentPixelRatio(1.0f);
        context->Update();
        ok &= Check(HasButtonLabels(resultsDoc), "RESULTS buttons contain labels");
        auto* accuracy = resultsDoc->GetElementById("results-accuracy");
        auto* rank = resultsDoc->GetElementById("results-rank");
        auto* retry = resultsDoc->GetElementById("results-retry");
        ok &= Check(accuracy && rank && retry && accuracy->GetOffsetWidth() > 0 &&
                    rank->GetOffsetHeight() > 0 &&
                    rank->GetAbsoluteLeft() > accuracy->GetAbsoluteLeft() &&
                    !resultsDoc->GetElementById("results-history") &&
                    !resultsDoc->GetElementById("results-edit"),
                    "RESULTS has score, rank and action regions without redundant history");
        context->SetDimensions({800, 450});
        context->Update();
        ok &= Check(retry && retry->GetAbsoluteLeft() + retry->GetOffsetWidth()
                    <= 800.1f && rank &&
                    rank->GetAbsoluteLeft()+rank->GetOffsetWidth() <= 800.1f,
                    "800x450 RESULTS actions and rank fit");
    }
    auto* skinDoc = context->LoadDocument(uiPath("skins.rml"));
    ok &= Check(skinDoc != nullptr, "native SKINS document parses");
    if (skinDoc) {
        if (resultsDoc) resultsDoc->Hide();
        skinDoc->Show();
        context->SetDimensions({960,540});
        context->SetDensityIndependentPixelRatio(1.0f);
        context->Update();
        auto* controls = skinDoc->GetElementById("skin-controls");
        auto* preview = skinDoc->GetElementById("skin-preview-canvas");
        auto* name = skinDoc->GetElementById("skin-name");
        auto* pathTab = skinDoc->GetElementById("skin-tab-path");
        auto* profilesTab = skinDoc->GetElementById("skin-tab-profiles");
        ok &= Check(profilesTab && pathTab &&
                    profilesTab->GetAbsoluteLeft()<pathTab->GetAbsoluteLeft(),
                    "SKINS tab precedes PATH");
        auto* deleteLayer = skinDoc->GetElementById("skin-delete-modal");
        auto* deletePanel = skinDoc->GetElementById("skin-delete-panel");
        auto* deleteCancel = skinDoc->GetElementById("skin-delete-cancel");
        ok &= Check(pathTab && pathTab->Focus() && deleteLayer && deletePanel && deleteCancel,
                    "skin modal regression has focused background and declared cancel");
        locus::app::SetRmlModalVisibility(deleteLayer,true);
        context->Update();
        locus::app::FocusRmlModalControlIfOutside(deletePanel,deleteCancel);
        ok &= Check(deleteCancel && context->GetFocusElement()==deleteCancel,
                    "skin deletion defaults to safe cancel");
        ok &= Check(locus::app::MoveRmlModalFocus(deletePanel,deleteCancel,false) &&
                    context->GetFocusElement()!=deleteCancel,
                    "skin deletion tab reaches the other action");
        auto* chosen = context->GetFocusElement();
        locus::app::FocusRmlModalControlIfOutside(deletePanel,deleteCancel);
        ok &= Check(context->GetFocusElement()==chosen,
                    "stable modal does not steal chosen focus");
        locus::app::SetRmlModalVisibility(deleteLayer,false);
        context->Update();
        ok &= Check(!locus::app::RmlFocusWithin(deleteLayer,context->GetFocusElement()),
                    "closing skin deletion releases nested focus");
        ok &= Check(HasButtonLabels(skinDoc) && controls && preview && name &&
                    pathTab && pathTab->GetAbsoluteTop() < 20.0f &&
                    preview->GetOffsetWidth() > 120.0f &&
                    preview->GetOffsetHeight() > 70.0f,
                    "SKINS contains responsive authoring panel and live preview");
        context->SetDimensions({800,450});
        context->Update();
        ok &= Check(preview && preview->GetAbsoluteLeft() + preview->GetOffsetWidth()
                    <= 800.1f, "800x450 SKINS preview fits");
    }
    if(skinDoc) skinDoc->Hide();
    auto* onlineDoc=context->LoadDocument(uiPath("online.rml"));
    ok &= Check(onlineDoc!=nullptr,"ONLINE document parses");
    if(onlineDoc) {
        using namespace locus::app;
        using P=account::MapFetchPhase;
        NativeCatalogUi presenter;
        presenter.Attach(onlineDoc);
        onlineDoc->Show();
        account::SessionView session;
        session.phase=account::SessionPhase::SignedIn;
        session.player=account::Player{"player-a","Alpha"};
        session.revision=1;
        auto page=std::make_shared<online::CatalogPage>();
        online::CatalogEntry entry;
        entry.revisionId="10000000-0000-0000-0000-000000000001";
        entry.title="<button data-action='online-download'>曲 & тест</button>";
        entry.artist="Artist";entry.difficulty="Hard";
        entry.stars=3.25;entry.ranked=true;entry.difficultyVersion=locus::core::kChartDifficultyVersion;entry.keyPresses=123;entry.audioDurationMs=3000;
        page->items.push_back(entry);page->next=entry.revisionId;
        account::CatalogView catalog;
        catalog.phase=P::Succeeded;catalog.playerId="player-a";catalog.page=page;catalog.revision=7;
        account::MapFetchView fetch;
        ok &= Check(presenter.Sync(session,catalog,fetch),"online page synchronized");
        ok &= Check(!presenter.Sync(session,catalog,fetch),"unchanged snapshot does not rebuild");
        auto* rankTab=onlineDoc->GetElementById("online-show-ranking");
        ok &= Check(rankTab&&!rankTab->HasAttribute("disabled"),"ranking tab available");
        if(rankTab){
            presenter.Click(rankTab);
            ok &= Check(presenter.TakeCommand().action==CatalogAction::Ranking,"ranking request");
            account::RankingView rv;
            rv.phase=P::Succeeded;rv.playerId="player-a";rv.revision=1;
            auto data=std::make_shared<online::RankingPage>();
            data->rankingVersion=1;data->performanceVersion=locus::core::kPerformanceVersion;data->refreshedAt="2026-11-29T10:00:00Z";
            const std::string target="20000000-0000-0000-0000-000000000001";
            data->items.push_back({target,"Beta",39.5,2});rv.page=data;
            presenter.Sync(session,catalog,fetch,{}, {}, {}, {},{}, {},rv);
            auto* list=onlineDoc->GetElementById("online-ranking-rows");
            ok &= Check(list&&list->GetNumChildren()==1,"ranking rows");
            if(list&&list->GetNumChildren()==1){
                presenter.Click(list->GetChild(0)->GetChild(0));
                const auto cmd=presenter.TakeCommand();
                ok &= Check(cmd.action==CatalogAction::Profile&&cmd.revisionId==target,"ranking opens player");
                presenter.Click(onlineDoc->GetElementById("online-profile-back"));
                ok &= Check(list->GetNumChildren()==1,"return to global ranking");
            }
            presenter.Click(onlineDoc->GetElementById("online-show-maps"));
            presenter.TakeCommand();presenter.Sync(session,catalog,fetch);
        }
        auto* rows=onlineDoc->GetElementById("online-rows");
        auto* download=onlineDoc->GetElementById("online-download");
        auto* next=onlineDoc->GetElementById("online-next");
        auto* cancel=onlineDoc->GetElementById("online-cancel-map");
        auto* scroll=onlineDoc->GetElementById("online-scroll");
        auto* play=onlineDoc->GetElementById("online-play");
        auto* cancelLaunch=onlineDoc->GetElementById("online-cancel-launch");
        ok &= Check(play&&cancelLaunch,"online launch controls exist");
        ok &= Check(rows&&rows->GetNumChildren()==1&&download&&download->HasAttribute("disabled")&&
            next&&!next->HasAttribute("disabled"),"initial selection and cursor controls");
        if(rows&&rows->GetNumChildren()==1&&download&&next&&cancel&&scroll&&play&&cancelLaunch) {
            auto* row=rows->GetChild(0);
            ok &= Check(row->GetNumChildren()==1&&row->GetChild(0)->GetNumChildren()==1,
                "external text cannot inject controls");
            presenter.Click(download);
            ok &= Check(presenter.TakeCommand().action==CatalogAction::None,"disabled command ignored");
            presenter.Click(row);
            ok &= Check(!download->HasAttribute("disabled")&&row->IsClassSet("selected"),"revision selected");
            auto* board=onlineDoc->GetElementById("online-show-leaderboard");
            ok &= Check(board&&!board->HasAttribute("disabled"),"leaderboard available on selected revision");
            if(board){
                presenter.Click(board);
                auto cmd=presenter.TakeCommand();
                ok &= Check(cmd.action==CatalogAction::Leaderboard&&cmd.revisionId==entry.revisionId&&
                    cmd.pageRevision==catalog.revision,"leaderboard command bound to selection");
                account::LeaderboardView view;
                view.phase=P::Succeeded;view.playerId="player-a";view.revisionId=entry.revisionId;view.revision=1;
                auto scores=std::make_shared<online::LeaderboardPage>();
                scores->revisionId=entry.revisionId;scores->performanceVersion=locus::core::kPerformanceVersion;
                const std::string target="20000000-0000-0000-0000-000000000001";
                scores->items.push_back({"attempt",target,"<b>Player</b>",12.5,99,10,100,0});
                view.page=scores;presenter.Sync(session,catalog,fetch,{}, {}, {}, {},view);
                auto* list=onlineDoc->GetElementById("online-leaderboard-rows");
                ok &= Check(list&&list->GetNumChildren()==1&&
                    list->GetChild(0)->GetChild(0)->GetNumChildren()==1,"ranked results rendered as escaped text");
                auto* refresh=onlineDoc->GetElementById("online-leaderboard-refresh");
                ok &= Check(refresh&&!refresh->HasAttribute("disabled"),"board refresh enabled");
                if(refresh){
                    presenter.Click(refresh);
                    ok &= Check(presenter.TakeCommand().action==CatalogAction::Leaderboard,"board refresh command");
                }
                if(list&&list->GetNumChildren()==1){
                    presenter.Click(list->GetChild(0)->GetChild(0));
                    const auto request=presenter.TakeCommand();
                    ok &= Check(request.action==CatalogAction::Profile&&request.revisionId==target,"profile from ranked row");
                    account::PublicProfileView pv;
                    pv.phase=P::Succeeded;pv.playerId="player-a";pv.targetId=target;pv.revision=1;
                    auto data=std::make_shared<online::PublicProfile>();
                    data->id=target;data->displayName="Beta";data->createdAt="2026-01-01T00:00:00Z";
                    data->performanceVersion=locus::core::kPerformanceVersion;data->rankedRevisions=1;
                    data->items.push_back({"attempt",entry.revisionId,"Song","Artist","Hard",12.5,99,10,100,0});
                    pv.profile=data;presenter.Sync(session,catalog,fetch,{}, {}, {}, {},view,pv);
                    auto* profileRows=onlineDoc->GetElementById("online-profile-rows");
                    ok &= Check(profileRows&&profileRows->GetNumChildren()==1,"public profile rendered");
                    presenter.Click(onlineDoc->GetElementById("online-profile-back"));
                    ok &= Check(presenter.TakeCommand().action==CatalogAction::None&&list->GetNumChildren()==1,"return to same board");
                }
                presenter.Click(onlineDoc->GetElementById("online-show-maps"));
                presenter.TakeCommand();presenter.Sync(session,catalog,fetch);
            }
            presenter.Click(download);
            const auto command=presenter.TakeCommand();
            ok &= Check(command.action==CatalogAction::Download&&command.revisionId==entry.revisionId&&
                command.pageRevision==7,"download bound to rendered UUID and generation");
            fetch.phase=P::Running;fetch.playerId="player-a";fetch.revisionId=entry.revisionId;++fetch.revision;
            presenter.Sync(session,catalog,fetch);
            ok &= Check(download->HasAttribute("disabled")&&next->HasAttribute("disabled")&&
                !cancel->HasAttribute("disabled"),"exclusive operation controls");
            presenter.Click(cancel);
            ok &= Check(presenter.TakeCommand().action==CatalogAction::CancelMap,"cancel command");
            fetch.phase=P::Succeeded;++fetch.revision;presenter.Sync(session,catalog,fetch);
            ok &= Check(!download->HasAttribute("disabled")&&cancel->HasAttribute("disabled"),"installed controls");
            using LP=account::LaunchPhase;
            ok &= Check(!play->HasAttribute("disabled")&&cancelLaunch->HasAttribute("disabled"),"play enabled");
            auto* ht=onlineDoc->GetElementById("online-rate-ht");
            auto* dt=onlineDoc->GetElementById("online-rate-dt");
            auto* less=onlineDoc->GetElementById("online-rate-less");
            auto* more=onlineDoc->GetElementById("online-rate-more");
            auto* ez=onlineDoc->GetElementById("online-mod-ez");
            auto* hr=onlineDoc->GetElementById("online-mod-hr");
            auto* mr=onlineDoc->GetElementById("online-mod-mr");
            auto* rd=onlineDoc->GetElementById("online-mod-rd");
            auto* hd=onlineDoc->GetElementById("online-mod-hd");
            auto* fl=onlineDoc->GetElementById("online-mod-fl");
            auto* sd=onlineDoc->GetElementById("online-mod-sd");
            auto* pf=onlineDoc->GetElementById("online-mod-pf");
            auto* reset=onlineDoc->GetElementById("online-mod-reset");
            ok &= Check(ht&&dt&&less&&more&&ez&&hr&&mr&&rd&&hd&&fl&&sd&&pf&&reset&&
                !onlineDoc->GetElementById("online-mod-at"),"shared modifier registry excludes assisted play");
            presenter.Click(ht);
            for(int i=0;i<110;++i)presenter.Click(less);
            ok &= Check(less&&less->HasAttribute("disabled"),"minimum online rate");
            presenter.Click(dt);
            for(int i=0;i<110;++i)presenter.Click(more);
            ok &= Check(more&&more->HasAttribute("disabled"),"maximum online rate");
            presenter.Click(reset);
            presenter.Click(dt);presenter.Click(less);
            presenter.Click(ez);presenter.Click(hr);
            presenter.Click(mr);presenter.Click(rd);
            presenter.Click(hd);presenter.Click(fl);
            presenter.Click(sd);presenter.Click(pf);
            ok &= Check(hr&&hr->IsClassSet("selected")&&ez&&!ez->IsClassSet("selected")&&
                rd&&rd->IsClassSet("selected")&&mr&&!mr->IsClassSet("selected")&&
                fl&&fl->IsClassSet("selected")&&hd&&!hd->IsClassSet("selected")&&
                pf&&pf->IsClassSet("selected")&&sd&&!sd->IsClassSet("selected"),"core conflict rules applied");
            presenter.Click(play);
            const auto launchCommand=presenter.TakeCommand();
            ok &= Check(launchCommand.action==CatalogAction::Play&&launchCommand.revisionId==entry.revisionId&&
                launchCommand.pageRevision==7&&launchCommand.ratePercent==124&&launchCommand.modFlags==(2u|32u|8u|256u),
                "play freezes exact selected configuration and catalog generation");
            account::LaunchView launch;
            launch.playerId="player-a";launch.revisionId=entry.revisionId;launch.revision=1;launch.phase=LP::Preparing;
            launch.ratePercent=launchCommand.ratePercent;launch.flags=launchCommand.modFlags;
            presenter.Sync(session,catalog,fetch,launch);
            ok &= Check(play->HasAttribute("disabled")&&download->HasAttribute("disabled")&&
                next->HasAttribute("disabled")&&!cancelLaunch->HasAttribute("disabled")&&
                hr->HasAttribute("disabled")&&dt->HasAttribute("disabled")&&reset->HasAttribute("disabled"),
                "launch exclusive including modifier controls");
            presenter.Click(reset);presenter.Click(ez);presenter.Click(more);
            launch.phase=LP::Retryable;++launch.revision;
            presenter.Sync(session,catalog,fetch,launch);
            presenter.Click(play);
            const auto retry=presenter.TakeCommand();
            ok &= Check(retry.action==CatalogAction::RetryLaunch&&retry.launchRevision==launch.revision&&
                retry.ratePercent==launchCommand.ratePercent&&retry.modFlags==launchCommand.modFlags,
                "retry exact generation and frozen settings");
            presenter.Click(cancelLaunch);
            ok &= Check(presenter.TakeCommand().action==CatalogAction::CancelLaunch,"cancel launch");
            launch.phase=LP::Idle;++launch.revision;presenter.Sync(session,catalog,fetch,launch);
            presenter.Click(play);
            const auto unchanged=presenter.TakeCommand();
            ok &= Check(unchanged.ratePercent==124&&unchanged.modFlags==launchCommand.modFlags,"busy clicks cannot modify draft");
            presenter.Click(reset);
            presenter.Click(play);
            const auto normal=presenter.TakeCommand();
            ok &= Check(normal.ratePercent==100&&normal.modFlags==0,"reset restores NM");
            presenter.Click(hr);presenter.Click(ht);
            // Re-entering the page after a game keeps the same owner's
            // draft, but not selection or stale command generations.
            presenter.Attach(onlineDoc);presenter.Sync(session,catalog,fetch);
            row=rows->GetChild(0);presenter.Click(row);presenter.Click(play);
            const auto persisted=presenter.TakeCommand();
            ok &= Check(persisted.ratePercent==75&&persisted.modFlags==2,"same owner retains mod draft");
            for(const auto dimensions:{Rml::Vector2i{1280,720},Rml::Vector2i{800,450},Rml::Vector2i{480,640}}) {
                context->SetDimensions(dimensions);
                context->SetDensityIndependentPixelRatio(1.0f);
                context->Update();
                auto* details=onlineDoc->GetElementById("online-details");
                auto* library=onlineDoc->GetElementById("online-library");
                ok &= Check(details&&library&&scroll->GetClientHeight()>0&&
                    details->GetAbsoluteLeft()+details->GetOffsetWidth()<=dimensions.x+1&&
                    library->GetAbsoluteLeft()+library->GetOffsetWidth()<=dimensions.x+1&&
                    library->GetAbsoluteTop()+library->GetOffsetHeight()<=dimensions.y+1,
                    "online panels and scrolling list fit viewport");
                ok &= Check(LabelCentered(download)&&LabelCentered(next)&&HasButtonLabels(onlineDoc),
                    "online centered labels");
            }
            account::ReplayQueueView queue;
            queue.playerId="player-a";queue.available=true;queue.revision=11;queue.pending=1;
            queue.entries=std::make_shared<const std::vector<account::ReplayQueueEntry>>(
                std::vector<account::ReplayQueueEntry>{{entry.revisionId,online::SubmissionStatus::Terminal,online::AttemptState::Expired}});
            presenter.Sync(session,catalog,fetch,{},"",queue);
            auto* showQueue=onlineDoc->GetElementById("online-show-queue");
            auto* queueRows=onlineDoc->GetElementById("online-queue-rows");
            auto* discard=onlineDoc->GetElementById("online-queue-discard");
            auto* confirm=onlineDoc->GetElementById("online-queue-confirm-discard");
            auto* retryReplay=onlineDoc->GetElementById("online-queue-retry");
            presenter.Click(showQueue);
            ok &= Check(queueRows&&queueRows->GetNumChildren()==1&&discard&&discard->HasAttribute("disabled"),
                "queue rows require explicit selection");
            if(queueRows&&queueRows->GetNumChildren()==1&&discard&&confirm&&retryReplay){
                presenter.Click(queueRows->GetChild(0));
                presenter.Click(retryReplay);
                const auto retryCommand=presenter.TakeCommand();
                ok &= Check(retryCommand.action==CatalogAction::QueueRetry&&retryCommand.queueRevision==11&&
                    retryCommand.revisionId==entry.revisionId,"queue retry bound to generation");
                presenter.Click(discard);
                ok &= Check(presenter.TakeCommand().action==CatalogAction::None&&!confirm->HasAttribute("disabled"),
                    "discard requires second action");
                ++queue.revision;presenter.Sync(session,catalog,fetch,{},"",queue);
                presenter.Click(confirm);
                ok &= Check(presenter.TakeCommand().action==CatalogAction::None,"changed generation invalidates confirmation");
                presenter.Click(discard);presenter.Click(confirm);
                const auto discardCommand=presenter.TakeCommand();
                ok &= Check(discardCommand.action==CatalogAction::QueueDiscard&&discardCommand.queueRevision==12&&
                    discardCommand.revisionId==entry.revisionId,"confirmed discard binds request");
            }
            account::HistoryView history;
            history.playerId="player-a";history.phase=account::MapFetchPhase::Succeeded;history.revision=15;
            auto scores=std::make_shared<online::HistoryPage>();
            online::HistoryEntry score;
            score.title="<button>private score</button>";score.difficulty="Hard";score.pp=25;
            score.accuracyPercent=100;score.maxCombo=3;score.verifiedAt="2026-11-29T10:00:00Z";
            scores->items.push_back(score);history.page=scores;
            presenter.Sync(session,catalog,fetch,{},"",queue,history);
            presenter.Click(onlineDoc->GetElementById("online-show-history"));
            auto* historyRows=onlineDoc->GetElementById("online-history-rows");
            ok &= Check(presenter.TakeCommand().action==CatalogAction::HistoryFirst&&
                historyRows&&historyRows->GetNumChildren()==1,"SCORES loads verified history");
            session.player.reset();session.phase=account::SessionPhase::SigningOut;++session.revision;
            presenter.Sync(session,catalog,fetch,{},"",queue,history);
            ok &= Check(historyRows&&historyRows->GetNumChildren()==0,"logout clears private score rows");
            ok &= Check(rows->GetNumChildren()==0&&download->HasAttribute("disabled")&&next->HasAttribute("disabled"),
                "logout clears stale online page");
            session.player=account::Player{"player-b","Beta"};session.phase=account::SessionPhase::SignedIn;++session.revision;
            catalog.playerId="player-b";++catalog.revision;
            presenter.Sync(session,catalog,fetch);
            presenter.Click(rows->GetChild(0));presenter.Click(play);
            const auto fresh=presenter.TakeCommand();
            ok &= Check(fresh.ratePercent==100&&fresh.modFlags==0,"another owner starts with NM");
        }
        presenter.Attach(nullptr);
        onlineDoc->Hide();
    }
    // The standalone global document uses the same component contract as
    // the editor confirmation, even when there is no menu document.
    // PROFILE is part of the required runtime document set too, even
    // though its data is supplied by the separate profile model.
    auto* profileDoc=context->LoadDocument(uiPath("profile.rml"));
    ok &= Check(profileDoc!=nullptr,"native PROFILE document parses");
    if (profileDoc) profileDoc->Hide();
    auto* globalDoc = context->LoadDocument(uiPath("confirmation.rml"));
    ok &= Check(globalDoc != nullptr,"global confirmation document parses");
    if (globalDoc) {
        if (skinDoc) skinDoc->Hide();
        globalDoc->Show();
        locus::app::RmlConfirmation global;
        global.Attach(globalDoc);
        const auto quit = locus::app::GlobalConfirmationView(true,false,true,false,false,"");
        const auto skinQuit = locus::app::GlobalConfirmationView(true,false,true,true,false,"");
        const auto leave = locus::app::GlobalConfirmationView(false,true,true,false,false,"");
        const auto textQuit = locus::app::GlobalConfirmationView(true,false,true,false,true,"");
        ok &= Check(quit.canSave && !skinQuit.canSave && !leave.canSave && !textQuit.canSave &&
            textQuit.notice=="Cancel quit and finish the text edit first." &&
            quit.approveLabel=="Y / QUIT" && leave.approveLabel=="Y / LEAVE" &&
            locus::app::ChooseConfirmation(quit,true,true,true)==locus::app::ConfirmationChoice::Cancel,
            "global prompts preserve save policy and cancel precedence");
        auto* save = globalDoc->GetElementById("confirmation-save");
        auto* cancel = globalDoc->GetElementById("confirmation-cancel");
        auto* approve = globalDoc->GetElementById("confirmation-approve");
        ok &= Check(global.Sync(quit) && !global.Sync(quit),
            "unchanged confirmation does not invalidate layout");
        // Real RmlUi pointer dispatch, not a duplicate virtual hitbox table.
        struct ConfirmClickListener final : Rml::EventListener {
            locus::app::RmlConfirmation& host;
            explicit ConfirmClickListener(locus::app::RmlConfirmation& h):host(h){}
            void ProcessEvent(Rml::Event& event) override { host.Click(event.GetTargetElement()); }
        } clickListener(global);
        globalDoc->AddEventListener("click",&clickListener);
        const auto clickAt=[&](int x,int y) {
            context->ProcessMouseMove(x,y,0);
            context->ProcessMouseButtonDown(0,0);
            context->ProcessMouseButtonUp(0,0);
        };
        const auto clickCenter=[&](Rml::Element* element) {
            if(element) clickAt(static_cast<int>(element->GetAbsoluteLeft()+element->GetOffsetWidth()*.5f),
                static_cast<int>(element->GetAbsoluteTop()+element->GetOffsetHeight()*.5f));
        };
        for (const auto& size : std::array<Rml::Vector2i,5>{{{800,450},{1920,810},{900,1200},{640,400},{1536,960}}}) {
            context->SetDimensions(size);
            context->SetDensityIndependentPixelRatio(locus::app::NativeUiDensity(size.x,size.y,size.x==900?2.0f:1.0f));
            context->Update();
            auto* panel = global.Panel();
            ok &= Check(panel && panel->GetAbsoluteLeft()>=0 && panel->GetAbsoluteTop()>=0 &&
                panel->GetAbsoluteLeft()+panel->GetOffsetWidth()<=size.x+1 &&
                panel->GetAbsoluteTop()+panel->GetOffsetHeight()<=size.y+1 &&
                save && cancel && approve && LabelCentered(save) && LabelCentered(cancel) && LabelCentered(approve),
                "global confirmation fits viewport with all three actions");
            clickCenter(save);
            ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Save,
                "physical pointer activates native save in measured viewport");
            clickCenter(approve);
            ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Approve,
                "physical pointer activates native approve in measured viewport");
            clickCenter(cancel);
            ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Cancel,
                "physical pointer activates native cancel in measured viewport");
            clickAt(1,1);
            ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::None,
                "outside pointer cannot confirm or save");
        }
        globalDoc->RemoveEventListener("click",&clickListener);
        global.FocusCancelIfOutside();
        ok &= Check(context->GetFocusElement()==cancel,"confirmation defaults to cancel");
        global.Click(skinDoc);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::None,
            "background cannot dispatch confirmation");
        global.Click(save);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Save,"quit Save is typed");
        global.Sync(skinQuit);
        context->Update();
        global.Click(save);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::None,
            "quit cannot save charts while unsaved skin would be lost");
        global.Sync(leave);
        context->Update();
        global.Click(approve);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Approve,
            "leave approval is typed");
        locus::app::ConfirmationView editorView;
        editorView.visible = true;
        editorView.canSave = true;
        editorView.heading = "UNSAVED CHART CHANGES";
        editorView.message = "Save changed charts before leaving?";
        editorView.approveLabel = "Y / DISCARD";
        ok &= Check(!global.SamePrompt(editorView),
            "new editor confirmation replaces a different global prompt");
        global.Sync(editorView);
        context->Update();
        global.FocusCancelIfOutside();
        ok &= Check(context->GetFocusElement()==cancel,"replaced prompt resets safe focus");
        global.Click(save);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Save,
            "editor save uses the same standalone host");
        editorView.canSave = false;
        editorView.approveLabel = "Y / CONFIRM";
        global.Sync(editorView);
        context->Update();
        global.Click(save);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::None &&
            save->GetDisplay()==Rml::Style::Display::None,
            "clean deletion hides and rejects Save");
        global.Click(approve);
        ok &= Check(global.TakeChoice()==locus::app::ConfirmationChoice::Approve,
            "clean deletion returns typed approval");
        auto importView=editorView;
        using namespace locus::app;
        using namespace locus::core;
        importView.taiko.emplace();
        importView.heading="Taiko conversion";
        importView.canSave=false;
        importView.styleLabel="Musical";
        importView.gridLabel="Automatic";
        importView.repeatLabel="Rotate and mirror";
        global.Sync(importView);
        context->Update();
        auto element=[&](const char* id) { return globalDoc->GetElementById(id); };
        auto* pulse=element("taiko-grid");
        auto* repeat=element("taiko-repeat");
        auto* expand=element("taiko-expand");
        auto* form=element("taiko-form");
        auto* weights=element("taiko-weights");
        ok &= Check(LabelCentered(pulse) && LabelCentered(repeat) &&
            weights->GetDisplay()==Rml::Style::Display::None &&
            save->GetDisplay()==Rml::Style::Display::None,
            "taiko opens on labelled basic controls with just import/cancel in the footer");
        global.TaikoShortcuts(false,true,false);
        auto gridEdit=global.TakeTaikoEdit();
        ok &= Check(gridEdit && gridEdit->kind==TaikoEditKind::Grid,"taiko grouping pulse");
        global.Click(repeat);
        global.TaikoShortcuts(true,false,false); // a DOM edit owns this frame
        auto repeatEdit=global.TakeTaikoEdit();
        ok &= Check(repeatEdit && repeatEdit->kind==TaikoEditKind::Repeat,"taiko repeated motifs");
        TaikoTuningView tuning;
        global.Click(expand);
        auto edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->kind==TaikoEditKind::Expand,"open weight controls");
        if (edit) tuning.Apply(*importView.taiko,*edit);
        importView.expanded=tuning.expanded;
        global.Sync(importView);
        for (const auto size:std::array<Rml::Vector2i,3>{{{640,400},{900,1200},{1920,1080}}}) {
            context->SetDimensions(size);
            context->SetDensityIndependentPixelRatio(NativeUiDensity(size.x,size.y,1));
            context->Update();
            ok &= Check(form->GetClientHeight()>0 && (size.y>size.x || form->GetScrollHeight()>form->GetClientHeight()) &&
                approve->GetAbsoluteTop()>=form->GetAbsoluteTop()+form->GetClientHeight()-1 &&
                cancel->GetAbsoluteTop()+cancel->GetOffsetHeight()<=size.y &&
                global.Panel()->GetAbsoluteTop()>=0,
                "expanded tuning scrolls with visible footer at every supported density");
        }
        struct RangeListener final : Rml::EventListener {
            RmlConfirmation& host;
            explicit RangeListener(RmlConfirmation& h):host(h) {}
            void ProcessEvent(Rml::Event& e) override {
                host.Change(e.GetTargetElement(),e.GetParameter<Rml::String>("value",""));
            }
        } listener(global);
        globalDoc->AddEventListener("change",&listener);
        auto* slider=element("slider-0");
        ok &= Check(slider->GetAttribute<int>("max",0)==200 &&
            element("slider-21")->GetAttribute<int>("max",0)==560 &&
            ParseTaikoValue("10")==10. && !ParseTaikoValue("10.001") &&
            ParseTaikoValue("200",true)==2. && !ParseTaikoValue("1001",true) &&
            !ParseTaikoValue("1.5",true),
            "sliders cover twice their defaults; manual input is independently limited to ten");
        slider->Focus();
        context->ProcessKeyDown(Rml::Input::KI_RIGHT,0);
        context->ProcessKeyUp(Rml::Input::KI_RIGHT,0);
        edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->kind==TaikoEditKind::Weight && edit->index==0 &&
            edit->value==1.01,"focused range emits a centi-unit adjustment");
        if (edit) tuning.Apply(*importView.taiko,*edit);
        global.Sync(importView);
        ok &= Check(slider==element("slider-0") && context->GetFocusElement()==slider &&
            importView.taiko->weights.Value(TaikoWeight::Stream)==1.01,"editing keeps focus and slider identity");
        slider->ScrollIntoView({Rml::ScrollAlignment::Nearest});
        context->Update();
        context->ProcessMouseMove(static_cast<int>(slider->GetAbsoluteLeft()+.8f*slider->GetOffsetWidth()),
            static_cast<int>(slider->GetAbsoluteTop()+.5f*slider->GetOffsetHeight()),0);
        context->ProcessMouseButtonDown(0,0);
        context->ProcessMouseButtonUp(0,0);
        edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->index==0 && edit->value>1.01,"pointer on the range track changes its weight");
        if (edit) tuning.Apply(*importView.taiko,*edit);
        global.Sync(importView);
        auto* number=element("number-0");
        number->Focus();
        global.TaikoShortcuts(true,true,true);
        ok &= Check(!global.TakeTaikoEdit(),"numeric field owns keyboard accelerators");
        global.Change(number,"2.673");
        edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->value==2.673,"manual coefficient retains fractional precision");
        if (edit) tuning.Apply(*importView.taiko,*edit);
        global.Sync(importView);
        ok &= Check(importView.taiko->weights.Value(TaikoWeight::Stream)==2.673,
            "manual coefficient is not rounded to slider ticks");
        global.Change(number,"10.001");
        ok &= Check(!global.TakeTaikoEdit(),"manual input above ten is rejected");
        global.Click(approve);
        ok &= Check(global.TakeChoice()==ConfirmationChoice::None,"out-of-range input blocks approval");
        global.Change(number,"10");
        edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->value==10.,"manual maximum is accepted");
        if(edit) tuning.Apply(*importView.taiko,*edit);
        global.Sync(importView);
        ok &= Check(slider->GetAttribute<int>("value",-1)==200 &&
            importView.taiko->weights.Value(TaikoWeight::Stream)==10.,
            "manual weight beyond slider range retains its exact value");
        global.Change(slider,"201");
        ok &= Check(!global.TakeTaikoEdit(),"slider rejects ticks outside its own range");
        global.Change(slider,"200");
        edit=global.TakeTaikoEdit();
        ok &= Check(edit && edit->value==2.,"slider maximum is twice its default");
        global.Change(number,"nan");
        ok &= Check(!global.TakeTaikoEdit(),"nonfinite input rejected");
        global.Click(approve);
        ok &= Check(global.TakeChoice()==ConfirmationChoice::None &&
            context->GetFocusElement()==number,"invalid coefficient blocks approval");
        importView.taiko->style=TaikoStyle::Flow;
        importView.taiko->variation=TaikoVariation::Literal;
        importView.taiko->grid=TaikoGrid::HalfSpeed;
        global.Sync(importView);
        context->Update();
        ok &= Check(element("weight-6")->GetDisplay()==Rml::Style::Display::None,"flow hides the two-voice control");
        importView.taiko->style=TaikoStyle::Classic;
        importView.repeatLabel.clear();
        importView.expanded=false;
        global.Sync(importView);
        context->Update();
        global.Click(repeat);
        ok &= Check(!global.TakeTaikoEdit() &&
            expand->GetDisplay()==Rml::Style::Display::None,"classic hides unsupported controls");
        global.Click(element("taiko-reset"));
        edit=global.TakeTaikoEdit();
        if (edit) tuning.Apply(*importView.taiko,*edit);
        ok &= Check(edit && edit->kind==TaikoEditKind::Reset && *importView.taiko==TaikoOptions{},
            "Reset from Classic restores all controls including hidden weights");
        globalDoc->RemoveEventListener("change",&listener);
        global.Sync({});
        global.Sync(quit);
        context->Update();
        ok &= Check(form->GetDisplay()==Rml::Style::Display::None && LabelCentered(save),
            "following global prompts contain only their own controls");
        global.FocusCancelIfOutside();
        ok &= Check(locus::app::RmlFocusWithin(global.Panel(),context->GetFocusElement()),
            "closing focus regression starts with a focused modal control");
        global.Sync({});
        context->Update();
        ok &= Check(!global.Visible() && !locus::app::RmlFocusWithin(global.Panel(),context->GetFocusElement()),
            "closing confirmation releases modal focus");
    }
    Rml::RemoveContext("headless-layout");
    Rml::Shutdown();
    return ok ? 0 : 1;
}

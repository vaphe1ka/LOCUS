#include "app/native_editor_ui.h"
#include "app/app_input.h"
#include "app/chart_editor_ui.h"
#include "app/rml_native_files.h"
#include "rml_test_support.h"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Elements/ElementFormControlTextArea.h>
#include <RmlUi/Core/EventListener.h>
#include <iostream>

namespace {
using namespace locus::app;
bool Check(bool ok,const char* name) {
    if(!ok) std::cerr<<"NATIVE_EDITOR_FAIL "<<name<<'\n';
    return ok;
}
class Events final : public Rml::EventListener {
public:
    explicit Events(NativeEditorUi& ui):ui_(ui){}
    void ProcessEvent(Rml::Event& event) override { ui_.ProcessEvent(event); }
private:
    NativeEditorUi& ui_;
};
}

bool TestNativeEditorVirtualLists() {
    using namespace locus::app;
    RmlNativeFiles files;
    locus::tests::NullRenderer renderer;
    Rml::SetFileInterface(&files);
    Rml::SetRenderInterface(&renderer);
    if(!Check(Rml::Initialise(),"initialize RmlUi")) return false;
    bool ok=Check(locus::tests::TestFontAvailable(),"load font");
    auto* context=Rml::CreateContext("editor-virtual-test",{1536,960});
    auto* document=context?context->LoadDocument("assets/ui/rml/editor.rml"):nullptr;
    ok &= Check(document!=nullptr,"load production editor");
    if(document) {
        constexpr int count=8193;
        EditorSetView view;
        view.managed=true;
        view.hasAudio=true;
        view.newDifficultyDraft=true;
        view.id="fixture-set";
        view.difficulties.reserve(count);
        view.difficultyIds.reserve(count);
        view.comparisonOptions.reserve(count);
        for(int i=0;i<count;++i) {
            const auto id=std::to_string(i);
            view.difficulties.push_back("Difficulty "+id);
            view.difficultyIds.push_back(id);
            view.comparisonOptions.push_back(
                {std::filesystem::u8path("fixture/chart-"+id+".json"),
                 view.difficulties.back(),true});
        }
        EditorUiState ui;
        ui.tab=EditorTab::Set;
        FrameInput input;
        NativeEditorUi presenter;
        Events events(presenter);
        document->AddEventListener("click",&events);
        document->AddEventListener("focus",&events,true);
        document->AddEventListener("blur",&events,true);
        context->SetDensityIndependentPixelRatio(1.6f);
        document->Show();
        context->Update();
        presenter.Attach(document);
        presenter.BeginFrame(ui,input);
        const auto sync=[&] {
            presenter.Sync(ui,"Draft",false,1,false,0,nullptr,nullptr,&view);
            context->Update();
            presenter.Sync(ui,"Draft",false,1,false,0,nullptr,nullptr,&view);
            context->Update();
        };
        sync();
        auto* tags=dynamic_cast<Rml::ElementFormControlTextArea*>(document->GetElementById("editor-set-tags"));
        auto* title=dynamic_cast<Rml::ElementFormControlInput*>(document->GetElementById("editor-set-title"));
        auto* artist=dynamic_cast<Rml::ElementFormControlInput*>(document->GetElementById("editor-set-artist"));
        ok &= Check(std::filesystem::exists("assets/fonts/OFL-Noto-CJK.txt")&&
            std::filesystem::exists("assets/fonts/OFL-Noto-Sans.txt")&&
            std::filesystem::exists("assets/fonts/NotoSansCJK-Regular.otf")&&
            std::filesystem::exists("assets/fonts/NotoSansArabic-Regular.ttf")&&
            std::filesystem::exists("assets/fonts/NotoSansDevanagari-Regular.ttf"),
            "multiscript fonts and licenses packaged");
        ok &= Check(tags&&title&&artist&&tags->GetOffsetHeight()>title->GetOffsetHeight()*2,
            "tags have multiline editing space");
        if(tags&&title&&artist){
            const std::string japanese=u8"日本語 音楽";
            tags->Focus();context->ProcessTextInput(japanese);
            context->ProcessTextInput(Rml::String("\n"));context->ProcessTextInput(u8"リズム");
            sync();
            const std::string multiline=japanese+u8"\nリズム";
            ok &= Check(tags->GetValue()==multiline && presenter.HasPendingDocumentEdit(),
                "Japanese multiline tag edit survives live sync and reaches quit guard");
            tags->Blur();
            ok &= Check(input.editor.metadataField==EditorSetField::Tags&&input.editor.metadataValue==multiline,
                "Japanese tags committed");
            input.editor.metadataField.reset();
            view.tags={u8"日本語",u8"音楽"};
            sync();
            tags->Focus();tags->SetValue(u8"仮");
            presenter.CancelFocusedField();
            ok &= Check(tags->GetValue()==japanese&&!input.editor.metadataField&&
                !presenter.HasPendingDocumentEdit(),"cancel multiline edit");
            title->Focus();context->ProcessTextInput(u8"夜の曲");title->Blur();
            ok &= Check(input.editor.metadataField==EditorSetField::Title&&input.editor.metadataValue==u8"夜の曲","Japanese title");
            input.editor.metadataField.reset();
            artist->Focus();context->ProcessTextInput(u8"作曲者");artist->Blur();
            ok &= Check(input.editor.metadataField==EditorSetField::Artist&&input.editor.metadataValue==u8"作曲者","Japanese artist");
            input.editor.metadataField.reset();
            const std::string mixed=u8"Español Ελληνικά Українська 中文 한국어 العربية עברית हिन्दी ไทย 𐐷 🎵";
            for(auto* field:{title,artist}){
                field->SetValue("");field->Focus();
                context->ProcessTextInput(mixed);sync();
                ok &= Check(field->GetValue()==mixed,"mixed Unicode survives editing and sync");
                field->Blur();
                ok &= Check(input.editor.metadataValue==mixed,"mixed Unicode reaches metadata command");
                input.editor.metadataField.reset();
            }
            tags->SetValue("");tags->Focus();
            context->ProcessTextInput(mixed);sync();tags->Blur();
            ok &= Check(input.editor.metadataField==EditorSetField::Tags&&
                input.editor.metadataValue==mixed,"mixed Unicode tags");
            input.editor.metadataField.reset();
        }
        auto* difficulty=dynamic_cast<Rml::ElementFormControlInput*>(
            document->GetElementById("editor-difficulty-title"));
        ok &= Check(difficulty && difficulty->Focus(),"draft difficulty name is a native text field");
        if(difficulty) {
            difficulty->Select();
            context->ProcessTextInput(u8"Новый чарт 🎵");
            context->ProcessKeyDown(Rml::Input::KI_BACK,0);
            context->ProcessKeyUp(Rml::Input::KI_BACK,0);
            context->ProcessTextInput(u8"ёж");
            sync();
            ok &= Check(difficulty->GetValue()==u8"Новый чарт ёж" &&
                presenter.HasPendingDocumentEdit(),"native difficulty name preserves Unicode editing");
            difficulty->Blur();
            ok &= Check(input.editor.difficultyTitle==u8"Новый чарт ёж",
                "native difficulty name emits one semantic commit");
            input.editor.difficultyTitle.reset();
        }
        // A tempo value update changes neither row identity nor active edit.
        view.tempoMap={{-125,123.5},{750,240.0}};
        sync();
        auto* bpm=dynamic_cast<Rml::ElementFormControlInput*>(
            document->GetElementById("editor-tempo-bpm-1"));
        auto* offset=dynamic_cast<Rml::ElementFormControlInput*>(
            document->GetElementById("editor-tempo-ms-0"));
        ok &= Check(bpm && offset && bpm->GetValue()=="240" &&
                    offset->GetValue()=="-125","tempo presenter formats authoritative values");
        if(bpm) {
            bpm->Focus();
            bpm->SetValue("not a number");
            sync();
            ok &= Check(bpm->GetValue()=="not a number" &&
                presenter.HasPendingDocumentEdit(),"unchanged tempo sync preserves active text");
            bpm->Blur();
            ok &= Check(input.editor.tempoValue=="not a number" && input.editor.tempoRow==1 &&
                input.editor.tempoBpm,"tempo commit carries typed row and value");
            input.editor.tempoValue.reset();
            sync();
            ok &= Check(bpm->GetValue()=="240","rejected tempo edit restores cached model value after blur");
            view.tempoMap[1].bpm=255.125;
            sync();
            ok &= Check(document->GetElementById("editor-tempo-bpm-1")==bpm &&
                bpm->GetValue()=="255.125","tempo update keeps existing DOM row");
        }
        auto* status=document->GetElementById("editor-status");
        presenter.SyncStatus(ui,u8"SET: 日本語");
        ok &= Check(status && status->GetInnerRML()==u8"SET: 日本語" &&
                    !status->IsClassSet("error"),"native status preserves Unicode feedback text");
        ui.feedback="SAVE FAILED";
        ui.feedbackError=true;
        presenter.SyncStatus(ui,"Transport ready");
        ok &= Check(status && status->GetInnerRML()=="SAVE FAILED" &&
                    status->IsClassSet("error"),"editor feedback overrides status with error styling");
        ui.feedback.clear();
        ui.feedbackError=false;
        presenter.SyncStatus(ui,"Transport ready");
        ok &= Check(status && status->GetInnerRML()=="Transport ready" &&
                    !status->IsClassSet("error"),"normal status clears error style");
        auto* publish=document->GetElementById("editor-publish");
        auto* publishLabel=document->GetElementById("editor-publish-label");
        ok &= Check(publish&&publish->HasAttribute("disabled"),"offline publication disabled");
        view.publicationEnabled=true;
        view.publicationStatus="Test <&> / VERIFYING";
        view.publicationButton="RETRY";
        sync();
        ok &= Check(publish&&!publish->HasAttribute("disabled")&&publishLabel&&
            publishLabel->GetInnerRML()=="RETRY","publication retry presentation");
        if(publish)publish->Click();
        ok &= Check(input.editor.setRequest==EditorSetAction::Publish,"publish emits semantic set action");
        input.editor.setRequest.reset();
        view.managed=false;sync();
        ok &= Check(publish&&publish->HasAttribute("disabled"),"unmanaged set cannot publish");
        view.managed=true;sync();
        auto* scroll=document->GetElementById("editor-set-list");
        auto* list=document->GetElementById("editor-set-rows");
        ok &= Check(scroll && list && list->GetNumChildren()<60 &&
            document->GetElementById("editor-draft-row") &&
            document->GetElementById("editor-difficulty-0"),
            "SET first viewport retains draft and bounded nodes");
        const auto lastId="editor-difficulty-"+std::to_string(count-1);
        if(scroll && list) {
            scroll->SetScrollTop(scroll->GetScrollHeight());
            sync();
            auto* last=document->GetElementById(lastId);
            ok &= Check(last && list->GetNumChildren()<60 &&
                !document->GetElementById("editor-draft-row"),
                "SET last difficulty reachable without all DOM rows");
            if(last) {
                last->Click();
                ok &= Check(input.editor.selectedDifficultyId==view.difficultyIds.back(),
                    "SET recycled row emits stable difficulty ID");
                view.selected=count-1;
                view.difficulties.back()="Renamed <&>";
                sync();
                auto* updated=document->GetElementById(lastId);
                ok &= Check(updated==last && updated->IsClassSet("selected"),
                    "visible rename and selection preserve row identity");
            }
        }
        auto* time=dynamic_cast<Rml::ElementFormControlInput*>(
            document->GetElementById("editor-preview-time"));
        if (time) {
            ok &= Check(time->Focus(),"song time accepts focus");
            time->Click(); // Mouse-up selects after the native focus default action.
            int first=-1,last=-1;
            Rml::String selection;
            time->GetSelection(&first,&last,&selection);
            ok &= Check(selection=="0","song time selects entire initial value");
            time->SetValue("");
            sync();
            ok &= Check(time->GetValue().empty(),"live sync preserves empty time edit");
            time->SetValue("7125");
            time->Blur();
            ok &= Check(input.editor.seekSongTimeMs==7125,"blur commits exact milliseconds");
            input.editor.seekSongTimeMs.reset();
            time->Focus();
            time->SetValue("12345");
            presenter.CancelFocusedField();
            ok &= Check(!input.editor.seekSongTimeMs && time->GetValue()=="0",
                        "cancel restores current time without seeking");
        } else ok &= Check(false,"song time is editable input");
        ui.tab=EditorTab::Route;
        sync();
        auto* play=document->GetElementById("editor-preview-play");
        auto* triangle=document->GetElementById("editor-play-symbol");
        auto* pause=document->GetElementById("editor-pause-symbol");
        auto* metronome=document->GetElementById("editor-metronome");
        ok &= Check(play && triangle && pause && !play->IsClassSet("preview-running") &&
                    triangle->GetDisplay()!=Rml::Style::Display::None &&
                    pause->GetDisplay()==Rml::Style::Display::None &&
                    metronome && metronome->GetChild(0) &&
                    metronome->GetChild(0)->GetInnerRML()==u8"\u2669",
                    "transport uses geometric play symbol and metronome text");
        presenter.Sync(ui,"Draft",false,1,true,0,nullptr,nullptr,&view);
        context->Update();
        ok &= Check(play && triangle && pause && play->IsClassSet("preview-running") &&
                    triangle->GetDisplay()==Rml::Style::Display::None &&
                    pause->GetDisplay()!=Rml::Style::Display::None &&
                    document->GetElementById("editor-pause-left") &&
                    document->GetElementById("editor-pause-right"),
                    "running transport shows geometric pause bars");
        sync();
        auto* wave=document->GetElementById("editor-waveform");
        auto* waveLabel=document->GetElementById("editor-waveform-label");
        ok &= Check(wave && waveLabel && wave->IsClassSet("selected") &&
                    wave->GetOffsetWidth()>0 && waveLabel->GetInnerRML()=="WAVE ON",
                    "waveform toggle visible and enabled by default");
        auto* controls=document->GetElementById("editor-ruler-controls");
        auto* zoom=document->GetElementById("editor-zoom-label");
        auto* ruler=document->GetElementById("editor-note-ruler");
        ok &= Check(wave && controls && zoom && ruler &&
                    wave->GetParentNode()==controls &&
                    wave->GetAbsoluteTop()>=zoom->GetAbsoluteTop()+zoom->GetOffsetHeight()-1 &&
                    ruler->GetAbsoluteLeft()+ruler->GetOffsetWidth()<=controls->GetAbsoluteLeft()+1,
                    "waveform toggle shares Snap/Zoom column below Zoom");
        if (wave) wave->Click();
        ok &= Check(input.editor.waveformToggle,"waveform button emits semantic toggle");
        input.editor.waveformToggle=false;
        ui.waveformVisible=false;
        sync();
        ok &= Check(wave && waveLabel && !wave->IsClassSet("selected") &&
                    waveLabel->GetInnerRML()=="WAVE OFF","waveform toggle reflects hidden state");
        ui.comparisonPickerOpen=true;
        view.current=0;
        sync();
        scroll=document->GetElementById("editor-compare-list");
        list=document->GetElementById("editor-compare-rows");
        ok &= Check(scroll && list && list->GetNumChildren()<60 &&
            document->GetElementById("editor-compare-row-0") &&
            document->GetElementById("editor-compare-row-0")->HasAttribute("disabled"),
            "COMPARE active chart disabled and viewport bounded");
        if(scroll && list) {
            scroll->SetScrollTop(scroll->GetScrollHeight());
            sync();
            const auto id="editor-compare-row-"+std::to_string(count-1);
            auto* last=document->GetElementById(id);
            ok &= Check(last && list->GetNumChildren()<60,
                "COMPARE last difficulty reachable");
            if(last) {
                last->Click();
                ok &= Check(input.editor.compareAction==ComparePickerAction::Select &&
                    input.editor.compareFile==view.comparisonOptions.back().file,
                    "COMPARE recycled row emits stable path");
                ui.comparisonFiles={view.comparisonOptions[1].file,
                                    view.comparisonOptions[2].file};
                sync();
                last=document->GetElementById(id);
                ok &= Check(last && last->HasAttribute("disabled"),
                    "COMPARE retains three-pane limit after recycling");
                ui.comparisonFiles.clear();
            }
            // A different set must not inherit the previous huge scroll.
            view.id="other-set";
            view.comparisonOptions.resize(3);
            view.difficulties.resize(3);
            view.difficultyIds.resize(3);
            sync();
            ok &= Check(document->GetElementById("editor-compare-row-0") &&
                scroll->GetScrollTop()<1.0f && list->GetNumChildren()<10,
                "new set resets viewport and removes old rows");
        }
        presenter.EndFrame();
        presenter.Attach(nullptr);
        document->RemoveEventListener("click",&events);
        document->RemoveEventListener("focus",&events,true);
        document->RemoveEventListener("blur",&events,true);
        document->Hide();
    }
    if(context) Rml::RemoveContext("editor-virtual-test");
    Rml::Shutdown();
    return ok;
}

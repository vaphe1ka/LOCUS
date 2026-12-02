#include "app/native_play_ui.h"
#include "app/rml_native_files.h"
#include "app/rml_modal_focus.h"
#include "app/ui_scale.h"
#include "rml_test_support.h"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Event.h>
#include <RmlUi/Core/EventListener.h>
#include <RmlUi/Core/Input.h>
#include <iostream>
#include <chrono>
#include <thread>
#include <iomanip>
#include <sstream>

namespace {
using namespace locus::app;

bool Check(bool ok, const char* label) {
    if (!ok) std::cerr << "NATIVE_PLAY_FAIL: " << label << '\n';
    return ok;
}

class PlayEvents final : public Rml::EventListener {
public:
    explicit PlayEvents(NativePlayUi& presenter) : presenter_(presenter) {}
    void ProcessEvent(Rml::Event& event) override { presenter_.ProcessEvent(event); }
private:
    NativePlayUi& presenter_;
};

Rml::Element* ChartRow(Rml::Element* tree, int song, int chart) {
    if (!tree) return nullptr;
    for (int i = 0; i < tree->GetNumChildren(); ++i) {
        auto* row = tree->GetChild(i);
        if (row && row->GetAttribute<int>("data-song",-1)==song &&
                   row->GetAttribute<int>("data-chart",-1)==chart)
            return row;
    }
    return nullptr;
}
} // namespace

// Exercise the actual presenter + RML event tree against the installed
// library fixture, not a separate mock browser or a GPU/window.
bool TestNativePlayPresenter(const locus::app::SongLibrary& library) {
    using namespace locus::app;
    RmlNativeFiles files;
    locus::tests::NullRenderer renderer;
    Rml::SetFileInterface(&files);
    Rml::SetRenderInterface(&renderer);
    if (!Check(Rml::Initialise(),"RmlUi initialises")) return false;
    bool ok = Check(locus::tests::TestFontAvailable(),"installed font loads");
    auto* context = Rml::CreateContext("play-presenter-test",{1536,960});
    auto* document = context ? context->LoadDocument("assets/ui/rml/play.rml") : nullptr;
    ok &= Check(document != nullptr,"production PLAY document loads");
    if (document) {
        context->SetDensityIndependentPixelRatio(1.6f);
        NativePlayUi presenter;
        PlayEvents listener(presenter);
        document->AddEventListener("click",&listener);
        document->AddEventListener("change",&listener);
        presenter.Attach(document);
        document->Show();
        context->Update();
        auto* footer=document->GetElementById("library-footer");
        ok &= Check(footer && footer->GetNumChildren()==5 &&
            footer->GetChild(0)->GetAttribute<Rml::String>("data-action","")=="edit" &&
            footer->GetChild(1)->GetAttribute<Rml::String>("data-action","")=="play-installed-online" &&
            footer->GetChild(2)->GetAttribute<Rml::String>("data-action","")=="mods-open" &&
            footer->GetChild(3)->GetAttribute<Rml::String>("data-action","")=="rescan" &&
            footer->GetChild(4)->GetAttribute<Rml::String>("data-action","")=="browse-online",
            "PLAY exposes local and explicit online actions, not Import");
        SongSelectUi selection;
        selection.SelectSong(1,library);
        selection.SelectChart(1,library);
        presenter.BeginFrame(library,selection,1.6f);
        presenter.Sync();
        context->Update();
        auto* tree = document->GetElementById("tree");
        auto* easy = ChartRow(tree,1,0);
        auto* hard = ChartRow(tree,1,1);
        ok &= Check(easy && hard && hard->IsClassSet("active"),
                    "installed selected chart has an active real DOM row");
        auto grades=std::make_shared<BestChartRanks>();
        RunResult gradeRun;
        gradeRun.id=std::string(32,'a');
        gradeRun.playerId=std::string(32,'b');
        gradeRun.songSetId=library.Songs()[0].id;
        gradeRun.difficultyId=library.Songs()[0].charts[0].metadata.difficultyId;
        gradeRun.gameplayRevision=library.Songs()[0].charts[0].gameplayRevision;
        gradeRun.songTitle="Song"; gradeRun.chartTitle="Easy";
        gradeRun.completedAtMs=1000;
        gradeRun.grades={8,0,0,2}; gradeRun.notesJudged=10;
        gradeRun.accuracyPercent=80.0;
        grades->Record(gradeRun);
        selection.bestRanks=grades;
        presenter.Sync(); context->Update();
        ok &= Check(easy && hard && easy==ChartRow(tree,1,0) &&
                    easy->GetNumChildren()==4 && easy->GetChild(2)->GetInnerRML()=="B" &&
                    easy->GetChild(2)->IsClassSet("rank-B") &&
                    easy->GetChild(2)->GetAbsoluteLeft()<easy->GetChild(3)->GetAbsoluteLeft() &&
                    hard->GetChild(2)->GetInnerRML().empty(),
                    "best local grade appears left of stars without replacing chart rows");
        if (easy) easy->Click();
        const auto* originalEasy = easy;
        const auto* originalHard = hard;
        presenter.Sync();
        context->Update();
        easy = ChartRow(tree,1,0);
        hard = ChartRow(tree,1,1);
        ok &= Check(selection.selectedSong==1 && selection.selectedChart==0 &&
                    easy && easy->IsClassSet("active") && hard &&
                    !hard->IsClassSet("active") && easy==originalEasy &&
                    hard==originalHard,
                    "difficulty click changes active class without replacing DOM nodes");
        auto* start = easy;
        if (start) start->Click();
        const auto play = presenter.EndFrame();
        ok &= Check(start && play.playSelected && !play.editSelected,
                    "second click on selected chart emits Play command");

        presenter.BeginFrame(library,selection,1.6f);
        selection.modsOpen=true;
        auto* nc=document->GetElementById("mod-nightcore");
        auto* dc=document->GetElementById("mod-daycore");
        auto* ht=document->GetElementById("mod-ht");
        auto* dt=document->GetElementById("mod-dt");
        auto* htRate=document->GetElementById("ht-rate");
        auto* dtRate=document->GetElementById("dt-rate");
        auto* content=document->GetElementById("mods-content");
        presenter.Sync();
        const auto fitsRow = [&](Rml::Element* rate, Rml::Element* slider,
                                 Rml::Element* pitch) {
            return rate && slider && pitch && content &&
                rate->GetParentNode()==pitch->GetParentNode() &&
                slider->GetParentNode()==pitch->GetParentNode() &&
                slider->GetOffsetWidth()>0 &&
                slider->GetAbsoluteLeft()>=rate->GetAbsoluteLeft()+rate->GetOffsetWidth()-1 &&
                pitch->GetAbsoluteLeft()>=slider->GetAbsoluteLeft()+slider->GetOffsetWidth()-1 &&
                pitch->GetAbsoluteLeft()+pitch->GetOffsetWidth()<=
                    content->GetAbsoluteLeft()+content->GetOffsetWidth()+1;
        };
        for (const auto dimensions : {Rml::Vector2i{1536,960},Rml::Vector2i{800,450},
                                      Rml::Vector2i{900,1200}}) {
            context->SetDimensions(dimensions);
            context->SetDensityIndependentPixelRatio(
                locus::app::NativeUiDensity(dimensions.x,dimensions.y,1.0f));
            context->Update();
            ok &= Check(fitsRow(ht,htRate,dc) && fitsRow(dt,dtRate,nc),
                        "DC/NC fit to the right of their respective speed sliders");
        }
        context->SetDimensions({1536,960});
        context->SetDensityIndependentPixelRatio(1.6f);
        context->Update();
        auto* close=document->GetElementById("mods-close");
        auto* modal=document->GetElementById("mods-overlay");
        FocusRmlModalControlIfOutside(modal,close);
        ok &= Check(close && context->GetFocusElement()==close,
                    "opened modifier overlay has a stable initial focus target");
        const auto click = [&](Rml::Element* element) {
            if (!element) return;
            context->ProcessMouseMove(
                static_cast<int>(element->GetAbsoluteLeft()+element->GetOffsetWidth()/2),
                static_cast<int>(element->GetAbsoluteTop()+element->GetOffsetHeight()/2),0);
            context->ProcessMouseButtonDown(0,0);
            context->ProcessMouseButtonUp(0,0);
        };
        click(nc);
        presenter.Sync();
        context->Update();
        auto* modRating=document->GetElementById("mods-rating");
        auto* summaryRating=document->GetElementById("rating");
        ok &= Check(!selection.ratings.pending && !selection.ratings.modified,
                    "modal changes defer the catalog batch until close");
        click(close);
        presenter.Sync(); context->Update();
        const auto expectedRating=selection.SelectedDifficulty(library);
        std::ostringstream expectedStars;
        if (expectedRating) expectedStars<<"★ "<<std::fixed<<std::setprecision(1)<<expectedRating->overall;
        const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(3);
        while ((selection.ratings.pending || (modRating && modRating->GetInnerRML()!=expectedStars.str())) &&
               std::chrono::steady_clock::now()<deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            presenter.Sync();
            context->Update();
        }
        auto* moddedRow=ChartRow(tree,1,0);
        const auto* otherRating=selection.ratings.Find(library,1,1);
        auto* otherRow=ChartRow(tree,1,1);
        std::ostringstream otherStars;
        if (otherRating) otherStars<<"★ "<<std::fixed<<std::setprecision(1)<<otherRating->overall;
        ok &= Check(otherRating && otherRow && otherRow->GetChild(3)->GetInnerRML()==otherStars.str(),
                    "nonselected row shows modified catalog difficulty");
        ok &= Check(expectedRating && modRating && summaryRating && moddedRow &&
                    moddedRow->GetChild(3)->GetInnerRML()==expectedStars.str() &&
                    summaryRating->GetInnerRML()==expectedStars.str() &&
                    modRating->GetInnerRML()==expectedStars.str(),
                    "selected row, summary and mods use the exact worker-calculated rating");
        ok &= Check(nc && selection.mods.RatePercent()==125 &&
            selection.mods.PitchFollowsRate(125) && selection.mods.flags==0,
            "NC activates DT with local pitch variant only");
        if (auto* open=document->GetElementById("mods-button")) click(open);
        presenter.Sync(); context->Update();
        click(dc);
        ok &= Check(dc && selection.mods.RatePercent()==75 &&
            selection.mods.PitchFollowsRate(75) && selection.mods.flags==0,
            "DC activates HT with local pitch variant only");
        auto* overlay=document->GetElementById("mods-overlay");
        ok &= Check(dc && dc->Focus() &&
            RmlFocusWithin(overlay,context->GetFocusElement()),
            "modifier button owns focus while overlay is open");
        FrameInput modalEnter;
        modalEnter.startPressed=true;
        modalEnter.openEditorPressed=true;
        presenter.ProcessKeyboard(modalEnter);
        ok &= Check(selection.mods.RatePercent()==75 &&
                    !selection.mods.PitchFollowsRate(75) &&
                    !modalEnter.startPressed && !modalEnter.openEditorPressed,
                    "Enter toggles focused pitch button and consumes library shortcuts");
        ok &= Check(MoveRmlModalFocus(overlay,dc,false) &&
                    RmlFocusWithin(overlay,context->GetFocusElement()),
                    "modifier tab navigation remains inside overlay");
        selection.mods={};
        selection.modsOpen=false;
        presenter.Sync();
        context->Update();
        ok &= Check(!RmlFocusWithin(overlay,context->GetFocusElement()),
                    "external overlay close retires hidden modifier focus");
        presenter.EndFrame();

        // Real pointer hit-testing of a saved result after layout, not
        // just a synthetic Click on a node with no usable geometry.
        RunResult saved;
        saved.id="attempt-1";
        const auto historyKey=selection.VisibleRunKey(library);
        saved.songSetId=historyKey.songSetId;
        saved.difficultyId=historyKey.difficultyId;
        saved.grades={4,0,0,1};
        saved.notesJudged=5;
        saved.accuracyPercent=80.0;
        saved.completedAtMs=1700000000000LL;
        saved.statistics=locus::core::RunStatistics{4,4,0.0,0.0};
        selection.ReplaceResults(historyKey,{saved},std::string(selection.VisibleIdentity(library).revision));
        presenter.BeginFrame(library,selection,1.6f);
        presenter.Sync();
        context->Update();
        auto* results=document->GetElementById("results-list");
        auto* row=results && results->GetNumChildren()>0 ? results->GetChild(0):nullptr;
        auto* viewport=document->GetElementById("results-scroll");
        ok &= Check(row && row->GetNumChildren()==4 &&
                    row->GetChild(0)->IsClassSet("rank-B") &&
                    row->GetChild(0)->GetInnerRML()=="B" &&
                    row->GetChild(1)->GetInnerRML()=="80.00%" &&
                    row->GetChild(2)->GetInnerRML()=="4/5" &&
                    row->GetChild(2)->IsClassSet("result-combo") &&
                    row->GetChild(2)->GetAbsoluteLeft()>
                        row->GetChild(1)->GetAbsoluteLeft(),
                    "history row contains rank, accuracy and right-side combo");
        if (row && viewport && viewport->GetClientHeight()>0) {
            const int x=static_cast<int>(row->GetAbsoluteLeft()+row->GetOffsetWidth()/2);
            const int y=static_cast<int>(row->GetAbsoluteTop()+row->GetOffsetHeight()/2);
            context->ProcessMouseMove(x,y,0);
            context->ProcessMouseButtonDown(0,0);
            context->ProcessMouseButtonUp(0,0);
        }
        FrameInput resultInput;
        resultInput.startPressed=true;
        presenter.ProcessKeyboard(resultInput);
        const auto resultEvent=presenter.EndFrame();
        ok &= Check(row && viewport && viewport->GetClientHeight()>0 &&
                    resultEvent.viewResultIndex==0 && !resultEvent.playSelected &&
                    !resultInput.startPressed,"saved result has a clickable row and owns navigation");

        presenter.BeginFrame(library,selection,1.6f);
        selection.SelectChart(1,library);
        if (row) row->Click(); // Still the previous DOM, before Sync.
        presenter.Sync();
        context->Update();
        ok &= Check(presenter.EndFrame().viewResultIndex<0 && results &&
                    results->GetNumChildren()==1 && results->GetChild(0)->IsClassSet("empty"),
                    "switching charts retires stale history rows before replacement loads");
        selection.SelectChart(0,library);

        // An event after EndFrame must not use borrowed frame model pointers.
        hard = ChartRow(tree,1,1);
        if (hard) hard->Click();
        ok &= Check(selection.selectedChart==0,"events outside frame cannot mutate model");
        presenter.BeginFrame(library,selection,1.6f);
        auto* edit = document->GetElementById("edit");
        if (edit) edit->Click();
        const auto editing = presenter.EndFrame();
        ok &= Check(edit && editing.editSelected && !editing.playSelected,
                    "native EDIT emits only the typed Edit command");

        // Keyboard uses the same collected shortcut flags as the fallback,
        // regardless of the physical key configured in GameSettings.
        presenter.BeginFrame(library,selection,1.6f);
        FrameInput keyboard;
        keyboard.openEditorPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto shortcutEdit = presenter.EndFrame();
        ok &= Check(shortcutEdit.editSelected && !shortcutEdit.playSelected &&
                    !keyboard.openEditorPressed,
                    "configured Edit shortcut becomes one typed action");
        presenter.BeginFrame(library,selection,1.6f);
        keyboard = {};
        keyboard.refreshLibraryPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto shortcutRefresh = presenter.EndFrame();
        ok &= Check(shortcutRefresh.refresh && !keyboard.refreshLibraryPressed,
                    "configured Refresh shortcut is consumed");
        presenter.BeginFrame(library,selection,1.6f);
        ok &= Check(edit && edit->Focus(),"EDIT button accepts keyboard focus");
        keyboard = {};
        keyboard.startPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto enterEdit = presenter.EndFrame();
        ok &= Check(enterEdit.editSelected && !enterEdit.playSelected &&
                    !keyboard.startPressed,
                    "focused EDIT consumes Enter without launching PLAY");

        presenter.BeginFrame(library,selection,1.6f);
        easy = ChartRow(tree,1,0);
        ok &= Check(easy && easy->Focus(),"selected difficulty accepts focus");
        keyboard = {};
        keyboard.startPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto enterChart = presenter.EndFrame();
        ok &= Check(enterChart.playSelected && !enterChart.editSelected &&
                    !keyboard.startPressed && selection.selectedChart==0,
                    "Enter on focused chart starts selected difficulty");

        presenter.BeginFrame(library,selection,1.6f);
        Rml::Element* songRow = nullptr;
        if (tree) for (int i=0;i<tree->GetNumChildren();++i) {
            auto* row = tree->GetChild(i);
            if (row && row->GetAttribute<Rml::String>("data-action","")=="song" &&
                row->GetAttribute<int>("data-song",-1)==1) { songRow=row; break; }
        }
        ok &= Check(songRow && songRow->Focus(),"song row accepts focus");
        keyboard = {};
        keyboard.startPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto enterSong = presenter.EndFrame();
        ok &= Check(enterSong.playSelected && !enterSong.editSelected,
                    "Enter on focused song starts selected difficulty");

        presenter.BeginFrame(library,selection,1.6f);
        auto* search = dynamic_cast<Rml::ElementFormControlInput*>(document->GetElementById("search"));
        ok &= Check(search && search->Focus(),"native search can be focused");
        if (search) {
            for (char c : std::string("zzzzzzzz"))
                context->ProcessTextInput(static_cast<Rml::Character>(c));
        }
        presenter.Sync();
        context->Update();
        ok &= Check(search && search->GetValue()=="zzzzzzzz",
                    "RmlUi text widget receives the typed characters");
        ok &= Check(selection.search=="zzzzzzzz" && tree &&
                    !ChartRow(tree,1,0) && !ChartRow(tree,1,1),
                    "native text input filters the real library");
        if (search) {
            context->ProcessKeyDown(Rml::Input::KI_A,Rml::Input::KM_CTRL);
            context->ProcessKeyUp(Rml::Input::KI_A,Rml::Input::KM_CTRL);
            context->ProcessKeyDown(Rml::Input::KI_BACK,0);
            context->ProcessKeyUp(Rml::Input::KI_BACK,0);
        }
        presenter.Sync();
        context->Update();
        ok &= Check(selection.search.empty() && ChartRow(tree,1,0) &&
                    ChartRow(tree,1,1),
                    "clearing the real search widget restores both difficulties");
        keyboard = {};
        keyboard.startPressed = true;
        keyboard.openEditorPressed = true;
        keyboard.refreshLibraryPressed = true;
        keyboard.backPressed = true;
        presenter.ProcessKeyboard(keyboard);
        const auto searchOnly = presenter.EndFrame();
        ok &= Check(!searchOnly.playSelected && !searchOnly.editSelected &&
                    !searchOnly.refresh && !keyboard.backPressed &&
                    !keyboard.startPressed && !keyboard.openEditorPressed &&
                    !keyboard.refreshLibraryPressed,
                    "search owns activation, rebindable shortcuts and navigation");
        presenter.BeginFrame(library,selection,1.6f);
        auto* scope=document->GetElementById("search-field");
        auto* reset=document->GetElementById("library-reset");
        if (search) { search->Focus(); context->ProcessTextInput("hArD"); }
        presenter.Sync();
        context->Update();
        ok &= Check(!scope && selection.selectedChart==1 && ChartRow(tree,1,1) &&
                    !ChartRow(tree,1,0),"all-fields search filters and selects a real difficulty without case sensitivity");
        if (reset) reset->Click();
        presenter.Sync();
        context->Update();
        ok &= Check(reset && selection.search.empty() && ChartRow(tree,1,0) &&
                    ChartRow(tree,1,1),"reset restores complete catalog projection");
        auto* viewButton=document->GetElementById("library-view");
        if (viewButton) viewButton->Click();
        presenter.Sync(); context->Update();
        ok &= Check(viewButton && selection.filter.Flat() && !ChartRow(tree,1,-1) &&
                    ChartRow(tree,1,0) && ChartRow(tree,1,1),"flat view displays each chart separately");
        if (viewButton) viewButton->Click();
        presenter.Sync(); context->Update();
        auto* parent=ChartRow(tree,1,-1);
        if (parent) parent->Click();
        presenter.Sync();
        context->Update();
        presenter.FocusSelectedDifficulty();
        ok &= Check(parent && selection.selectedChart==0 && ChartRow(tree,1,0) &&
                    ChartRow(tree,1,0)->IsClassSet("active") &&
                    context->GetFocusElement()==ChartRow(tree,1,0),
                    "pack activation selects and focuses first visible difficulty");
        auto* treeViewport=document->GetElementById("tree-scroll");
        if (treeViewport) {
            const float x=treeViewport->GetAbsoluteLeft()+20;
            const float y=treeViewport->GetAbsoluteTop()+20;
            const auto down=presenter.RouteTreePointer(x,y,true,true,false);
            const auto tap=presenter.RouteTreePointer(x,y,false,false,true);
            ok &= Check(!down.nativeButtons && !tap.nativeButtons && tap.clickOnRelease,
                        "library row tap dispatches exactly one delayed native click");
            presenter.RouteTreePointer(x,y,true,true,false);
            const auto move=presenter.RouteTreePointer(x,y+30,false,true,false);
            const auto release=presenter.RouteTreePointer(x,y+30,false,false,true);
            ok &= Check(!move.nativeButtons && !release.nativeButtons && !release.clickOnRelease,
                        "dragging the list never activates a chart on release");
        } else ok &= Check(false,"tree viewport exists for pointer capture");
        presenter.EndFrame();
        presenter.Attach(nullptr);
        document->RemoveEventListener("click",&listener);
        document->RemoveEventListener("change",&listener);
        document->Hide();
    }
    if (context) Rml::RemoveContext("play-presenter-test");
    Rml::Shutdown();
    return ok;
}

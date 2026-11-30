#include "app/native_play_ui.h"
#include "app/app_input.h"
#include "app/menu_ui.h"
#include "app/rml_ui_text.h"
#include "app/rml_modal_focus.h"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/Element.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Event.h>
#include "raylib.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>

namespace locus::app {
namespace {


std::string Rating(double value) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(1) << value;
    return stream.str();
}

std::string Accuracy(double value) {
    std::ostringstream stream;
    stream << std::fixed << std::setprecision(2) << value << "%";
    return stream.str();
}

// Decimal bounds are optional; an invalid intermediate edit never silently
// changes the active filter. Keep parsing independent of the OS locale.
bool ParseDifficultyBound(std::string value,std::optional<double>& out) {
    if (value.empty()) { out.reset(); return true; }
    std::replace(value.begin(),value.end(),',','.');
    std::istringstream stream(value);
    stream.imbue(std::locale::classic());
    double number=0;
    if (!(stream>>number) || !std::isfinite(number) || number<0) return false;
    stream>>std::ws;
    if (!stream.eof()) return false;
    out=number;
    return true;
}
std::string BoundText(const std::optional<double>& value) {
    if (!value) return {};
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream<<std::setprecision(9)<<*value;
    return stream.str();
}
std::string StarText(double value) { return "\xE2\x98\x85 "+Rating(value); }

// Tree rows have two heights (42/45dp plus a 6dp gap). Use the
// shortest step to guarantee coverage even if every visible row is a chart.
LibraryRowWindow TreeViewport(const std::vector<float>& offsets,
                              Rml::Element* scroll,float density) {
    const float height = scroll ? LibraryScrollDp(scroll->GetClientHeight(),density) : 0.0f;
    const float top = scroll ? LibraryScrollDp(scroll->GetScrollTop(),density) : 0.0f;
    return VisibleLibraryRows(offsets,top,VirtualRowsForViewport(height,48.0f,6),6);
}
LibraryRowWindow ResultViewport(std::size_t count,Rml::Element* scroll,
                                float density,float step) {
    const float height = scroll ? LibraryScrollDp(scroll->GetClientHeight(),density) : 0.0f;
    const float top = scroll ? LibraryScrollDp(scroll->GetScrollTop(),density) : 0.0f;
    return VisibleResultRows(count,top,step,VirtualRowsForViewport(height,step),5);
}

} // namespace

void NativePlayUi::Attach(Rml::ElementDocument* document) noexcept {
    document_ = document;
    currentUi_ = nullptr;
    currentLibrary_ = nullptr;
    pending_ = {};
    lastDensity_ = 1.0f;
    lastTreeCache_ = nullptr;
    lastTreeGeneration_ = 0;
    lastSummaryKey_.reset();
    lastNotice_.clear();
    lastFilter_.reset();
    selectedRating_.reset();
    displayedRatingKey_.reset();
    ratingPending_=false;
    focusSelectedRow_=false;
    ensureSelectionVisible_=false;
    treePointerCaptured_=treePointerDragged_=false;
    dragScroll_=false;
    lastResultsRevision_.reset();
    treeOffsets_.clear();
    treeFirst_ = treeEnd_ = static_cast<std::size_t>(-1);
    resultFirst_ = resultEnd_ = static_cast<std::size_t>(-1);
    resultRowStep_ = 43.0f;
    lastSelectedSong_ = lastSelectedChart_ = -1;
    lastTreeChartFocused_ = false;
}

void NativePlayUi::SetSearch(const std::string& value) {
    if (!document_) return;
    if (auto* search = dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById("search")))
        search->SetValue(value);
}

NativePlayUi::ScrollPosition NativePlayUi::ReadScrollPosition(float density) const {
    ScrollPosition position;
    if (!document_) return position;
    if (auto* tree = document_->GetElementById("tree-scroll"))
        position.treeDp = LibraryScrollDp(tree->GetScrollTop(),density);
    if (auto* history = document_->GetElementById("results-scroll"))
        position.historyDp = LibraryScrollDp(history->GetScrollTop(),density);
    return position;
}

void NativePlayUi::RestoreScrollPosition(ScrollPosition position, float density) {
    if (!document_) return;
    if (auto* tree = document_->GetElementById("tree-scroll"))
        tree->SetScrollTop(LibraryScrollPixels(position.treeDp,density));
    if (auto* history = document_->GetElementById("results-scroll"))
        history->SetScrollTop(LibraryScrollPixels(position.historyDp,density));
}

void NativePlayUi::BeginFrame(const SongLibrary& library, SongSelectUi& ui, float density) noexcept {
    currentLibrary_ = &library;
    currentUi_ = &ui;
    lastDensity_ = density;
    pending_ = {};
}

void NativePlayUi::Sync() {
    if (document_ && currentUi_ && currentLibrary_)
        Rebuild(*currentLibrary_,*currentUi_);
}

MenuEvents NativePlayUi::EndFrame() noexcept {
    currentUi_ = nullptr;
    currentLibrary_ = nullptr;
    const auto result = pending_;
    pending_ = {};
    return result;
}

void NativePlayUi::SetText(const char* id, const std::string& value) {
    if (document_)
        UpdateRmlText(document_->GetElementById(id), value);
}

bool NativePlayUi::IsFilterInputFocused() const {
    if (!document_ || !document_->GetContext()) return false;
    const auto* focus=document_->GetContext()->GetFocusElement();
    if (!focus) return false;
    const auto& id=focus->GetId();
    return id=="search" || id=="library-min" || id=="library-max";
}

void NativePlayUi::SyncFilterControls(const SongSelectUi& ui) {
    if (lastFilter_ && *lastFilter_==ui.filter) return;
    static const char* const fields[]={"ALL FIELDS","TITLE","ARTIST","MAPPER","TAGS","DIFF NAME"};
    static const char* const sorts[]={"TITLE","ARTIST","MAPPER","MAX DIFF","BPM"};
    SetText("search-field",fields[static_cast<int>(ui.filter.field)]);
    SetText("library-sort",sorts[static_cast<int>(ui.filter.sort)]);
    SetText("library-sort-direction",ui.filter.descending?"DESC":"ASC");
    for (const auto& bound : {std::pair{"library-min",ui.filter.minimumDifficulty},
                              std::pair{"library-max",ui.filter.maximumDifficulty}}) {
        if (auto* control=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(bound.first));
            control && document_->GetContext()->GetFocusElement()!=control) {
            const auto value=BoundText(bound.second);
            if (control->GetValue()!=value) control->SetValue(value);
            control->SetClass("invalid",false);
        }
    }
    lastFilter_=ui.filter;
}

void NativePlayUi::FocusSelectedDifficulty() {
    if (!focusSelectedRow_ || !document_ || !currentUi_) return;
    if (auto* rows=document_->GetElementById("tree")) {
        for (int i=0;i<rows->GetNumChildren();++i) {
            auto* row=rows->GetChild(i);
            if (row && row->GetAttribute<int>("data-song",-1)==currentUi_->selectedSong &&
                row->GetAttribute<int>("data-chart",-1)==currentUi_->selectedChart) {
                if (row->Focus()) focusSelectedRow_=false;
                return;
            }
        }
    }
}

void NativePlayUi::DragScroll(float x,float y,bool pressed,bool held) {
    if (!document_ || !currentUi_ || currentUi_->modsOpen || !held) {
        dragScroll_=false;
        return;
    }
    auto* viewport=document_->GetElementById("tree-scroll");
    if (!viewport) return;
    if (pressed) {
        dragScroll_=x>=viewport->GetAbsoluteLeft() &&
            x<viewport->GetAbsoluteLeft()+viewport->GetOffsetWidth() &&
            y>=viewport->GetAbsoluteTop() &&
            y<viewport->GetAbsoluteTop()+viewport->GetOffsetHeight();
        dragY_=y;
    }
    if (dragScroll_) {
        focusSelectedRow_=ensureSelectionVisible_=false;
        viewport->SetScrollTop(viewport->GetScrollTop()+dragY_-y);
        dragY_=y;
    }
}

NativePlayUi::TreePointerDispatch NativePlayUi::RouteTreePointer(
        float x,float y,bool pressed,bool held,bool released) {
    auto* viewport=document_?document_->GetElementById("tree-scroll"):nullptr;
    // The scrollbar keeps its native press/drag behavior; only the list
    // content delays its click until we can distinguish it from a pan.
    const bool inside=viewport && x>=viewport->GetAbsoluteLeft() &&
        x<viewport->GetAbsoluteLeft()+viewport->GetClientWidth() &&
        y>=viewport->GetAbsoluteTop() &&
        y<viewport->GetAbsoluteTop()+viewport->GetClientHeight();
    const bool allowed=viewport && currentUi_ && !currentUi_->modsOpen;
    if (pressed) {
        treePointerCaptured_=allowed && inside;
        treePointerDragged_=false;
        treePointerX_=x;
        treePointerY_=treePointerLastY_=y;
    }
    if (!treePointerCaptured_) return {};
    if (!allowed) {
        if (released || !held) treePointerCaptured_=false;
        return {false,false};
    }
    const float threshold=5.0f*std::max(0.1f,lastDensity_);
    if (!treePointerDragged_ &&
        std::hypot(x-treePointerX_,y-treePointerY_)>=threshold)
        treePointerDragged_=true;
    if (treePointerDragged_) {
        focusSelectedRow_=ensureSelectionVisible_=false;
        viewport->SetScrollTop(viewport->GetScrollTop()+treePointerLastY_-y);
        treePointerLastY_=y;
    }
    const bool click=released && !treePointerDragged_ && inside;
    if (released || (!held && !pressed)) treePointerCaptured_=false;
    return {false,click};
}

void NativePlayUi::ProcessEvent(Rml::Event& event) {
    auto* target = event.GetTargetElement();
    if (!target || !document_ || !currentUi_ || !currentLibrary_)
        return;
    // RmlUi's WidgetTextInput emits Change for every edit (including
    // paste/backspace), not the HTML-style Input event.
    if (event.GetType() == "change") {
        if (target->GetId()=="library-min" || target->GetId()=="library-max") {
            if (currentUi_->modsOpen) return;
            if (auto* field=dynamic_cast<Rml::ElementFormControlInput*>(target)) {
                auto& bound=target->GetId()=="library-min"?currentUi_->filter.minimumDifficulty:currentUi_->filter.maximumDifficulty;
                focusSelectedRow_=false;
                const bool valid=ParseDifficultyBound(field->GetValue(),bound);
                field->SetClass("invalid",!valid);
            }
            return;
        }
        if (target->GetId()=="ht-rate" || target->GetId()=="dt-rate") {
            if (auto* slider=dynamic_cast<Rml::ElementFormControlInput*>(target)) {
                try {
                    const int percent=std::stoi(slider->GetValue());
                    if (target->GetId()=="ht-rate") currentUi_->mods.halfTimePercent=std::clamp(percent,50,99);
                    else currentUi_->mods.doubleTimePercent=std::clamp(percent,101,150);
                } catch (...) {}
            }
            return;
        }
        if (target->GetId() != "search" || currentUi_->modsOpen) return;
        if (auto* search = dynamic_cast<Rml::ElementFormControlInput*>(target)) {
            const auto value = search->GetValue();
            if (value == currentUi_->search) return;
            currentUi_->search = value;
            focusSelectedRow_=false;
            if (auto* scroll = document_->GetElementById("tree-scroll"))
                scroll->SetScrollTop(0);
            // The host's post-input Sync processes a whole burst of text
            // events once, rather than rebuilding the catalog per character.
        }
        return;
    }
    if (event.GetType() != "click") return;
    while (target && !target->HasAttribute("data-action"))
        target = target->GetParentNode();
    if (!target || target->HasAttribute("disabled")) return;
    const std::string action =
        target->GetAttribute<Rml::String>("data-action", "");
    if (action == "mods-open") { currentUi_->modsOpen=true; pending_={}; }
    else if (action == "mods-close") currentUi_->modsOpen=false;
    else if (action == "mods-reset") currentUi_->mods={};
    else if (currentUi_->modsOpen && action.rfind("mod-",0)!=0) return;
    else if (action=="mod-ht") {
        if(currentUi_->mods.rateMod==core::RateMod::HalfTime && currentUi_->mods.daycore)
            currentUi_->mods.daycore=false;
        else currentUi_->mods.Toggle(core::RateMod::HalfTime);
    } else if (action=="mod-dt") {
        if(currentUi_->mods.rateMod==core::RateMod::DoubleTime && currentUi_->mods.nightcore)
            currentUi_->mods.nightcore=false;
        else currentUi_->mods.Toggle(core::RateMod::DoubleTime);
    }
    else if (action=="mod-daycore") {
        currentUi_->mods.daycore=currentUi_->mods.rateMod!=core::RateMod::HalfTime ||
            !currentUi_->mods.daycore;
        currentUi_->mods.rateMod=core::RateMod::HalfTime;
    } else if (action=="mod-nightcore") {
        currentUi_->mods.nightcore=currentUi_->mods.rateMod!=core::RateMod::DoubleTime ||
            !currentUi_->mods.nightcore;
        currentUi_->mods.rateMod=core::RateMod::DoubleTime;
    }
    else if (action.rfind("mod-",0)==0) {
        for (const auto& mod : core::kPlayModDefinitions)
            if (action == std::string("mod-")+mod.id) currentUi_->ToggleMod(mod.mod);
    }
    else if (action == "search-field") {
        auto& field=currentUi_->filter.field;
        field=static_cast<LibrarySearchField>((static_cast<int>(field)+1)%6);
    } else if (action == "library-sort") {
        auto& sort=currentUi_->filter.sort;
        sort=static_cast<LibrarySort>((static_cast<int>(sort)+1)%5);
    } else if (action == "library-sort-direction") {
        currentUi_->filter.descending=!currentUi_->filter.descending;
    } else if (action == "library-reset") {
        currentUi_->filter={};
        currentUi_->search.clear();
        lastFilter_.reset();
        SetSearch("");
    } else if (action == "edit") {
        if (currentUi_->ReconcileFilteredSelection(*currentLibrary_)) pending_.editSelected=true;
    }
    else if (action == "rescan") pending_.refresh = true;
    else if (action == "song") {
        const int song = target->GetAttribute<int>("data-song", -1);
        if (song >= 0) {
            currentUi_->SelectSong(song, *currentLibrary_);
            focusSelectedRow_=true;
        }
    } else if (action == "chart") {
        const int song = target->GetAttribute<int>("data-song", -1);
        const int chart = target->GetAttribute<int>("data-chart", -1);
        if (song >= 0 && chart >= 0) {
            if (currentUi_->selectedSong==song && currentUi_->selectedChart==chart && currentUi_->treeChartFocused) {
                pending_.playSelected=true;
                return;
            }
            if (currentUi_->selectedSong != song)
                currentUi_->SelectSong(song, *currentLibrary_);
            currentUi_->SelectChart(chart, *currentLibrary_);
            focusSelectedRow_=true;
        }
    } else if (action == "result") {
        if (!currentUi_->ReconcileFilteredSelection(*currentLibrary_)) return;
        const int index=target->GetAttribute<int>("data-index",-1);
        if (index>=0 && index<static_cast<int>(currentUi_->results.size()) &&
            currentUi_->results[static_cast<std::size_t>(index)].id==
                target->GetAttribute<Rml::String>("data-run",""))
            pending_.viewResultIndex=index;
    }
}

std::string NativePlayUi::SelectedStarText() const {
    return selectedRating_?StarText(selectedRating_->overall):ratingPending_?"★ …":"★ --";
}

bool NativePlayUi::SyncSelectedRating(const SongLibrary& library,const SongSelectUi& ui,
                                      bool hasSelection) {
    const int rate=ui.mods.RatePercent();
    const auto transforms=ui.mods.flags & (core::ModBit(core::PlayMod::Mirror)|core::ModBit(core::PlayMod::Random));
    const auto seed=core::HasMod(transforms,core::PlayMod::Random)?ui.mods.randomSeed:0;
    std::optional<RatingKey> desired;
    if (hasSelection) desired=RatingKey{&library,library.Revision(),ui.selectedSong,ui.selectedChart,rate,transforms,seed};
    bool changed=desired!=displayedRatingKey_;
    if (changed) {
        displayedRatingKey_=desired;
        selectedRating_.reset();
        ratingPending_=false;
    }
    if (ratingWorker_.valid() &&
        ratingWorker_.wait_for(std::chrono::seconds(0))==std::future_status::ready) {
        try {
            ratingCache_=ratingWorker_.get();
        } catch (...) {
            ratingCache_={};
        }
        completedRatingKey_=workerRatingKey_;
        workerRatingKey_.reset();
    }
    if (!desired) return changed;
    if (rate==100 && !transforms) {
        if (changed) {
            if (const auto* chart=ui.Selected(library)) selectedRating_=chart->difficulty;
            else if (ui.selectedSong==0) selectedRating_=DemoChartDifficulty();
        }
        return changed;
    }
    if (completedRatingKey_==desired) {
        if (changed || ratingPending_) {
            selectedRating_=ratingCache_.rating;
            ratingPending_=false;
            return true;
        }
        return false;
    }
    if (!ratingPending_) { ratingPending_=true; changed=true; }
    if (ratingWorker_.valid()) return changed;
    // Coalesce intermediate slider/selection changes while a job is running.
    // Reuse the previous job's validated payload for the same catalog entry.
    if (ratingCache_.source!=&library || ratingCache_.revision!=library.Revision() ||
        ratingCache_.song!=ui.selectedSong || ratingCache_.chart!=ui.selectedChart) {
        ratingCache_={};
        ratingCache_.source=&library;
        ratingCache_.revision=library.Revision();
        ratingCache_.song=ui.selectedSong;
        ratingCache_.chart=ui.selectedChart;
    }
    try {
        std::optional<LibraryChart> compact;
        if (!ratingCache_.attemptedLoad)
            if (const auto* chart=ui.Selected(library)) compact=*chart;
        const bool demo=ui.selectedSong==0;
        workerRatingKey_=desired;
        completedRatingKey_.reset();
        ratingWorker_=std::async(std::launch::async,
            [cache=std::move(ratingCache_),compact=std::move(compact),demo,rate,transforms,seed]() mutable {
                EvaluateSelectedRateDifficulty(cache,compact?&*compact:nullptr,demo,rate,transforms,seed);
                return std::move(cache);
            });
        ratingCache_={};
    } catch (...) {
        ratingCache_={};
        completedRatingKey_=desired;
        workerRatingKey_.reset();
        ratingPending_=false;
        selectedRating_.reset();
        return true;
    }
    return changed;
}

void NativePlayUi::UpdateSummary(const SongLibrary& library, SongSelectUi& ui) {
    SetText("mod-ht-label", std::to_string(ui.mods.halfTimePercent)+"%");
    SetText("mod-dt-label", std::to_string(ui.mods.doubleTimePercent)+"%");
    for (const auto& item : {std::pair{"mod-ht",core::RateMod::HalfTime},std::pair{"mod-dt",core::RateMod::DoubleTime}})
        if (auto* button=document_->GetElementById(item.first)) button->SetClass("selected",ui.mods.rateMod==item.second);
    if (auto* button=document_->GetElementById("mod-daycore"))
        button->SetClass("selected",ui.mods.daycore && ui.mods.rateMod==core::RateMod::HalfTime);
    if (auto* button=document_->GetElementById("mod-nightcore"))
        button->SetClass("selected",ui.mods.nightcore && ui.mods.rateMod==core::RateMod::DoubleTime);
    for (const auto& mod : core::kPlayModDefinitions)
        if (auto* button=document_->GetElementById(std::string("mod-")+mod.id)) button->SetClass("selected",core::HasMod(ui.mods.flags,mod.mod));
    for (const auto& item : {std::pair{"ht-rate",ui.mods.halfTimePercent},std::pair{"dt-rate",ui.mods.doubleTimePercent}})
        if (auto* slider=dynamic_cast<Rml::ElementFormControlInput*>(document_->GetElementById(item.first))) {
            const auto value=std::to_string(item.second);
            if (slider->GetValue()!=value) slider->SetValue(value);
        }
    const int percent=ui.mods.RatePercent();
    const auto summary=core::FormatMods(percent,ui.mods.flags,ui.mods.PitchFollowsRate(percent));
    SetText("mods-selection",summary);
    if (auto* button=document_->GetElementById("mods-button")) button->SetClass("selected",summary!="NM");
    SetRmlModalVisibility(document_->GetElementById("mods-overlay"),ui.modsOpen);
    const LibrarySong* song = ui.selectedSong > 0 &&
        ui.selectedSong <= static_cast<int>(library.Songs().size())
        ? &library.Songs()[static_cast<std::size_t>(ui.selectedSong - 1)]
        : nullptr;
    const LibraryChart* chart = ui.Selected(library);
    const bool hasSelection=!LibraryTreeRows(library,ui).empty();
    const auto rating=hasSelection?selectedRating_:std::nullopt;
    SetText("mods-rating",SelectedStarText());
    if (auto* edit=document_->GetElementById("edit")) {
        if (hasSelection) edit->RemoveAttribute("disabled");
        else edit->SetAttribute("disabled",true);
    }
    if (auto* history=document_->GetElementById("history"))
        history->SetProperty("display",hasSelection?"flex":"none");
    const auto metric = [&](double core::ChartDifficulty::* field) {
        return rating ? Rating((*rating).*field) : std::string("--");
    };
    SetText("difficulty-label", summary=="NM" ? "DIFFICULTY V4" : "DIFFICULTY / "+summary);
    // Initial library-index telemetry is not a user-facing notification.
    SetText("notice", ui.notice.rfind("LIBRARY:", 0) == 0
        ? "" : ui.notice);
    SetText("song-title", !hasSelection?"NO MATCHING CHARTS":song?song->title:"BUILT-IN DEMO");
    SetText("song-author", !hasSelection?"":song
        ? (song->artist.empty() ? "UNKNOWN ARTIST" : song->artist)
        : "LOCUS");
    SetText("song-mapper", hasSelection && song && !song->mapper.empty()
        ? "Mapped by " + song->mapper : "");
    SetText("song-meta", !hasSelection?"":song
        ? Rating(song->bpm * percent / 100.0) + " BPM  /  " +
          std::to_string(song->charts.size()) + " CHARTS"
        : Rating(120.0 * percent / 100.0) + " BPM  /  1 CHART");
    std::string tags;
    if (hasSelection && song) {
        for (std::size_t i = 0; i < song->tags.size() && i < 3; ++i) {
            if (!tags.empty()) tags += "  /  ";
            tags += song->tags[i];
        }
    }
    SetText("song-tags", tags);
    SetText("chart-title", !hasSelection?"":chart?chart->metadata.title:"ORIGINAL");
    SetText("rating",SelectedStarText());
    SetText("chart-notes", rating ? std::to_string(rating->notes) + " EVENTS / " +
        std::to_string(rating->keyPresses) + " KEYS" : ratingPending_?"CALCULATING DIFFICULTY...":hasSelection?"RATING UNAVAILABLE - RESCAN":"");
    SetText("metric-speed", metric(&core::ChartDifficulty::speed));
    SetText("metric-rhythm", metric(&core::ChartDifficulty::rhythm));
    SetText("metric-coord", metric(&core::ChartDifficulty::coordination));
    SetText("metric-reading", metric(&core::ChartDifficulty::reading));
    SetText("metric-stamina", metric(&core::ChartDifficulty::stamina));
    SetText("metric-fingers", metric(&core::ChartDifficulty::fingerStrain));

}

void NativePlayUi::RebuildRows(const SongLibrary& library, SongSelectUi& ui) {
    auto* rows = document_->GetElementById("tree");
    if (!rows) return;
    auto* scroll = document_->GetElementById("tree-scroll");
    const float oldScroll = scroll ? scroll->GetScrollTop() : 0;
    const auto view = TreeViewport(treeOffsets_,scroll,lastDensity_);
    const auto& entries = LibraryTreeRows(library,ui);
    std::ostringstream html;
    if (view.before > 0.0f)
        html << "<div class='tree-spacer' style='height:"
             << view.before << "dp;flex:0 0 " << view.before << "dp'></div>";
    for (std::size_t index = view.first; index < view.end; ++index) {
        const auto& item = entries[index];
        const bool isChart = item.chart >= 0;
        const bool active=isChart && item.song==ui.selectedSong && item.chart==ui.selectedChart;
        std::string name;
        double difficulty = 0;
        if (item.song == 0) {
            name = isChart ? "ORIGINAL" : "BUILT-IN DEMO";
            if (isChart) difficulty = DemoChartDifficulty().overall;
        } else {
            const auto& song = library.Songs()[
                static_cast<std::size_t>(item.song - 1)];
            if (!isChart) name = song.title;
            else {
                const auto& chart = song.charts[
                    static_cast<std::size_t>(item.chart)];
                name = chart.metadata.title;
                difficulty = chart.difficulty.overall;
            }
        }
        html << "<button class='" << (isChart ? "chart-row" : "song-row")
             << (active ? " active" : "")
             << "' data-action='" << (isChart ? "chart" : "song")
             << "' data-song='" << item.song << "'";
        if (isChart) html << " data-chart='" << item.chart << "'";
        html << ">";
        if (isChart) html << "<span class='chart-marker'></span>";
        else html << "<span class='row-chevron"
                  << (item.song == ui.selectedSong ? " expanded" : "")
                  << "'></span>";
        html << "<span class='row-label'>" << EscapeRml(name) << "</span>";
        if (isChart) html << "<span class='row-rating'>"
                          << (active?SelectedStarText():StarText(difficulty)) << "</span>";
        else {
            const std::size_t count=ui.treeCache.matchedCounts[static_cast<std::size_t>(item.song)];
            html << "<span class='row-count'>" << count << "</span>";
        }
        html << "</button>";
    }
    if (view.after > 0.0f)
        html << "<div class='tree-spacer' style='height:"
             << view.after << "dp;flex:0 0 " << view.after << "dp'></div>";
    if (entries.empty()) html << "<div class='empty'>NO MATCHING SONGS</div>";
    for (auto* focus=document_->GetContext()->GetFocusElement(); focus;
         focus=focus->GetParentNode()) {
        if (focus==rows) { document_->Focus(); break; }
    }
    rows->SetInnerRML(html.str());
    if (scroll) scroll->SetScrollTop(oldScroll);
    treeFirst_ = view.first;
    treeEnd_ = view.end;

}

void NativePlayUi::SyncTreeSelection(const SongLibrary& library,const SongSelectUi& ui) {
    auto* rows = document_->GetElementById("tree");
    if (!rows) return;
    for (int i=0; i<rows->GetNumChildren(); ++i) {
        auto* row=rows->GetChild(i);
        if (!row || !row->HasAttribute("data-song")) continue;
        const int song=row->GetAttribute<int>("data-song",-1);
        const int chart=row->GetAttribute<int>("data-chart",-1);
        const bool active=chart>=0 && song==ui.selectedSong && chart==ui.selectedChart;
        if (row->IsClassSet("active") != active) row->SetClass("active",active);
        if (song>=0 && chart>=0 && row->GetNumChildren()==3) {
            const double base=song==0?DemoChartDifficulty().overall:
                library.Songs()[static_cast<std::size_t>(song-1)].charts[static_cast<std::size_t>(chart)].difficulty.overall;
            UpdateRmlText(row->GetChild(2),active?SelectedStarText():StarText(base));
        }
    }
}

void NativePlayUi::RebuildResults(SongSelectUi& ui) {
    auto* rows = document_->GetElementById("results-list");
    if (!rows) return;
    auto* scroll = document_->GetElementById("results-scroll");
    const float oldScroll = scroll ? scroll->GetScrollTop() : 0;
    SetText("result-count", std::to_string(ui.results.size()));
    const auto window = ResultViewport(ui.results.size(),scroll,lastDensity_,resultRowStep_);
    std::ostringstream html;
    if (window.before > 0.0f)
        html << "<div class='result-spacer' style='height:"
             << window.before << "dp;flex:0 0 " << window.before << "dp'></div>";
    for (std::size_t i = window.first; i < window.end; ++i) {
        const auto& result = ui.results[i];
        const auto rank=core::RankForAccuracy(result.accuracyPercent,result.grades.Resolved());
        const char* name=core::ResultRankName(rank);
        html << "<button class='result' data-action='result' data-index='"
             << i << "' data-run='" << EscapeRml(result.id)
             << "'><span class='button-label result-rank rank-"
             << (rank==core::ResultRank::None ? "none" : name)
             << "'>" << name << "</span><span class='button-label result-accuracy'>"
             << Accuracy(result.accuracyPercent)
             << "</span><span class='button-label result-combo'>"
             << FormatRunCombo(result) << "</span><span class='button-label result-mod'>"
             << FormatRunMods(result)
             << "</span></button>";
    }
    if (window.after > 0.0f)
        html << "<div class='result-spacer' style='height:"
             << window.after << "dp;flex:0 0 " << window.after << "dp'></div>";
    if (ui.results.empty())
        html << "<div class='empty'>"
             << (ui.resultsLoading ? "LOADING RESULTS..." : "NO SAVED RESULTS")
             << "</div>";
    rows->SetInnerRML(html.str());
    if (scroll) scroll->SetScrollTop(oldScroll);
    resultFirst_ = window.first;
    resultEnd_ = window.end;
}

void NativePlayUi::Rebuild(const SongLibrary& library, SongSelectUi& ui) {
    // Share the cached structural projection with keyboard navigation.
    // Moving between children only changes the active class and scroll.
    SyncFilterControls(ui);
    const bool hasSelection=ui.ReconcileFilteredSelection(library);
    const auto& entries = LibraryTreeRows(library,ui);
    const bool structureChanged = lastTreeCache_ != &ui.treeCache ||
        lastTreeGeneration_ != ui.treeCache.generation;
    const bool selectionChanged = ui.selectedSong != lastSelectedSong_ ||
        ui.selectedChart != lastSelectedChart_ ||
        ui.treeChartFocused != lastTreeChartFocused_;
    if (structureChanged) {
        treeOffsets_ = LibraryRowOffsets(entries);
        std::size_t charts=0;
        for (const auto& match : ui.searchCache.matches) charts+=match.charts.size();
        SetText("set-count",std::to_string(ui.searchCache.matches.size())+" SETS / "+std::to_string(charts)+" CHARTS");
        lastTreeCache_ = &ui.treeCache;
        lastTreeGeneration_ = ui.treeCache.generation;
        treeFirst_ = treeEnd_ = static_cast<std::size_t>(-1);
    }
    auto* scroll = document_->GetElementById("tree-scroll");
    if (selectionChanged || structureChanged) ensureSelectionVisible_=hasSelection;
    if (ensureSelectionVisible_ && scroll && scroll->GetClientHeight()>0.0f) {
        const auto index=ui.treeCache.Find(ui.selectedSong,ui.selectedChart);
        if (index < entries.size()) {
            const float start = treeOffsets_[index];
            const float bottom = treeOffsets_[index+1]-6.0f;
            const float viewportStart = LibraryScrollDp(scroll->GetScrollTop(),lastDensity_);
            const float height = LibraryScrollDp(scroll->GetClientHeight(),lastDensity_);
            const float desired=start<viewportStart?start:
                bottom>viewportStart+height?bottom-height:viewportStart;
            scroll->SetScrollTop(LibraryScrollPixels(desired,lastDensity_));
            // The old virtual spacer height may clamp the first request
            // after a filter/expansion change. Retry after RmlUi layout.
            const float actual=LibraryScrollDp(scroll->GetScrollTop(),lastDensity_);
            ensureSelectionVisible_=std::abs(actual-desired)>2.0f;
        } else ensureSelectionVisible_=false;
    }
    lastSelectedSong_ = ui.selectedSong;
    lastSelectedChart_ = ui.selectedChart;
    lastTreeChartFocused_ = ui.treeChartFocused;
    // Status text may change without a selection/index change. Updating it
    // must never recreate all rows or drop scroll position/focus.
    const SummaryKey summary{library.Revision(), ui.selectedSong, ui.selectedChart,
        ui.mods.rateMod, ui.mods.halfTimePercent, ui.mods.doubleTimePercent,
        ui.mods.daycore, ui.mods.nightcore, ui.mods.flags, ui.mods.randomSeed,
        ui.modsOpen,hasSelection};
    const bool ratingChanged=SyncSelectedRating(library,ui,hasSelection);
    const bool summaryChanged=ratingChanged || !lastSummaryKey_ || *lastSummaryKey_!=summary || lastNotice_!=ui.notice;
    if (summaryChanged) {
        UpdateSummary(library,ui);
        lastSummaryKey_=summary;
        lastNotice_=ui.notice;
    }
    const auto window=TreeViewport(treeOffsets_,scroll,lastDensity_);
    if (window.first!=treeFirst_ || window.end!=treeEnd_)
        RebuildRows(library,ui);
    else if (selectionChanged || summaryChanged)
        SyncTreeSelection(library,ui);
    if (!lastResultsRevision_ || *lastResultsRevision_ != ui.resultsRevision) {
        resultFirst_ = resultEnd_ = static_cast<std::size_t>(-1);
        resultRowStep_ = 43.0f;
        lastResultsRevision_ = ui.resultsRevision;
        // Selecting a different difficulty is a new history, not another
        // window of the previous scroll position.
        if (auto* scroll = document_->GetElementById("results-scroll"))
            scroll->SetScrollTop(0);
    }
    // Infer the real height from RmlUi layout after the previous frame.
    // Padding/borders can change at high DPI; a fixed CSS assumption would
    // make virtual spacers shift when scrolling thousands of attempts.
    if (auto* list = document_->GetElementById("results-list")) {
        for (int i = 0; i < list->GetNumChildren(); ++i) {
            auto* child = list->GetChild(i);
            if (child && child->IsClassSet("result") &&
                child->GetOffsetHeight() > 0.0f) {
                const float step = LibraryResultRowStepDp(child->GetOffsetHeight(),lastDensity_);
                if (std::abs(step - resultRowStep_) > 0.5f) {
                    resultRowStep_ = step;
                    resultFirst_ = resultEnd_ = static_cast<std::size_t>(-1);
                }
                break;
            }
        }
    }
    auto* historyScroll = document_->GetElementById("results-scroll");
    const auto visible = ResultViewport(ui.results.size(),historyScroll,lastDensity_,resultRowStep_);
    if (visible.first != resultFirst_ || visible.end != resultEnd_)
        RebuildResults(ui);
}

void NativePlayUi::ProcessKeyboard(FrameInput& input) {
    if (!document_ || !currentUi_ || !currentLibrary_) return;
    auto* context = document_->GetContext();
    if (!context) return;
    if (currentUi_->modsOpen) {
        if (input.backPressed || input.cancelLibrarySearch) currentUi_->modsOpen=false;
        else if (input.startPressed)
            ActivateRmlModalButton(document_->GetElementById("mods-overlay"),
                                   context->GetFocusElement());
        SuppressGlobalMenuShortcuts(input);
        input.backPressed=false;
        return;
    }
    // Resolve ownership before activation, because a click may rebuild the
    // focused subtree. A single Enter must never fall through to PLAY.
    if (pending_.viewResultIndex>=0) {
        SuppressGlobalMenuShortcuts(input);
        return;
    }
    if (IsFilterInputFocused()) {
        if (input.cancelLibrarySearch || input.startPressed)
            if (auto* field=context->GetFocusElement()) field->Blur();
        SuppressGlobalMenuShortcuts(input);
        return;
    }
    if (auto* focus = context->GetFocusElement();
        input.startPressed && focus && focus->GetTagName() == "button") {
        const auto action = focus->GetAttribute<Rml::String>("data-action", "");
        // Song/chart rows are selection, not action buttons. Once selected,
        // Enter starts the active difficulty (also after keyboard navigation).
        // An explicit action button, such as Edit, still owns its activation.
        if (action=="song" || action=="chart") {
            const int song=focus->GetAttribute<int>("data-song",-1);
            const int chart=focus->GetAttribute<int>("data-chart",-1);
            if (song>=0) {
                if (action=="song" || currentUi_->selectedSong!=song)
                    currentUi_->SelectSong(song,*currentLibrary_);
                if (action=="chart" && chart>=0)
                    currentUi_->SelectChart(chart,*currentLibrary_);
                focusSelectedRow_=true;
            }
        } else {
            if (!pending_.playSelected && !pending_.editSelected &&
                pending_.viewResultIndex < 0 && !pending_.refresh &&
                !focus->HasAttribute("disabled")) focus->Click();
            SuppressGlobalMenuShortcuts(input);
            return;
        }
    }
    auto& ui = *currentUi_;
    const auto& library = *currentLibrary_;
    if (input.libraryTreeDelta || input.libraryChartDelta) {
        if (input.libraryTreeDelta) ui.MoveTree(input.libraryTreeDelta,library);
        if (input.libraryChartDelta) ui.MoveChart(input.libraryChartDelta,library);
        focusSelectedRow_=true;
    }

    // A pointer command already emitted by RmlUi owns this frame. Otherwise
    // resolve the configured library shortcuts.
    if (!pending_.playSelected && !pending_.editSelected &&
        pending_.viewResultIndex < 0 && !pending_.refresh) {
        if (input.refreshLibraryPressed) pending_.refresh=true;
        else if (ui.ReconcileFilteredSelection(library)) {
            if (input.openEditorPressed) pending_.editSelected=true;
            else if (input.startPressed) pending_.playSelected=true;
        }
    }
    input.startPressed = false;
    input.openEditorPressed = false;
    input.refreshLibraryPressed = false;
}

} // namespace locus::app

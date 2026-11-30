#pragma once
#include "app/confirmation_view.h"
#include "app/rml_ui_text.h"
#include "app/rml_modal_focus.h"
#include <RmlUi/Core/ElementDocument.h>
#include <string_view>

namespace locus::app {
// Keep range elements alive throughout a drag, including model updates.
class RmlTaikoTuning {
public:
    void Attach(Rml::ElementDocument* document) {
        document_=document;
        built_=false;
        syncing_=false;
    }
    void Sync(const ConfirmationView& view,const ConfirmationView& previous) {
        if (!document_) return;
        auto* form=document_->GetElementById("taiko-form");
        if (!form) return;
        syncing_=true;
        auto element=[this](const char* id){ return document_->GetElementById(id); };
        element("confirmation-panel")->SetClass("taiko",view.taiko.has_value());
        form->SetProperty("display",view.taiko ? "block" : "none");
        if (view.taiko) {
            if (!previous.taiko) form->SetScrollTop(0);
            const auto& options=*view.taiko;
            const bool weighted=options.style!=core::TaikoStyle::Classic;
            UpdateRmlText(element("taiko-style"),view.styleLabel);
            UpdateRmlText(element("taiko-grid"),view.gridLabel);
            UpdateRmlText(element("taiko-repeat"),view.repeatLabel);
            element("taiko-repeat-row")->SetProperty("display",weighted ? "flex" : "none");
            element("taiko-expand")->SetProperty("display",weighted ? "inline-block" : "none");
            UpdateRmlText(element("taiko-expand"),view.expanded ? "Hide weights" : "Adjust weights");
            auto* weights=element("taiko-weights");
            auto* focus=document_->GetContext()->GetFocusElement();
            if (RmlFocusWithin(weights,focus) && (!view.expanded ||
                !HasTaikoControl(options.style,focus->GetAttribute<int>("data-weight",-1))))
                element(weighted ? "taiko-expand" : "taiko-style")->Focus();
            if (!weighted && (focus==element("taiko-expand") || focus==element("taiko-repeat")))
                element("taiko-style")->Focus();
            weights->SetProperty("display",view.expanded ? "block" : "none");
            if (view.expanded) {
                if (!built_) Build(weights);
                const bool sameStyle=previous.taiko && previous.taiko->style==options.style && previous.expanded;
                for (const auto& control:kTaikoControls) {
                    const int i=static_cast<int>(control.key);
                    if (sameStyle && previous.taiko->weights.Percent(control.key)==options.weights.Percent(control.key)) continue;
                    auto* row=weights->GetElementById("weight-"+std::to_string(i));
                    const bool visible=HasTaikoControl(options.style,i);
                    row->SetProperty("display",visible ? "flex" : "none");
                    if (!visible) continue;
                    auto* slider=row->GetChild(1);
                    const int value=options.weights.Percent(control.key);
                    if (slider->GetAttribute<int>("value",-1)!=value)
                        slider->SetAttribute("value",value);
                    UpdateRmlText(row->GetChild(2),std::to_string(value)+"%");
                }
            }
        }
        syncing_=false;
    }
    std::optional<TaikoEdit> Change(Rml::Element* target,int value,const ConfirmationView& view) const {
        if (syncing_ || !target || !view.taiko || !view.expanded) return {};
        const int i=target->GetAttribute<int>("data-weight",-1);
        if (!HasTaikoControl(view.taiko->style,i)) return {};
        return TaikoEdit{TaikoEditKind::Weight,i,value};
    }
private:
    void Build(Rml::Element* parent) {
        std::string markup="<div class='meta weight-help'>100% is the default. Raise a gesture or accent to favour it. Raise a comfort or readability weight to avoid that strain.</div>";
        std::string_view group;
        for (const auto& control:kTaikoControls) {
            if (group!=control.group) {
                group=control.group;
                markup+="<div class='weight-group'>"+std::string(group)+"</div>";
            }
            const std::string index=std::to_string(static_cast<int>(control.key));
            markup+="<div class='weight-row' id='weight-"+index+"'><label for='slider-"+index+"'>"+
                control.label+"</label><input type='range' id='slider-"+index+"' data-weight='"+index+
                "' min='0' max='200' step='5' value='100'/><span>100%</span></div>";
        }
        parent->SetInnerRML(markup);
        built_=true;
    }
    Rml::ElementDocument* document_=nullptr;
    bool built_=false,syncing_=false;
};
}

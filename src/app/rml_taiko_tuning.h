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
        invalid_.fill(false);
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
            if (!previous.taiko) {
                form->SetScrollTop(0);
                invalid_.fill(false);
            }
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
                    if (sameStyle && previous.taiko->weights.Value(control.key)==options.weights.Value(control.key)) continue;
                    auto* row=weights->GetElementById("weight-"+std::to_string(i));
                    const bool visible=HasTaikoControl(options.style,i);
                    row->SetProperty("display",visible ? "flex" : "none");
                    if (!visible) continue;
                    auto* slider=row->GetChild(1);
                    const double value=options.weights.Value(control.key);
                    const int position=TaikoSliderPosition(control.key,value);
                    if (slider->GetAttribute<int>("value",-1)!=position)
                        slider->SetAttribute("value",position);
                    auto* field=row->GetChild(2);
                    if (!sameStyle || document_->GetContext()->GetFocusElement()!=field) {
                        invalid_[i]=false;
                        field->SetClass("invalid",false);
                        field->SetAttribute("value",FormatTaikoValue(value));
                    }
                }
            }
        }
        // A collapsed/hidden editor cannot keep an invalid pending text value.
        // On reopening, Sync restores the last accepted coefficient.
        if (!view.taiko || !view.expanded) invalid_.fill(false);
        syncing_=false;
    }
    bool CanApprove(const ConfirmationView& view) const {
        if (!document_ || !view.taiko || !view.expanded) return true;
        for (int i=0;i<core::TaikoWeights::count;++i) {
            if (!invalid_[i] || !HasTaikoControl(view.taiko->style,i)) continue;
            if (auto* field=document_->GetElementById("number-"+std::to_string(i))) {
                field->Focus();
                field->ScrollIntoView({Rml::ScrollAlignment::Nearest});
            }
            return false;
        }
        return true;
    }
    void ResetFields() {
        if (!document_ || !built_) return;
        syncing_=true;
        for (const auto& control:kTaikoControls) {
            const auto i=static_cast<int>(control.key);
            auto* field=document_->GetElementById("number-"+std::to_string(i));
            field->SetClass("invalid",false);
            field->SetAttribute("value",FormatTaikoValue(core::TaikoWeights::Default(control.key)));
        }
        invalid_.fill(false);
        syncing_=false;
    }
    std::optional<TaikoEdit> Change(Rml::Element* target,const std::string& value,const ConfirmationView& view) {
        if (syncing_ || !target || !view.taiko || !view.expanded) return {};
        const int i=target->GetAttribute<int>("data-weight",-1);
        if (!HasTaikoControl(view.taiko->style,i)) return {};
        const bool manual=target->HasAttribute("data-weight-text");
        const auto parsed=ParseTaikoValue(value,!manual);
        if (!manual && parsed && *parsed>TaikoSliderMax(kTaikoControls[i].key)/double(kTaikoSliderScale))
            return {};
        if (manual) invalid_[i]=!parsed;
        target->SetClass("invalid",!parsed);
        if (!parsed) return {};
        return TaikoEdit{TaikoEditKind::Weight,i,*parsed};
    }
private:
    void Build(Rml::Element* parent) {
        std::string markup="<div class='meta weight-help'>Sliders cover zero to twice each default. Numeric fields accept 0 to "+FormatTaikoValue(core::TaikoWeights::maxValue)+", including values beyond the slider. Each label shows its default. Raise musical preferences to favour them; raise strain costs to avoid them. Pattern frequency: 1.00 normal, smaller means rarer, larger means more frequent, zero forbids the event.</div>";
        std::string_view group;
        for (const auto& control:kTaikoControls) {
            if (group!=control.group) {
                group=control.group;
                markup+="<div class='weight-group'>"+std::string(group)+"</div>";
            }
            const std::string index=std::to_string(static_cast<int>(control.key));
            markup+="<div class='weight-row' id='weight-"+index+"'><label for='slider-"+index+"'>"+
                control.label+" ("+FormatTaikoValue(core::TaikoWeights::Default(control.key))+")</label><input type='range' id='slider-"+index+"' data-weight='"+index+
                "' min='0' max='"+std::to_string(TaikoSliderMax(control.key))+"' step='1' value='"+
                std::to_string(TaikoSliderPosition(control.key,core::TaikoWeights::Default(control.key)))+
                "'/><input type='text' class='weight-number' id='number-"+index+"' data-weight='"+index+
                "' data-weight-text='true' maxlength='24' value='"+FormatTaikoValue(core::TaikoWeights::Default(control.key))+"'/></div>";
        }
        parent->SetInnerRML(markup);
        built_=true;
    }
    Rml::ElementDocument* document_=nullptr;
    bool built_=false,syncing_=false;
    std::array<bool,core::TaikoWeights::count> invalid_{};
};
}

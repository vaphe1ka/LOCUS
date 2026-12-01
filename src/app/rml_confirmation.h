#pragma once
#include "app/confirmation_view.h"
#include "app/rml_modal_focus.h"
#include "app/rml_taiko_tuning.h"
#include <utility>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

namespace locus::app {

// A document declares the same confirmation template IDs. The component
// manages display, focus and typed choices without knowing any domain action.
class RmlConfirmation {
public:
    void Attach(Rml::ElementDocument* document) {
        document_ = document;
        tuning_.Attach(document);
        edit_.reset();
        view_ = {};
        choice_ = ConfirmationChoice::None;
        if (auto* layer = Element("confirmation-layer"))
            layer->SetProperty("display","none");
    }

    bool SamePrompt(const ConfirmationView& view) const noexcept {
        // A new prompt may replace an existing one without a hidden frame.
        // Notice/status updates do not invalidate a user's focus.
        return view.visible == view_.visible && (!view.visible ||
            (view.heading == view_.heading && (view.message == view_.message || (view.taiko && view_.taiko)) &&
             view.approveLabel == view_.approveLabel));
    }

    bool Sync(const ConfirmationView& view) {
        if (!document_ || view == view_) return false;
        if (!SamePrompt(view)) {
            edit_.reset();
            if (view.visible) document_->Focus();
            SetRmlModalVisibility(Element("confirmation-layer"),view.visible);
            choice_ = ConfirmationChoice::None;
        }
        if (view.taiko || view_.taiko) tuning_.Sync(view,view_);
        if (view.visible) {
            if (view.heading != view_.heading || !view_.visible)
                UpdateRmlText(Element("confirmation-heading"),view.heading);
            if (view.message != view_.message || !view_.visible)
                UpdateRmlText(Element("confirmation-message"),view.message);
            if (view.notice != view_.notice || !view_.visible)
                UpdateRmlText(Element("confirmation-notice"),view.notice);
            if (view.approveLabel != view_.approveLabel || !view_.visible)
                UpdateRmlText(Element("confirmation-approve"),view.approveLabel);
            if (view.saveLabel != view_.saveLabel || !view_.visible)
                UpdateRmlText(Element("confirmation-save"),view.saveLabel);
            if (view.cancelLabel != view_.cancelLabel || !view_.visible)
                UpdateRmlText(Element("confirmation-cancel"),view.cancelLabel);
            if (view.canApprove != view_.canApprove || !view_.visible) {
                auto* approve=Element("confirmation-approve");
                if (!view.canApprove && document_->GetContext()->GetFocusElement()==approve)
                    Element("confirmation-cancel")->Focus();
                approve->SetProperty("display",view.canApprove ? "inline-block" : "none");
            }
            if (view.canCancel!=view_.canCancel || !view_.visible)
                if (auto* cancel=Element("confirmation-cancel")) {
                    if (!view.canCancel && document_->GetContext()->GetFocusElement()==cancel)
                        document_->Focus();
                    cancel->SetProperty("display",view.canCancel?"inline-block":"none");
                }
            if (view.canSave != view_.canSave || !view_.visible)
                if (auto* save = Element("confirmation-save")) {
                    if (!view.canSave && document_->GetContext()->GetFocusElement()==save)
                        document_->Focus();
                    save->SetProperty("display",view.canSave ? "inline-block" : "none");
                }
        }
        view_ = view;
        return true;
    }

    bool Visible() const noexcept { return view_.visible; }
    Rml::Element* Panel() const { return Element("confirmation-panel"); }
    void FocusCancelIfOutside() const {
        if (!document_ || !Visible() || !view_.canCancel) return;
        FocusRmlModalControlIfOutside(Panel(),Element("confirmation-cancel"));
    }
    void Click(Rml::Element* target) {
        if (!Visible() || !RmlFocusWithin(Panel(),target)) return;
        while (target && target != Panel() && !target->HasAttribute("data-confirmation"))
            target = target->GetParentNode();
        if (!target || target->HasAttribute("disabled")) return;
        const auto action = target->GetAttribute<Rml::String>("data-confirmation","");
        if (view_.taiko) {
            if (action=="style") edit_=TaikoEdit{TaikoEditKind::Style};
            if (action=="grid") edit_=TaikoEdit{TaikoEditKind::Grid};
            if (action=="repeat" && !view_.repeatLabel.empty()) edit_=TaikoEdit{TaikoEditKind::Repeat};
            if (action=="expand" && view_.taiko->style!=core::TaikoStyle::Classic) edit_=TaikoEdit{TaikoEditKind::Expand};
            if (action=="reset") {
                tuning_.ResetFields();
                edit_=TaikoEdit{TaikoEditKind::Reset};
            }
        }
        const auto choice = ChooseConfirmation(view_,action=="save",action=="approve",action=="cancel");
        if (choice==ConfirmationChoice::Approve && !CanApprove()) return;
        if (choice != ConfirmationChoice::None) choice_ = choice;
    }
    // Keyboard accelerators share the same semantic controls as pointer
    // clicks; an edit already produced by the DOM has priority.
    void TaikoShortcuts(bool style, bool grid, bool repeat) {
        if (!document_ || !Visible() || !view_.taiko || edit_) return;
        const auto* focus = document_->GetContext()->GetFocusElement();
        if (focus && focus->HasAttribute("data-weight-text")) return;
        if (style) Click(Element("taiko-style"));
        else if (grid) Click(Element("taiko-grid"));
        else if (repeat) Click(Element("taiko-repeat"));
    }
    bool CanApprove() const { return tuning_.CanApprove(view_); }
    void Change(Rml::Element* target,const std::string& value) {
        if (auto edit=tuning_.Change(target,value,view_)) edit_=edit;
    }
    std::optional<TaikoEdit> TakeTaikoEdit() { return std::exchange(edit_,std::nullopt); }
    ConfirmationChoice TakeChoice() noexcept {
        const auto result = choice_;
        choice_ = ConfirmationChoice::None;
        return result;
    }
private:
    Rml::Element* Element(const char* id) const {
        return document_ ? document_->GetElementById(id) : nullptr;
    }
    Rml::ElementDocument* document_ = nullptr;
    ConfirmationView view_;
    RmlTaikoTuning tuning_;
    std::optional<TaikoEdit> edit_;
    ConfirmationChoice choice_ = ConfirmationChoice::None;
};
} // namespace locus::app

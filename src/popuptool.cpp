#include "newui/popuptool.h"

namespace newui {

    CalloutTool::CalloutTool(NativeWindowHandle ownerHwnd, NativeInstanceHandle instanceHandle, const newui::Rect& bounds, const std::string& name)
        : PopupTool(ownerHwnd, instanceHandle, bounds, name) {
    }

    CalloutTool::~CalloutTool() {
    }

    void CalloutTool::postCreate() {
        PopupTool::postCreate();

        if (underlay() == nullptr) {
            return;
        }

        calloutShape_ = new shapes::CalloutRoundRect();
        calloutShape_->style().fill().setColor(Color(1.0f, 1.0f, 1.0f, 1.0f));
        calloutShape_->style().fill().setKind(gfx::PaintKind::Color);
        calloutShape_->style().stroke().setColor(Color(0.78f, 0.78f, 0.78f, 1.0f));
        calloutShape_->style().stroke().setKind(gfx::PaintKind::Color);
        calloutShape_->style().stroke().setWidth(1.5f);
        underlay()->shapeLayer().addShape(calloutShape_);

        updateShapeLayout();
        present();
    }

    shapes::TailSide CalloutTool::tailSide() const {
        return calloutShape_->tailSide();
    }

    void CalloutTool::setTailSide(shapes::TailSide value) {
        calloutShape_->setTailSide(value);
        updateShapeLayout();
        present();
    }

    float CalloutTool::tailWidth() const {
        return calloutShape_->tailWidth();
    }

    void CalloutTool::setTailWidth(float value) {
        calloutShape_->setTailWidth(value);
        present();
    }

    float CalloutTool::tailHeight() const {
        return calloutShape_->tailHeight();
    }

    void CalloutTool::setTailHeight(float value) {
        calloutShape_->setTailHeight(value);
        updateShapeLayout();
        present();
    }

    float CalloutTool::tailPosition() const {
        return calloutShape_->tailPosition();
    }

    void CalloutTool::setTailPosition(float value) {
        calloutShape_->setTailPosition(value);
        present();
    }

    float CalloutTool::cornerRadius() const {
        return calloutShape_->radius();
    }

    void CalloutTool::setCornerRadius(float value) {
        calloutShape_->setRadius(value);
        present();
    }

    void CalloutTool::updateShapeLayout() {
        constexpr float kMargin = 2.0f;
        const Size sz = bounds().size();
        float tail = calloutShape_->tailHeight();

        float x = kMargin;
        float y = kMargin;
        float w = sz.width - kMargin * 2.0f;
        float h = sz.height - kMargin * 2.0f;

        switch (calloutShape_->tailSide()) {
            case shapes::TailSide::Top:    y += tail; h -= tail; break;
            case shapes::TailSide::Bottom: h -= tail; break;
            case shapes::TailSide::Left:   x += tail; w -= tail; break;
            case shapes::TailSide::Right:  w -= tail; break;
        }

        calloutShape_->setX(x);
        calloutShape_->setY(y);
        calloutShape_->setWidth(w);
        calloutShape_->setHeight(h);
    }

}

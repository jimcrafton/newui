// Raised views (View::setRaised(), view.h): a view that stays in its parent - owned by it, placed in its
// space, reached by the usual events - but is painted above the whole window and not clipped by its
// ancestors, so it can reach past the parent it sits in.
//
// The demo is a dock of document snapshots in a 32 px top bar, magnified like the macOS dock:
//   - DockStrip sits in the bar's layout and paints the snapshots at rest.
//   - DockLens is its child, raised and layout-ignored. While the pointer is over the strip it paints the
//     magnified snapshots (a cosine falloff around the pointer, neighbours pushed aside, growing down out
//     of the bar), the name and saved time of the one under the pointer, and a preview that springs open
//     to at most 256 x 256 below it. All of that lies over the content below the bar, and clicks there
//     reach the lens.
//   - DockLens::hitsAt() keeps only what it draws: a point between the magnified snapshots and the preview
//     falls through to the content beneath (the button under the dock), and the lens closes as the
//     pointer leaves.
// Click a snapshot to "open" it (printed and shown in the status line).

#include "newui/newui.h"
#include "newui/application.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/layout.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/subview.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

namespace {

struct Document {
    std::string name;
    std::string saved;
    float aspect;          // width / height of the page
    std::uint32_t paper;
    std::uint32_t ink;
    bool unsaved;
};

const std::vector<Document> kDocuments = {
    { "Night sky.curvy", "saved 2 minutes ago", 1.5f, 0xFF1B2A49u, 0xFFFFD166u, false },
    { "Logo draft.curvy", "saved 1 hour ago", 1.0f, 0xFFF4F1EAu, 0xFFE63946u, true },
    { "Poster A3.curvy", "saved yesterday", 0.707f, 0xFFFFFFFFu, 0xFF2A9D8Fu, false },
    { "Storyboard.curvy", "saved 3 days ago", 1.78f, 0xFFE9EDF2u, 0xFF3A86FFu, false },
    { "Icons.curvy", "saved last week", 1.0f, 0xFF2B2D42u, 0xFF8ECAE6u, false },
    { "Map study.curvy", "saved in March", 1.33f, 0xFFDDE5B6u, 0xFF6A994Eu, false },
};

constexpr float kBarHeight = 32.0f;
constexpr float kTileWidth = 44.0f;
constexpr float kTileHeight = 28.0f;
constexpr float kGap = 6.0f;
constexpr float kPad = 4.0f;
constexpr float kTileTop = (kBarHeight - kTileHeight) / 2.0f;
constexpr float kMaxScale = 2.0f;
constexpr float kRadius = 110.0f;       // beyond this distance from the pointer a snapshot stays at rest size
constexpr float kPreviewSide = 256.0f;  // the preview's longest side, fully open
constexpr float kCaption = 40.0f;       // the name and saved time under the preview
constexpr float kSpread = 200.0f;       // how far the magnified row and the preview card may reach past the strip on each side
constexpr int kCurrent = 0;

float stripWidth() {
    const float n = float(kDocuments.size());
    return 2.0f * kPad + n * kTileWidth + (n - 1.0f) * kGap;
}

float restCenter(std::size_t i) {
    return kPad + float(i) * (kTileWidth + kGap) + kTileWidth / 2.0f;
}

// 1 at rest, kMaxScale under the pointer, falling off as a quarter cosine out to kRadius.
float magnification(float distance) {
    if (distance >= kRadius) {
        return 1.0f;
    }
    return 1.0f + (kMaxScale - 1.0f) * std::cos(distance / kRadius * 1.5707963f);
}

// The snapshots' rectangles in strip space, `amount` of the way (0 to 1) from rest to fully magnified around
// pointerX. Scales come from the rest positions, so the row does not chase its own growth; the row widens
// about the pointer, so the snapshot under it stays under it.
std::vector<newui::Rect> tileRects(float pointerX, float amount) {
    std::vector<float> widths;
    float total = 0.0f;
    for (std::size_t i = 0; i < kDocuments.size(); ++i) {
        const float scale = 1.0f + amount * (magnification(std::fabs(pointerX - restCenter(i))) - 1.0f);
        widths.push_back(kTileWidth * scale);
        total += kTileWidth * scale;
    }
    total += kGap * float(kDocuments.size() - 1);
    const float restTotal = stripWidth() - 2.0f * kPad;
    const float along = std::clamp((pointerX - kPad) / restTotal, 0.0f, 1.0f);
    float x = kPad - (total - restTotal) * along;
    std::vector<newui::Rect> rects;
    for (float width : widths) {
        rects.emplace_back(x, kTileTop, width, width * (kTileHeight / kTileWidth));
        x += width + kGap;
    }
    return rects;
}

// The page, filled into `r` (cropped to keep its aspect): paper, a sun and a block of ink.
void paintSnapshot(BLContext& ctx, const newui::Rect& r, const Document& doc, bool crop) {
    newui::Rect page = r;
    if (!crop) {
        if (r.width() / r.height() > doc.aspect) {
            const float w = r.height() * doc.aspect;
            page = newui::Rect(r.left() + (r.width() - w) / 2.0f, r.top(), w, r.height());
        } else {
            const float h = r.width() / doc.aspect;
            page = newui::Rect(r.left(), r.top() + (r.height() - h) / 2.0f, r.width(), h);
        }
    }
    ctx.save();
    ctx.clip_to_rect(BLRect(r.left(), r.top(), r.width(), r.height()));
    ctx.set_fill_style(BLRgba32(doc.paper));
    ctx.fill_rect(BLRect(page.left(), page.top(), page.width(), page.height()));
    ctx.set_fill_style(BLRgba32(doc.ink));
    const float s = std::min(page.width(), page.height());
    ctx.fill_circle(BLCircle(page.left() + page.width() * 0.3f, page.top() + page.height() * 0.35f, s * 0.18f));
    ctx.fill_rect(BLRect(page.left() + page.width() * 0.5f, page.top() + page.height() * 0.55f, page.width() * 0.38f, page.height() * 0.3f));
    ctx.restore();
}

void outline(BLContext& ctx, const newui::Rect& r, std::uint32_t color, float width) {
    ctx.set_stroke_style(BLRgba32(color));
    ctx.set_stroke_width(width);
    ctx.stroke_rect(BLRect(r.left() + width / 2.0f, r.top() + width / 2.0f, r.width() - width, r.height() - width));
}

void paintTile(BLContext& ctx, const newui::Rect& r, std::size_t i, bool hovered) {
    paintSnapshot(ctx, r, kDocuments[i], true);
    if (i == kCurrent) {
        outline(ctx, r, 0xFFFFB454u, 2.0f);
    } else {
        outline(ctx, r, hovered ? 0xFFA0A0A0u : 0xFF3A3A3Au, 1.0f);
    }
    if (kDocuments[i].unsaved) {
        ctx.set_fill_style(BLRgba32(0xFFFFB454u));
        ctx.fill_circle(BLCircle(r.right() - 4.0f, r.top() + 4.0f, 2.5f));
    }
}

// A value springing toward its target, with a little overshoot: the dock's bounce.
struct Spring {
    float value = 0.0f;
    float velocity = 0.0f;
    float target = 0.0f;

    // False once it has settled on the target.
    bool step() {
        velocity += (target - value) * 0.22f;
        velocity *= 0.62f;
        value += velocity;
        if (std::fabs(target - value) < 0.002f && std::fabs(velocity) < 0.002f) {
            value = target;
            velocity = 0.0f;
            return false;
        }
        return true;
    }
};

// The magnified dock, the hovered snapshot's caption and its preview. Raised and layout-ignored, a child of
// DockStrip; its bounds reach kSpread past the strip on each side and far below the bar, and hitsAt() keeps
// only what it draws.
class DockLens : public newui::SubView {
public:
    DockLens() {
        setName("dockLens");
        setRaised(true);
        setLayoutIgnored(true);
        // Room for the tallest magnified snapshot and, below it, the full preview card while the spring overshoots.
        const float tallest = kTileTop + kTileHeight * kMaxScale + 8.0f;
        setBounds(newui::Rect(-kSpread, 0.0f, stripWidth() + 2.0f * kSpread, tallest + (kPreviewSide + 12.0f + kCaption) * 1.2f));
        name_ = new newui::Label();
        name_->setTextColor(BLRgba32(0xFFF0F0F0u));
        addChild(name_);
        saved_ = new newui::Label();
        saved_->setTextColor(BLRgba32(0xFFA0A0A0u));
        addChild(saved_);
        onMouseMove.add(this, &DockLens::handleMove);
        onMouseEntered.add(this, &DockLens::handleMove);
        onMouseLeft.add(this, &DockLens::handleLeft);
        onMouseDown.add(this, &DockLens::handleDown);
    }

    // A snapshot was clicked: its index.
    newui::Delegate<DockLens, int> onChosen;

    // Fires onChosen for the snapshot at stripX in the row as it is drawn now; nothing between snapshots.
    void chooseAt(float stripX) {
        const int index = indexAt(stripX);
        if (index >= 0) {
            onChosen(*this, index);
        }
    }

    // The pointer came over the strip at stripX.
    void open(float stripX) {
        pointerX_ = stripX;
        hovered_ = indexAt(stripX);
        setVisible(true);
        magnify_.target = 1.0f;
        preview_.value = 0.0f;
        preview_.target = hovered_ >= 0 ? 1.0f : 0.0f;
        animate();
    }

    bool hitsAt(const newui::Point& local) const override {
        const newui::Point pt(local.x - kSpread, local.y);
        const auto rects = tileRects(pointerX_, magnify_.value);
        if (pt.y < kBarHeight && pt.x >= rects.front().left() && pt.x <= rects.back().right()) {
            return true;
        }
        for (const newui::Rect& r : rects) {
            if (r.contains(pt)) {
                return true;
            }
        }
        return preview_.value > 0.2f && previewCard(rects).contains(pt);
    }

    void paint(BLContext& ctx) override {
        ctx.save();
        ctx.translate(kSpread, 0.0);
        const auto rects = tileRects(pointerX_, magnify_.value);
        if (hovered_ >= 0 && preview_.value > 0.01f) {
            const newui::Rect card = previewCard(rects);
            ctx.set_fill_style(BLRgba32(0xF0252525u));
            ctx.fill_round_rect(BLRoundRect(card.left(), card.top(), card.width(), card.height(), 6.0));
            outline(ctx, card, 0xFF5A5A5Au, 1.0f);
            paintSnapshot(ctx, previewPage(card), kDocuments[std::size_t(hovered_)], false);
        }
        for (std::size_t i = 0; i < rects.size(); ++i) {
            paintTile(ctx, rects[i], i, int(i) == hovered_);
        }
        ctx.restore();
    }

protected:
    void beforeDestruction() override {
        newui::RunLoop::current().cancelPosts(this);
        timer_ = newui::RunLoop::kInvalidTimerHandle;
        newui::SubView::beforeDestruction();
    }

private:
    int indexAt(float stripX) const {
        const auto rects = tileRects(pointerX_, magnify_.value);
        for (std::size_t i = 0; i < rects.size(); ++i) {
            if (stripX >= rects[i].left() - kGap / 2.0f && stripX <= rects[i].right() + kGap / 2.0f) {
                return int(i);
            }
        }
        return -1;
    }

    // The preview's full size for the hovered page: its longest side kPreviewSide.
    newui::Size previewSize() const {
        const float aspect = kDocuments[std::size_t(hovered_)].aspect;
        return aspect >= 1.0f ? newui::Size(kPreviewSide, kPreviewSide / aspect) : newui::Size(kPreviewSide * aspect, kPreviewSide);
    }

    // The card under the hovered snapshot, scaled by how far the preview has sprung open (strip space).
    newui::Rect previewCard(const std::vector<newui::Rect>& rects) const {
        if (hovered_ < 0) {
            return newui::Rect();
        }
        const float open = std::max(preview_.value, 0.0f);
        const newui::Size full = previewSize();
        const float w = (full.width + 12.0f) * open;
        const float h = (full.height + 12.0f + kCaption) * open;
        const newui::Rect& tile = rects[std::size_t(hovered_)];
        return newui::Rect(tile.left() + tile.width() / 2.0f - w / 2.0f, tile.bottom() + 8.0f, w, h);
    }

    newui::Rect previewPage(const newui::Rect& card) const {
        return newui::Rect(card.left() + 6.0f * preview_.value, card.top() + 6.0f * preview_.value,
                           card.width() - 12.0f * preview_.value, card.height() - (12.0f + kCaption) * preview_.value);
    }

    // The caption labels follow the card; shown once it is nearly open.
    void placeCaption() {
        const bool shown = hovered_ >= 0 && preview_.value > 0.85f;
        name_->setVisible(shown);
        saved_->setVisible(shown);
        if (!shown) {
            return;
        }
        const Document& doc = kDocuments[std::size_t(hovered_)];
        name_->setText(doc.name);
        saved_->setText(doc.saved);
        const newui::Rect card = previewCard(tileRects(pointerX_, magnify_.value));
        const float left = card.left() + kSpread + 8.0f;
        const float top = card.bottom() - kCaption;
        name_->setBounds(newui::Rect(left, top, card.width() - 16.0f, 18.0f));
        saved_->setBounds(newui::Rect(left, top + 18.0f, card.width() - 16.0f, 18.0f));
    }

    newui::SyncReturn handleMove(newui::View&, const newui::Point& pt, std::uint32_t, std::uint32_t) {
        pointerX_ = pt.x - kSpread;
        magnify_.target = 1.0f;
        if (pt.y <= kBarHeight + kTileHeight * kMaxScale) {
            const int index = indexAt(pointerX_);
            if (index != hovered_ && index >= 0) {
                hovered_ = index;
                preview_.value = 0.2f;
                preview_.velocity = 0.0f;
                preview_.target = 1.0f;
            }
        }
        animate();
        return newui::SyncReturn::Handled;
    }

    newui::SyncReturn handleLeft(newui::View&, const newui::Point&, std::uint32_t, std::uint32_t) {
        magnify_.target = 0.0f;
        preview_.target = 0.0f;
        animate();
        return newui::SyncReturn::Handled;
    }

    newui::SyncReturn handleDown(newui::View&, const newui::Point& pt, std::uint32_t, std::uint32_t) {
        chooseAt(pt.x - kSpread);
        return newui::SyncReturn::Handled;
    }

    void animate() {
        redraw();
        if (timer_ != newui::RunLoop::kInvalidTimerHandle) {
            return;
        }
        timer_ = newui::RunLoop::current().postDelayed(this, std::chrono::milliseconds(16), [this]() { return tick(); });
    }

    // True when everything has settled (the timer stops).
    bool tick() {
        redraw();
        const bool moving = magnify_.step() | preview_.step();
        placeCaption();
        redraw();
        if (moving) {
            return false;
        }
        timer_ = newui::RunLoop::kInvalidTimerHandle;
        if (magnify_.value == 0.0f) {
            hovered_ = -1;
            setVisible(false);
            if (newui::View* strip = parent()) {
                strip->redraw();
            }
        }
        return true;
    }

    float pointerX_ = 0.0f;
    int hovered_ = -1;
    Spring magnify_;
    Spring preview_;
    newui::RunLoop::TimerHandle timer_ = newui::RunLoop::kInvalidTimerHandle;
    newui::Label* name_ = nullptr;    // owned by this
    newui::Label* saved_ = nullptr;   // owned by this
};

// The snapshots at rest, in the bar's layout. The pointer coming over it opens the lens.
class DockStrip : public newui::SubView {
public:
    DockStrip() {
        setName("dockStrip");
        setVisible(true);
        setDesiredSize(newui::Size(stripWidth(), kBarHeight));
        lens_ = new DockLens();
        addChild(lens_);
        onMouseEntered.add(this, &DockStrip::handleEntered);
        onMouseMove.add(this, &DockStrip::handleEntered);
        onMouseDown.add(this, &DockStrip::handleDown);
    }

    DockLens& lens() { return *lens_; }

    void paint(BLContext& ctx) override {
        if (lens_->isVisible()) {
            return;
        }
        const auto rects = tileRects(0.0f, 0.0f);
        for (std::size_t i = 0; i < rects.size(); ++i) {
            paintTile(ctx, rects[i], i, false);
        }
    }

private:
    newui::SyncReturn handleEntered(newui::View&, const newui::Point& pt, std::uint32_t, std::uint32_t) {
        if (!lens_->isVisible()) {
            lens_->open(pt.x);
            redraw();
        }
        return newui::SyncReturn::Handled;
    }

    // Only while the lens is closed: the snapshots are at rest.
    newui::SyncReturn handleDown(newui::View&, const newui::Point& pt, std::uint32_t, std::uint32_t) {
        lens_->chooseAt(pt.x);
        return newui::SyncReturn::Handled;
    }

    DockLens* lens_ = nullptr;   // owned by this
};

newui::SubView* panel(std::uint32_t color) {
    auto* view = new newui::SubView();
    view->setVisible(true);
    view->style().setBackgroundColor(newui::Color(BLRgba32(color)));
    return view;
}

newui::Label* g_status = nullptr;

newui::SyncReturn documentChosen(DockLens&, int index) {
    const std::string text = "Opened " + kDocuments[std::size_t(index)].name;
    std::printf("%s\n", text.c_str());
    g_status->setText(text);
    return newui::SyncReturn::Handled;
}

newui::SyncReturn underClicked(newui::Control&) {
    std::printf("The button under the dock was clicked\n");
    g_status->setText("The button under the dock was clicked: the point fell through the lens");
    return newui::SyncReturn::Handled;
}

newui::SyncReturn frameClosed(newui::Frame&) {
    return newui::SyncReturn::Handled;
}

}

int main() {
    std::printf("newui %s - raised views example\n", newui::version());
    std::printf("Move over the dock in the top bar: the snapshots magnify down over the content and a preview springs open.\n");
    std::printf("Click a snapshot to open it; the button below the dock still takes clicks between the snapshots.\n");

    newui::Frame frame;
    newui::Application& app = newui::Application::instance();
    app.setName("raised1");
    app.setFrame(&frame);
    frame.setTitle("Raised views");
    frame.setBounds(newui::Rect(80, 80, 900, 600));
    frame.onClosed += frameClosed;

    newui::RootView& root = frame.rootView();
    root.style().setBackgroundColor(newui::Color(BLRgba32(0xFF1E1E1Eu)));
    root.setLayout(std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical));

    auto* bar = panel(0xFF2A2A2Au);
    bar->setName("topBar");
    bar->setDesiredSize(newui::Size(0.0f, kBarHeight));
    auto barLayout = std::make_unique<newui::FlexLayout>(newui::Orientation::Horizontal);
    barLayout->setCrossAxisAlignment(newui::CrossAxisAlignment::Stretch);
    barLayout->setSpacing(12.0f);
    barLayout->setPadding(0.0f);
    bar->setLayout(std::move(barLayout));
    root.addChild(bar);

    auto* title = new newui::Label();
    title->setText("  raised1");
    title->setTextColor(BLRgba32(0xFFA0A0A0u));
    title->setVisible(true);
    title->setDesiredSize(newui::Size(90.0f, kBarHeight));
    bar->addChild(title);

    auto* strip = new DockStrip();
    bar->addChild(strip);
    strip->lens().onChosen += documentChosen;

    auto* rest = panel(0xFF2A2A2Au);
    rest->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
    bar->addChild(rest);

    auto* content = panel(0xFF232323u);
    content->setName("content");
    content->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
    root.addChild(content);

    auto* under = new newui::Button();
    under->setText("Under the dock");
    under->setVisible(true);
    under->setBounds(newui::Rect(140.0f, 50.0f, 160.0f, 28.0f));
    under->onClick += underClicked;
    content->addChild(under);

    g_status = new newui::Label();
    g_status->setText("Move over the dock in the top bar.");
    g_status->setTextColor(BLRgba32(0xFFD0D0D0u));
    g_status->setVisible(true);
    g_status->setBounds(newui::Rect(16.0f, 420.0f, 860.0f, 22.0f));
    content->addChild(g_status);

    app.run();
    return 0;
}

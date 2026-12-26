#include <Geode/Geode.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CCMouseDispatcher.hpp>
#include <Geode/utils/Keyboard.hpp>
#include <algorithm>
#include <cmath>

using namespace geode::prelude;

namespace {
    constexpr float MAX_ZOOM = 50.f;
    constexpr float ZOOM_STEP = 1.2f;   // per scroll notch

    constexpr float SMOOTHNESS = 15.f;  // higher = snappier

    float s_zoom = 1.f;     // what is on screen now
    float s_target = 1.f;   // where the zoom is heading
    CCPoint s_anchor;       // screen point being zoomed toward
    bool s_dragging = false;
    CCPoint s_lastMouse;
    CCPoint s_originalPos;
    float s_originalScale = 1.f;

    PauseLayer* pauseMenu() {
        auto scene = CCScene::get();
        return scene ? scene->getChildByType<PauseLayer>(0) : nullptr;
    }

    // Keep the zoomed level covering the whole screen (no black edges)
    void clampToScreen(PlayLayer* pl) {
        auto win = CCDirector::get()->getWinSize();
        auto low = pl->convertToWorldSpace({0.f, 0.f});
        auto high = pl->convertToWorldSpace({win.width, win.height});
        CCPoint fix{0.f, 0.f};
        if (low.x > 0.f) fix.x = -low.x;
        else if (high.x < win.width) fix.x = win.width - high.x;
        if (low.y > 0.f) fix.y = -low.y;
        else if (high.y < win.height) fix.y = win.height - high.y;
        pl->setPosition(pl->getPosition() + fix);
    }

    void resetZoom() {
        s_dragging = false;
        s_target = 1.f;
        if (s_zoom == 1.f) return;
        s_zoom = 1.f;
        if (auto pl = PlayLayer::get()) {
            pl->setScale(s_originalScale);
            pl->setPosition(s_originalPos);
        }
        if (auto menu = pauseMenu()) menu->setVisible(true);
    }

    bool onScroll(double amount) {
        auto pl = PlayLayer::get();
        auto menu = pauseMenu();
        log::info("scroll {} (level: {}, pause menu: {})", amount, pl != nullptr, menu != nullptr);
        if (!pl || !menu || amount == 0.0) return ListenerResult::Propagate;

        // Don't steal scrolling from popups (options, etc.)
        if (s_zoom == 1.f) {
            if (CCScene::get()->getChildByType<FLAlertLayer>(0)) return ListenerResult::Propagate;
            if (amount < 0.0) return ListenerResult::Propagate;
        }

        // Trackpads send many small values, mouse wheels send big ones
        float notches = std::clamp(static_cast<float>(amount), -1.f, 1.f);
        float target = std::clamp(s_target * std::pow(ZOOM_STEP, notches), 1.f, MAX_ZOOM);

        if (s_zoom == 1.f) {
            s_originalPos = pl->getPosition();
            s_originalScale = pl->getScale();
            menu->setVisible(false);
            s_zoom = 1.0001f; // marks the zoom as active
        }
        s_target = target;
        s_anchor = getMousePos();
        return ListenerResult::Stop;
    }

    // Runs every frame, easing the zoom toward its target
    void stepZoom(float dt) {
        if (s_zoom == 1.f || s_zoom == s_target) return;
        auto pl = PlayLayer::get();
        if (!pl) return;

        float blend = 1.f - std::exp(-SMOOTHNESS * dt);
        float zoom = s_zoom + (s_target - s_zoom) * blend;
        if (std::abs(s_target - zoom) < 0.001f * s_target) zoom = s_target;

        if (zoom <= 1.001f && s_target <= 1.001f) {
            resetZoom();
            return;
        }
        s_zoom = zoom;

        // Zoom toward the cursor: the point under it stays put
        auto local = pl->convertToNodeSpace(s_anchor);
        pl->setScale(s_originalScale * s_zoom);
        pl->setPosition(pl->getPosition() + (s_anchor - pl->convertToWorldSpace(local)));
        clampToScreen(pl);
    }
}

$on_mod(Loaded) {
    // Left-drag to pan while zoomed
    MouseInputEvent().listen([](MouseInputData& data) {
        if (data.button != MouseInputData::Button::Left) return ListenerResult::Propagate;
        if (data.action == MouseInputData::Action::Release) {
            s_dragging = false;
            return ListenerResult::Propagate;
        }
        if (s_zoom == 1.f || !pauseMenu()) return ListenerResult::Propagate;
        s_dragging = true;
        s_lastMouse = getMousePos();
        return ListenerResult::Stop;
    }).leak();

    MouseMoveEvent().listen([](int32_t, int32_t) {
        auto pl = PlayLayer::get();
        if (s_dragging && pl) {
            auto mouse = getMousePos();
            pl->setPosition(pl->getPosition() + (mouse - s_lastMouse));
            s_lastMouse = mouse;
            clampToScreen(pl);
        }
        return ListenerResult::Propagate;
    }).leak();
}

// Undo the zoom whenever the level resumes, restarts, or closes
class $modify(PauseZoomPlayLayer, PlayLayer) {
    void resume() {
        resetZoom();
        PlayLayer::resume();
    }
    void resetLevel() {
        resetZoom();
        PlayLayer::resetLevel();
    }
    void onQuit() {
        resetZoom();
        PlayLayer::onQuit();
    }
    void onExit() {
        resetZoom();
        PlayLayer::onExit();
    }
};

// Catch the scroll wheel where the game itself handles it
class $modify(PauseZoomScroll, CCMouseDispatcher) {
    bool dispatchScrollMSG(float y, float x) {
        // the game reports scrolling up as a negative value
        if (onScroll(-y)) return true;
        return CCMouseDispatcher::dispatchScrollMSG(y, x);
    }
};

// Called once per rendered frame, even while the level is paused
class $modify(PauseZoomFrame, CCScheduler) {
    void update(float dt) {
        CCScheduler::update(dt);
        stepZoom(dt);
    }
};

#include "FloatingButton.hpp"
#include "Panel.hpp"

#include <Geode/cocos/touch_dispatcher/CCTouchDispatcher.h>
#include <Geode/loader/Mod.hpp>
#include <Geode/ui/OverlayManager.hpp>
#include <Geode/utils/cocos.hpp>

#include <algorithm>

using namespace geode::prelude;

namespace sp {
    namespace {
        constexpr float kSize = 38.f;
        constexpr float kDragThreshold = 8.f;
        // Above GD menus (-128), text inputs (-500) and stacked popups; only touches that start on the
        // button itself are claimed.
        constexpr int kTouchPriority = -1000;

        geode::Ref<FloatingButton> s_button;
    }

    FloatingButton* FloatingButton::create() {
        auto ret = new FloatingButton();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    void FloatingButton::install() {
        // After a texture reload Geode empties the overlay, so a button without a parent is stale.
        if (s_button && s_button->getParent()) {
            refreshVisibility();
            return;
        }
        s_button = nullptr;
        auto button = FloatingButton::create();
        if (!button) return;
        button->setID("floating-button"_spr);
        OverlayManager::get()->addChild(button, 50);
        s_button = button;
        refreshVisibility();
    }

    void FloatingButton::refreshVisibility() {
        if (!s_button) return;
        bool show = Mod::get()->getSettingValue<bool>("show-sp-button") && !Panel::isOpen();
        s_button->setVisible(show);
    }

    void FloatingButton::refreshLook() {
        if (s_button) s_button->applyLook();
    }

    bool FloatingButton::init() {
        if (!CCLayer::init()) return false;

        this->ignoreAnchorPointForPosition(false);
        this->setAnchorPoint(ccp(.5f, .5f));
        this->setContentSize(CCSize(kSize, kSize));

        m_bg = NineSlice::create("square02b_001.png");
        m_bg->setContentSize(CCSize(kSize, kSize));
        m_bg->setPosition(ccp(kSize / 2.f, kSize / 2.f));
        this->addChild(m_bg);

        m_label = geode::Label::create("SP", "bigFont.fnt");
        m_label->setScale(.55f);
        m_label->setPosition(ccp(kSize / 2.f, kSize / 2.f + 1.f));
        this->addChild(m_label, 1);

        this->setTouchEnabled(true);
        this->applyLook();
        this->loadPosition();
        return true;
    }

    void FloatingButton::onEnter() {
        CCLayer::onEnter();
        this->clampToScreen();
    }

    void FloatingButton::onExit() {
        CCLayer::onExit();
    }

    void FloatingButton::registerWithTouchDispatcher() {
        CCTouchDispatcher::get()->addTargetedDelegate(this, kTouchPriority, true);
    }

    void FloatingButton::applyLook() {
        auto accent = Mod::get()->getSettingValue<ccColor3B>("panel-accent-color");
        auto bg = Mod::get()->getSettingValue<ccColor4B>("panel-bg-color");
        auto opacity = static_cast<GLubyte>(std::clamp<int64_t>(Mod::get()->getSettingValue<int64_t>("sp-button-opacity"), 40, 255));

        m_bg->setColor(ccc3(bg.r, bg.g, bg.b));
        m_bg->setOpacity(opacity);
        m_label->setColor(accent);
        m_label->setOpacity(opacity);

        m_baseScale = static_cast<float>(std::clamp(Mod::get()->getSettingValue<double>("sp-button-scale"), .5, 2.0));
        this->setScale(m_baseScale);
        if (this->getParent()) this->clampToScreen();
    }

    void FloatingButton::loadPosition() {
        auto win = CCDirector::get()->getWinSize();
        // Stored as fractions of the screen so it survives resolution / aspect changes.
        float fx = static_cast<float>(Mod::get()->getSavedValue<double>("button-x", .92));
        float fy = static_cast<float>(Mod::get()->getSavedValue<double>("button-y", .62));
        this->setPosition(ccp(fx * win.width, fy * win.height));
        this->clampToScreen();
    }

    void FloatingButton::savePosition() {
        auto win = CCDirector::get()->getWinSize();
        if (win.width <= 0.f || win.height <= 0.f) return;
        auto pos = this->getPosition();
        Mod::get()->setSavedValue<double>("button-x", pos.x / win.width);
        Mod::get()->setSavedValue<double>("button-y", pos.y / win.height);
    }

    void FloatingButton::clampToScreen() {
        auto win = CCDirector::get()->getWinSize();
        float half = kSize * m_baseScale / 2.f + 2.f;
        auto pos = this->getPosition();
        pos.x = std::clamp(pos.x, half, std::max(half, win.width - half));
        pos.y = std::clamp(pos.y, half, std::max(half, win.height - half));
        this->setPosition(pos);
    }

    bool FloatingButton::ccTouchBegan(CCTouch* touch, CCEvent*) {
        if (!this->isVisible()) return false;
        for (auto node = this->getParent(); node; node = node->getParent()) {
            if (!node->isVisible()) return false;
        }
        auto local = this->convertTouchToNodeSpace(touch);
        float pad = 6.f;
        if (local.x < -pad || local.y < -pad || local.x > kSize + pad || local.y > kSize + pad) {
            return false;
        }
        m_tracking = true;
        m_moved = false;
        m_touchStart = touch->getLocation();
        m_nodeStart = this->getPosition();
        this->setScale(m_baseScale * 1.12f);
        return true;
    }

    void FloatingButton::ccTouchMoved(CCTouch* touch, CCEvent*) {
        if (!m_tracking) return;
        auto delta = touch->getLocation() - m_touchStart;
        if (!m_moved && (std::abs(delta.x) > kDragThreshold || std::abs(delta.y) > kDragThreshold)) {
            m_moved = true;
        }
        if (m_moved) {
            this->setPosition(m_nodeStart + delta);
            this->clampToScreen();
        }
    }

    void FloatingButton::ccTouchEnded(CCTouch*, CCEvent*) {
        if (!m_tracking) return;
        m_tracking = false;
        this->setScale(m_baseScale);
        if (m_moved) {
            this->savePosition();
        }
        else {
            Panel::toggle();
        }
    }

    void FloatingButton::ccTouchCancelled(CCTouch*, CCEvent*) {
        if (!m_tracking) return;
        m_tracking = false;
        this->setScale(m_baseScale);
        if (m_moved) this->savePosition();
    }
}

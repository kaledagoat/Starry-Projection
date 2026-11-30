#include "Panel.hpp"
#include "Assist.hpp"
#include "FloatingButton.hpp"
#include "Log.hpp"
#include "Physics.hpp"
#include "Stages.hpp"
#include "Terminal.hpp"

#include <Geode/binding/ButtonSprite.hpp>
#include <Geode/binding/CCMenuItemSpriteExtra.hpp>
#include <Geode/binding/PauseLayer.hpp>
#include <Geode/binding/PlayLayer.hpp>
#include <Geode/loader/Loader.hpp>
#include <Geode/loader/Mod.hpp>
#include <Geode/ui/GeodeUI.hpp>
#include <Geode/ui/Layout.hpp>
#include <Geode/utils/cocos.hpp>
#include <Geode/utils/general.hpp>

#include <algorithm>

using namespace geode::prelude;

namespace sp {
    namespace {
        Panel* s_open = nullptr;
        constexpr float kWidth = 380.f;
        constexpr float kLineHeight = 11.f;

        ccColor3B settingRGB(char const* key) {
            return Mod::get()->getSettingValue<ccColor3B>(key);
        }
        ccColor4B settingRGBA(char const* key) {
            return Mod::get()->getSettingValue<ccColor4B>(key);
        }

        ccColor3B levelColor(LogLevel level, ccColor3B text, ccColor3B accent) {
            switch (level) {
                case LogLevel::Assist: return accent;
                case LogLevel::Warn: return ccc3(255, 170, 70);
                case LogLevel::Debug: return ccc3(150, 155, 170);
                default: return text;
            }
        }

        geode::Label* makeLabel(char const* font, float scale) {
            auto label = geode::Label::create("", font);
            label->setScale(scale);
            return label;
        }

        CCMenuItemSpriteExtra* makeButton(char const* text, geode::Function<void(CCMenuItemSpriteExtra*)> cb) {
            auto spr = ButtonSprite::create(text, "bigFont.fnt", "GJ_button_04.png", .6f);
            spr->setScale(.75f);
            return CCMenuItemExt::createSpriteExtra(spr, std::move(cb));
        }
    }

    Panel* Panel::create() {
        auto ret = new Panel();
        if (ret->init()) {
            ret->autorelease();
            return ret;
        }
        delete ret;
        return nullptr;
    }

    bool Panel::isOpen() {
        return s_open != nullptr;
    }

    void Panel::toggle() {
        if (s_open) {
            s_open->onClose(nullptr);
        }
        else {
            Panel::open();
        }
    }

    void Panel::open() {
        if (s_open) return;
        auto panel = Panel::create();
        if (!panel) return;

        if (auto play = PlayLayer::get()) {
            bool canPause = !play->m_isPaused && !play->m_hasCompletedLevel && !play->m_playerDied;
            if (canPause && Mod::get()->getSettingValue<bool>("pause-on-open")) {
                play->pauseGame(false);
                panel->m_pausedGame = true;
            }
        }
        panel->show();
    }

    Panel::~Panel() {
        if (s_open == this) s_open = nullptr;
        FloatingButton::refreshVisibility();
    }

    bool Panel::init() {
        int lines = static_cast<int>(std::clamp<int64_t>(Mod::get()->getSettingValue<int64_t>("log-lines"), 5, 14));
        float logHeight = lines * kLineHeight + 10.f;
        float height = 160.f + logHeight;

        if (!Popup::init(kWidth, height, "square02b_001.png")) return false;
        m_noElasticity = true; // the open animation would reset the custom scale
        s_open = this;

        this->setTitle("StarryProjection", "bigFont.fnt", .65f, 18.f);

        // ---- stage row
        m_stageName = makeLabel("bigFont.fnt", .55f);
        m_mainLayer->addChildAtPosition(m_stageName, Anchor::Top, ccp(0, -46));

        auto prevSpr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        prevSpr->setScale(.45f);
        auto prev = CCMenuItemExt::createSpriteExtra(prevSpr, [this](auto) { this->onStage(-1); });
        m_buttonMenu->addChildAtPosition(prev, Anchor::Top, ccp(-95, -46));

        auto nextSpr = CCSprite::createWithSpriteFrameName("GJ_arrow_01_001.png");
        nextSpr->setScale(.45f);
        nextSpr->setFlipX(true);
        auto next = CCMenuItemExt::createSpriteExtra(nextSpr, [this](auto) { this->onStage(1); });
        m_buttonMenu->addChildAtPosition(next, Anchor::Top, ccp(95, -46));

        auto stageCaption = makeLabel("goldFont.fnt", .45f);
        stageCaption->setText("Stage");
        stageCaption->setAnchorPoint(ccp(0.f, .5f));
        m_mainLayer->addChildAtPosition(stageCaption, Anchor::TopLeft, ccp(14, -46));

#ifdef GEODE_IS_DESKTOP
        auto hint = makeLabel("chatFont.fnt", .5f);
        hint->setText("F6 cycles");
        hint->setAnchorPoint(ccp(1.f, .5f));
        hint->setOpacity(160);
        m_mainLayer->addChildAtPosition(hint, Anchor::TopRight, ccp(-14, -46));
#endif

        m_stageInfo = makeLabel("chatFont.fnt", .55f);
        m_mainLayer->addChildAtPosition(m_stageInfo, Anchor::Top, ccp(0, -65));

        m_modeLabel = makeLabel("chatFont.fnt", .5f);
        m_mainLayer->addChildAtPosition(m_modeLabel, Anchor::Top, ccp(0, -80));

        m_statsLabel = makeLabel("chatFont.fnt", .5f);
        m_mainLayer->addChildAtPosition(m_statsLabel, Anchor::Top, ccp(0, -93));

        // ---- live log
        m_logBox = CCLayerColor::create(ccc4(0, 0, 0, 150), kWidth - 24.f, logHeight);
        m_logBox->ignoreAnchorPointForPosition(false);
        m_logBox->setAnchorPoint(ccp(.5f, 1.f));
        m_mainLayer->addChildAtPosition(m_logBox, Anchor::Top, ccp(0, -103));
        for (int i = 0; i < lines; ++i) {
            auto label = makeLabel("chatFont.fnt", .5f);
            label->setAnchorPoint(ccp(0.f, .5f));
            label->setPosition(ccp(6.f, logHeight - 5.f - kLineHeight * (i + .5f)));
            m_logBox->addChild(label);
            m_logLines.push_back(label);
        }

        m_toast = makeLabel("chatFont.fnt", .5f);
        m_toast->setOpacity(0);
        m_mainLayer->addChildAtPosition(m_toast, Anchor::Bottom, ccp(0, 46));

        // ---- buttons
        std::vector<CCMenuItemSpriteExtra*> buttons;
        buttons.push_back(makeButton("Copy Log", [this](auto) { this->onCopy(); }));
        buttons.push_back(makeButton("Clear", [this](auto) { this->onClear(); }));
        if (Terminal::supported()) {
            auto btn = makeButton("Terminal", [this](auto) { this->onTerminal(); });
            m_terminalSprite = static_cast<ButtonSprite*>(btn->getNormalImage());
            buttons.push_back(btn);
        }
        buttons.push_back(makeButton("Settings", [this](auto) { this->onSettings(); }));

        float total = 0.f;
        for (auto b : buttons) total += b->getContentSize().width;
        float gap = 8.f;
        total += gap * (buttons.size() - 1);
        float x = -total / 2.f;
        for (auto b : buttons) {
            float w = b->getContentSize().width;
            m_buttonMenu->addChildAtPosition(b, Anchor::Bottom, ccp(x + w / 2.f, 22.f));
            x += w + gap;
        }

        this->applyLook();
        this->refreshStatus();
        this->refreshLog();
        this->scheduleUpdate();
        FloatingButton::refreshVisibility();
        return true;
    }

    void Panel::applyLook() {
        auto bg = settingRGBA("panel-bg-color");
        auto accent = settingRGB("panel-accent-color");
        auto text = settingRGB("panel-text-color");
        auto logBg = settingRGBA("panel-log-color");

        if (m_bgSprite) {
            m_bgSprite->setColor(ccc3(bg.r, bg.g, bg.b));
            m_bgSprite->setOpacity(bg.a);
        }
        if (m_title) m_title->setColor(accent);
        if (m_stageName) m_stageName->setColor(accent);
        for (auto label : { m_stageInfo, m_modeLabel, m_statsLabel, m_toast }) {
            if (label) label->setColor(text);
        }
        if (m_logBox) {
            m_logBox->setColor(ccc3(logBg.r, logBg.g, logBg.b));
            m_logBox->setOpacity(logBg.a);
        }

        float scale = static_cast<float>(std::clamp(Mod::get()->getSettingValue<double>("panel-scale"), .6, 1.5));
        m_mainLayer->setScale(scale);
        m_logRevision = ~0ull; // recolour log lines too
    }

    void Panel::refreshStatus() {
        int stage = currentStage();
        auto const& info = kStages[stage];
        m_stageName->setText(fmt::format("{} ({}/{})", info.name, stage, kStages.size() - 1));
        if (stage == 0) {
            m_stageInfo->setText("Assist off: every input goes straight to the game");
        }
        else {
            m_stageInfo->setText(fmt::format(
                "Delay up to {} ticks ({:.0f} ms)  |  ghost looks {} ticks ahead ({} when flying)",
                info.maxDelay, info.maxDelay * 1000.0 / 240.0, info.horizon, info.flyingHorizon
            ));
        }
        m_stageInfo->setLimitLabelWidth(kWidth - 30.f, .55f, .3f);

        m_modeLabel->setText(fmt::format("{}   |   {}", Assist::get().statusLine(), Calibration::get().summary()));
        m_modeLabel->setLimitLabelWidth(kWidth - 30.f, .5f, .3f);
        m_statsLabel->setText(Assist::get().statsLine());
        m_statsLabel->setLimitLabelWidth(kWidth - 30.f, .5f, .3f);
        m_shownStage = stage;

    }

    void Panel::refreshLog() {
        if (m_logRevision == Log::revision()) return;
        m_logRevision = Log::revision();

        auto text = settingRGB("panel-text-color");
        auto accent = settingRGB("panel-accent-color");
        auto const& entries = Log::entries();
        size_t count = m_logLines.size();
        size_t start = entries.size() > count ? entries.size() - count : 0;
        float maxWidth = m_logBox->getContentSize().width - 12.f;

        for (size_t i = 0; i < count; ++i) {
            auto label = m_logLines[i];
            size_t idx = start + i;
            if (idx < entries.size()) {
                auto const& e = entries[idx];
                label->setText(Log::format(e));
                label->setColor(levelColor(e.level, text, accent));
            }
            else {
                label->setText("");
            }
            label->setLimitLabelWidth(maxWidth, .5f, .25f);
        }
    }

    void Panel::update(float dt) {
        this->refreshLog();
        this->refreshStatus();

        static float s_lookTimer = 0.f;
        s_lookTimer += dt;
        if (s_lookTimer > .3f) {
            s_lookTimer = 0.f;
            this->applyLook();
        }

        if (m_toastTime > 0.f) {
            m_toastTime -= dt;
            float a = std::clamp(m_toastTime / .4f, 0.f, 1.f);
            m_toast->setOpacity(static_cast<GLubyte>(255 * a));
        }
    }

    void Panel::showStatus(std::string text) {
        m_toast->setText(std::move(text));
        m_toast->setLimitLabelWidth(kWidth - 30.f, .5f, .3f);
        m_toast->setOpacity(255);
        m_toastTime = 2.5f;
    }

    void Panel::onStage(int direction) {
        int count = static_cast<int>(kStages.size());
        int next = (currentStage() + direction + count) % count;
        setStage(next, false);
        this->refreshStatus();
    }

    void Panel::onCopy() {
        auto text = Log::dump() + "\n" + Assist::get().diagnostics() + Calibration::get().report();
        if (utils::clipboard::write(text)) {
            this->showStatus(fmt::format("Copied {} log lines", Log::entries().size()));
        }
        else {
            this->showStatus("Could not reach the clipboard");
        }
    }

    void Panel::onClear() {
        Log::clear();
        this->showStatus("Log cleared");
    }

    void Panel::onTerminal() {
        this->showStatus(Terminal::toggle());
        if (m_terminalSprite) {
            m_terminalSprite->setString(Terminal::isOpen() ? "Close Term." : "Terminal");
        }
    }

    void Panel::onSettings() {
        openSettingsPopup(Mod::get());
    }

    void Panel::onClose(CCObject* sender) {
        bool resume = m_pausedGame && Mod::get()->getSettingValue<bool>("resume-on-close");
        if (s_open == this) s_open = nullptr;
        Popup::onClose(sender);
        FloatingButton::refreshVisibility();

        if (resume) {
            queueInMainThread([] {
                auto play = PlayLayer::get();
                if (!play || !play->m_isPaused) return;
                if (auto scene = CCScene::get()) {
                    if (auto pause = scene->getChildByType<PauseLayer>()) {
                        pause->onResume(nullptr);
                    }
                }
            });
        }
    }
}

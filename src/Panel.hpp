#pragma once

#include <Geode/ui/Popup.hpp>
#include <Geode/ui/Label.hpp>

class ButtonSprite;

#include <cstdint>
#include <vector>

namespace sp {
    // The in-game control panel (F9 / SP button). Pauses the level while it is open.
    class Panel : public geode::Popup {
    public:
        static Panel* create();
        static void toggle();
        static void open();
        static bool isOpen();

        void onClose(cocos2d::CCObject* sender) override;

    protected:
        ~Panel() override;
        bool init() override;
        void update(float dt) override;

        void buildLog();
        void refreshLog();
        void refreshStatus();
        void applyLook();
        void showStatus(std::string text);

        void onStage(int direction);
        void onCopy();
        void onClear();
        void onTerminal();
        void onSettings();

        geode::Label* m_stageName = nullptr;
        geode::Label* m_stageInfo = nullptr;
        geode::Label* m_modeLabel = nullptr;
        geode::Label* m_statsLabel = nullptr;
        geode::Label* m_toast = nullptr;
        ButtonSprite* m_terminalSprite = nullptr;
        cocos2d::CCLayerColor* m_logBox = nullptr;
        std::vector<geode::Label*> m_logLines;
        uint64_t m_logRevision = ~0ull;
        int m_shownStage = -1;
        float m_toastTime = 0.f;
        bool m_pausedGame = false;
    };
}

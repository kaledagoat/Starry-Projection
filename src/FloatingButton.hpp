#pragma once

#include <Geode/cocos/layers_scenes_transitions_nodes/CCLayer.h>
#include <Geode/ui/Label.hpp>
#include <Geode/ui/NineSlice.hpp>

namespace sp {
    // The draggable "SP" button. Lives in Geode's overlay node, so it floats above every scene.
    // Tap opens the panel; drag moves it; the position is remembered between sessions.
    class FloatingButton : public cocos2d::CCLayer {
    public:
        static void install();
        static void refreshVisibility();
        static void refreshLook();

    protected:
        static FloatingButton* create();
        bool init() override;
        void onEnter() override;
        void onExit() override;
        void registerWithTouchDispatcher() override;

        bool ccTouchBegan(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
        void ccTouchMoved(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
        void ccTouchEnded(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;
        void ccTouchCancelled(cocos2d::CCTouch* touch, cocos2d::CCEvent* event) override;

        void applyLook();
        void clampToScreen();
        void savePosition();
        void loadPosition();

        geode::NineSlice* m_bg = nullptr;
        geode::Label* m_label = nullptr;
        cocos2d::CCPoint m_touchStart;
        cocos2d::CCPoint m_nodeStart;
        bool m_tracking = false;
        bool m_moved = false;
        float m_baseScale = 1.f;
    };
}

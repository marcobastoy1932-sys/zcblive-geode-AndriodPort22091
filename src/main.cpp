#include <Geode/Geode.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCIMEDispatcher.hpp>
#include <Geode/modify/CCKeyboardDispatcher.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/System.hpp>
#include <Geode/ui/BasedButtonSprite.hpp>
#include <Geode/utils/AndroidEvent.hpp>
#include <Geode/utils/file.hpp>
#include <Geode/utils/general.hpp>
#include <Geode/utils/web.hpp>

#include <atomic>
#include <cstdlib>
#include <string>
#include <variant>
#include <vector>

using namespace geode::prelude;

extern "C" {
typedef void (*ZcbStrCallback)(const char*);
typedef void (*ZcbBoolCallback)(bool);

void zcblive_set_save_dir(const char* dir);
void zcblive_set_open_url_cb(ZcbStrCallback cb);
void zcblive_set_clipboard_cb(ZcbStrCallback cb);
void zcblive_set_open_folder_cb(ZcbStrCallback cb);
void zcblive_set_ime_cb(ZcbBoolCallback cb);
void zcblive_on_fmod_ready(void* fmod_system);

void zcblive_on_swap_buffers(uint32_t width, uint32_t height);
bool zcblive_on_touch(uint8_t action, int32_t pointer_id, float x, float y);
bool zcblive_on_key(int32_t cocos_key, bool pressed, bool repeat);
bool zcblive_on_text(const char* text);
bool zcblive_on_scroll(float dx, float dy);

void zcblive_initialize();
void zcblive_uninitialize();
void zcblive_on_action(uint8_t button, bool player2, bool push);
void zcblive_on_reset();
void zcblive_set_is_in_level(bool is_in_level);
void zcblive_set_playlayer_time(double time);
void zcblive_on_init(PlayLayer* playlayer);
void zcblive_on_quit();
void zcblive_on_death();
bool zcblive_do_force_player2_sounds();
bool zcblive_do_use_alternate_hook();
void zcblive_on_update(float dt);
}

namespace {
bool g_fmodReady = false;
std::atomic<void*> g_pendingFmodSystem{nullptr};

void onOpenUrl(const char* url) {
    if (url && *url) {
        geode::utils::web::openLinkInBrowser(url);
    }
}

void onClipboardWrite(const char* text) {
    if (text) {
        geode::utils::clipboard::write(text);
    }
}

void onOpenFolder(const char* path) {
    if (path && *path) {
        geode::utils::file::openFolder(path);
    }
}

void onImeToggle(bool open) {
    if (auto* view = CCEGLView::get()) {
        view->setIMEKeyboardState(open);
    }
}

uint8_t cocosTouchPhaseToAndroidAction(unsigned int uIndex) {
    switch (uIndex) {
        case 0: return 0;
        case 1: return 2;
        case 2: return 1;
        default: return 3;
    }
}

void toggleZcbMenu() {
    zcblive_on_key(static_cast<int32_t>(KEY_One), true, false);
    zcblive_on_key(static_cast<int32_t>(KEY_One), false, false);
}
} // namespace

// clang-format off
class $modify(ZcbFMODSystem, FMOD::System) {
    FMOD_RESULT init(int maxChannels, FMOD_INITFLAGS flags, void* extraData) {
        FMOD_RESULT res = FMOD::System::init(maxChannels, flags, extraData);
        if (res == FMOD_OK) {
            g_pendingFmodSystem.store(static_cast<void*>(this), std::memory_order_release);
        }
        return res;
    }
};

class $modify(ZcbDirector, CCDirector) {
    void drawScene() {
        CCDirector::drawScene();

        if (!g_fmodReady) {
            void* system = g_pendingFmodSystem.exchange(nullptr, std::memory_order_acq_rel);
            if (!system) {
                if (auto* engine = FMODAudioEngine::get()) {
                    if (engine->m_system) {
                        system = static_cast<void*>(engine->m_system);
                    }
                }
            }

            if (system) {
                g_fmodReady = true;
                zcblive_on_fmod_ready(system);
            }
        }
    }
};

class $modify(ZcbEGLView, CCEGLView) {
    void swapBuffers() {
        auto frameSize = this->getFrameSize();
        const auto width = static_cast<uint32_t>(
            frameSize.width > 1.0f ? frameSize.width : 1.0f
        );
        const auto height = static_cast<uint32_t>(
            frameSize.height > 1.0f ? frameSize.height : 1.0f
        );

        zcblive_on_swap_buffers(width, height);
        CCEGLView::swapBuffers();
    }
};
// clang-format on

class $modify(ZcbTouchDispatcher, CCTouchDispatcher) {
    void touches(CCSet* pTouches, CCEvent* pEvent, unsigned int uIndex) {
        if (pTouches && pTouches->count() > 0) {
            bool anyConsumed = false;
            std::vector<CCObject*> unconsumed;
            unconsumed.reserve(static_cast<size_t>(pTouches->count()));

            uint8_t androidAction = cocosTouchPhaseToAndroidAction(uIndex);

            for (auto it = pTouches->begin(); it != pTouches->end(); ++it) {
                bool consumed = false;
                if (auto* touch = typeinfo_cast<CCTouch*>(*it)) {
                    auto loc = touch->getLocationInView();
                    consumed = zcblive_on_touch(
                        androidAction,
                        static_cast<int32_t>(touch->getID()),
                        loc.x,
                        loc.y);
                }
                if (consumed) {
                    anyConsumed = true;
                } else {
                    unconsumed.push_back(*it);
                }
            }

            if (anyConsumed) {
                if (unconsumed.empty()) {
                    return;
                }
                CCSet remaining;
                for (auto* obj : unconsumed) {
                    remaining.addObject(obj);
                }
                CCTouchDispatcher::touches(&remaining, pEvent, uIndex);
                return;
            }
        }
        CCTouchDispatcher::touches(pTouches, pEvent, uIndex);
    }
};

class $modify(ZcbKeyboardDispatcher, CCKeyboardDispatcher) {
    bool dispatchKeyboardMSG(enumKeyCodes key, bool isKeyDown, bool isKeyRepeat, double timestamp) {
        if (zcblive_on_key(static_cast<int32_t>(key), isKeyDown, isKeyRepeat)) {
            return true;
        }
        return CCKeyboardDispatcher::dispatchKeyboardMSG(key, isKeyDown, isKeyRepeat, timestamp);
    }
};

class $modify(ZcbIMEDispatcher, CCIMEDispatcher) {
    void dispatchInsertText(const char* text, int len, enumKeyCodes key) {
        if (text && len > 0) {
            std::string utf8(text, static_cast<size_t>(len));
            if (zcblive_on_text(utf8.c_str())) {
                return;
            }
        }
        CCIMEDispatcher::dispatchInsertText(text, len, key);
    }

    void dispatchDeleteBackward() {
        if (zcblive_on_key(8, true, false)) {
            zcblive_on_key(8, false, false);
            return;
        }
        CCIMEDispatcher::dispatchDeleteBackward();
    }
};
// clang-format off
class $modify(ZcbMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto label = CCLabelBMFont::create("ZCB", "bigFont.fnt");
        label->setScale(0.45f);
        auto spr = CircleButtonSprite::create(label, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ZcbMenuLayer::onZcbButton));
        auto menu = CCMenu::create();
        menu->setPosition({winSize.width - 30.f, winSize.height - 30.f});
        menu->addChild(btn);
        this->addChild(menu, 100);

        return true;
    }

    void onZcbButton(CCObject*) {
        toggleZcbMenu();
    }
};

class $modify(ZcbPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();

        auto winSize = CCDirector::sharedDirector()->getWinSize();
        auto label = CCLabelBMFont::create("ZCB", "bigFont.fnt");
        label->setScale(0.45f);
        auto spr = CircleButtonSprite::create(label, CircleBaseColor::Green, CircleBaseSize::Small);
        auto btn = CCMenuItemSpriteExtra::create(spr, this, menu_selector(ZcbPauseLayer::onZcbButton));
        auto menu = CCMenu::create();
        menu->setPosition({winSize.width - 30.f, winSize.height - 30.f});
        menu->addChild(btn);
        this->addChild(menu, 100);
    }

    void onZcbButton(CCObject*) {
        toggleZcbMenu();
    }
};
// clang-format on

void onUnload() {
    zcblive_uninitialize();
}

$on_mod(Loaded) {
    auto saveDir = Mod::get()->getSaveDir().string();
    zcblive_set_save_dir(saveDir.c_str());

    zcblive_set_open_url_cb(onOpenUrl);
    zcblive_set_clipboard_cb(onClipboardWrite);
    zcblive_set_open_folder_cb(onOpenFolder);
    zcblive_set_ime_cb(onImeToggle);

    AndroidRichInputEvent().listen([](int64_t, int, int, AndroidRichInput const& input) {
        if (auto* scroll = std::get_if<AndroidScrollInput>(&input)) {
            if (zcblive_on_scroll(scroll->scrollX(), scroll->scrollY())) {
                return ListenerResult::Stop;
            }
        }
        if (auto* touch = std::get_if<AndroidTouchInput>(&input)) {
            auto const& points = touch->touches();
            if (!points.empty()) {
                size_t firstActualPoint = points.size() > 1 ? 1 : 0;
                auto action = static_cast<uint8_t>(touch->type());
                bool consumed = false;
                for (size_t i = firstActualPoint; i < points.size(); ++i) {
                    auto const& point = points[i];
                    if (zcblive_on_touch(action, point.id, point.x, point.y)) {
                        consumed = true;
                    }
                }
                if (consumed) {
                    return ListenerResult::Stop;
                }
            }
        }

        return ListenerResult::Propagate;
    }).leak();

    zcblive_initialize();
    std::atexit(onUnload);
}

inline double getTime() {
    auto* gameLayer = GJBaseGameLayer::get();
    return gameLayer ? gameLayer->m_currentTime : 0.0;
}

void handleAction(int button, bool player1, bool push, GJBaseGameLayer* gameLayer) {
    bool twoPlayer = gameLayer && gameLayer->m_levelSettings &&
                     gameLayer->m_levelSettings->m_twoPlayerMode;
    zcblive_on_action(
        static_cast<uint8_t>(button),
        !player1 && gameLayer && (twoPlayer || zcblive_do_force_player2_sounds()),
        push);
}

// clang-format off
class $modify(ZcbBaseGameLayer, GJBaseGameLayer) {
    void pushButton(int button, bool player1) {
        if (!zcblive_do_use_alternate_hook()) {
            zcblive_set_is_in_level(true);
            zcblive_set_playlayer_time(this->m_currentTime);
            handleAction(button, player1, true, this);
        }
        GJBaseGameLayer::pushButton(button, player1);
    }

    void releaseButton(int button, bool player1) {
        if (!zcblive_do_use_alternate_hook()) {
            zcblive_set_is_in_level(true);
            zcblive_set_playlayer_time(this->m_currentTime);
            handleAction(button, player1, false, this);
        }
        GJBaseGameLayer::releaseButton(button, player1);
    }

    void update(float dt) {
        zcblive_set_is_in_level(true);
        zcblive_set_playlayer_time(this->m_currentTime);
        zcblive_on_update(dt);
        GJBaseGameLayer::update(dt);
    }
};

class $modify(ZcbPlayLayer, PlayLayer) {
    bool init(GJGameLevel* level, bool useReplay, bool dontCreateObjects) {
        if (!PlayLayer::init(level, useReplay, dontCreateObjects)) return false;
        zcblive_on_init(this);
        return true;
    }

    void resetLevel() {
        zcblive_on_reset();
        PlayLayer::resetLevel();
    }

    void onQuit() {
        zcblive_on_quit();
        PlayLayer::onQuit();
    }
};

class $modify(ZcbLevelEditorLayer, LevelEditorLayer) {
    void onPlaytest() {
        zcblive_on_reset();
        LevelEditorLayer::onPlaytest();
    }

    void onStopPlaytest() {
        zcblive_on_quit();
        LevelEditorLayer::onStopPlaytest();
    }
};

class $modify(ZcbPlayerObject, PlayerObject) {
    void pushButton(PlayerButton button) {
        if (zcblive_do_use_alternate_hook()) {
            auto* gl = GJBaseGameLayer::get();
            bool isPlayer1 = !gl || this == gl->m_player1;
            zcblive_set_is_in_level(gl != nullptr);
            zcblive_set_playlayer_time(getTime());
            handleAction(static_cast<int>(button), isPlayer1, true, gl);
        }
        PlayerObject::pushButton(button);
    }

    void releaseButton(PlayerButton button) {
        if (zcblive_do_use_alternate_hook()) {
            auto* gl = GJBaseGameLayer::get();
            bool isPlayer1 = !gl || this == gl->m_player1;
            zcblive_set_is_in_level(gl != nullptr);
            zcblive_set_playlayer_time(getTime());
            handleAction(static_cast<int>(button), isPlayer1, false, gl);
        }
        PlayerObject::releaseButton(button);
    }

    void playerDestroyed(bool noEffects) {
        auto* gl = GJBaseGameLayer::get();
        if (gl && (this == gl->m_player1 || this == gl->m_player2)) {
            zcblive_on_death();
        }
        PlayerObject::playerDestroyed(noEffects);
    }
};
// clang-format on

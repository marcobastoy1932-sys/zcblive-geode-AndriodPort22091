#include <Geode/Geode.hpp>
#include <Geode/binding/FMODAudioEngine.hpp>
#include <Geode/modify/CCDirector.hpp>
#include <Geode/modify/CCEGLView.hpp>
#include <Geode/modify/CCIMEDispatcher.hpp>
#include <Geode/modify/CCKeyboardDispatcher.hpp>
#include <Geode/modify/CCTouchDispatcher.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/LevelEditorLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/PlayerObject.hpp>
#include <Geode/modify/System.hpp>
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
        case 0: return 0; // CCTOUCHBEGAN -> ACTION_DOWN
        case 1: return 2; // CCTOUCHMOVED -> ACTION_MOVE
        case 2: return 1; // CCTOUCHENDED -> ACTION_UP
        default: return 3; // CCTOUCHCANCELLED -> ACTION_CANCEL
    }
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
            auto* view = CCEGLView::get();
            float scaleX = view ? view->getScaleX() : 1.0f;
            float scaleY = view ? view->getScaleY() : 1.0f;
            auto rect = view ? view->getViewPortRect() : CCRectZero;

            for (auto it = pTouches->begin(); it != pTouches->end(); ++it) {
                bool consumed = false;
                if (auto* touch = typeinfo_cast<CCTouch*>(*it)) {
                    auto loc = touch->getLocationInView();
                    float px = loc.x * scaleX + rect.origin.x;
                    float py = loc.y * scaleY + rect.origin.y;
                    consumed = zcblive_on_touch(
                        androidAction,
                        static_cast<int32_t>(touch->getID()),
                        px,
                        py);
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
        return ListenerResult::Propagate;
    }).leak();

    zcblive_initialize();
    std::atexit(onUnload);
}

inline double getTime() {
    auto playLayer = PlayLayer::get();
    return playLayer ? playLayer->m_currentTime : 0.0;
}

void handleAction(int button, bool player1, bool push, PlayLayer* playLayer) {
    bool twoPlayer = playLayer && playLayer->m_levelSettings &&
                     playLayer->m_levelSettings->m_twoPlayerMode;
    zcblive_on_action(
        static_cast<uint8_t>(button),
        !player1 && playLayer && (twoPlayer || zcblive_do_force_player2_sounds()),
        push);
}

// clang-format off
class $modify(PlayerObject) {
    void handlePushOrRelease(PlayerButton button, bool push) {
        auto playLayer = PlayLayer::get();
        if (playLayer == nullptr && LevelEditorLayer::get() == nullptr) {
            zcblive_set_is_in_level(false);
            return;
        }
        if ((button == PlayerButton::Left || button == PlayerButton::Right) && !this->m_isPlatformer) {
            return;
        }

        zcblive_set_is_in_level(true);
        zcblive_set_playlayer_time(getTime());

        bool player1 = playLayer && this == playLayer->m_player1;
        ::handleAction(static_cast<int>(button), player1, push, playLayer);
    }

    bool pushButton(PlayerButton button) {
        handlePushOrRelease(button, true);
        return PlayerObject::pushButton(button);
    }

    bool releaseButton(PlayerButton button) {
        handlePushOrRelease(button, false);
        return PlayerObject::releaseButton(button);
    }
};

class $modify(GJBaseGameLayer) {
    void update(float dt) {
        zcblive_on_update(dt);
        GJBaseGameLayer::update(dt);
        zcblive_set_playlayer_time(getTime());
    }

    bool init() {
        zcblive_on_init(nullptr);
        return GJBaseGameLayer::init();
    }
};

class $modify(PlayLayer) {
    void onQuit() {
        zcblive_on_quit();
        PlayLayer::onQuit();
    }

    void resetLevel() {
        zcblive_on_reset();
        PlayLayer::resetLevel();
    }
};

class $modify(LevelEditorLayer) {
    bool init(GJGameLevel* level, bool something) {
        zcblive_on_init(nullptr);
        return LevelEditorLayer::init(level, something);
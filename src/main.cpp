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
    if (url && *url) geode::utils::web::openLinkInBrowser(url);
}

void onClipboardWrite(const char* text) {
    if (text) geode::utils::clipboard::write(text);
}

void onOpenFolder(const char* path) {
    if (path && *path) geode::utils::file::openFolder(path);
}

void onImeToggle(bool open) {
    if (auto* view = CCEGLView::get()) view->setIMEKeyboardState(open);
}

uint8_t mapTouchAction(unsigned int uIndex) {
    if (uIndex == 0) return 0;
    if (uIndex == 1) return 2;
    if (uIndex == 2) return 1;
    return 3;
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
            g_pendingFmodSystem.store(
                static_cast<void*>(this),
                std::memory_order_release
            );
        }
        return res;
    }
};

class $modify(ZcbDirector, CCDirector) {
    void drawScene() {
        CCDirector::drawScene();
        if (!g_fmodReady) {
            void* sys = g_pendingFmodSystem.exchange(
                nullptr,
                std::memory_order_acq_rel
            );
            if (!sys) {
                if (auto* eng = FMODAudioEngine::get()) {
                    if (eng->m_system) {
                        sys = static_cast<void*>(eng->m_system);
                    }
                }
            }
            if (sys) {
                g_fmodReady = true;
                zcblive_on_fmod_ready(sys);
            }
        }
    }
};

class $modify(ZcbEGLView, CCEGLView) {
    void swapBuffers() {
        auto fs = this->getFrameSize();
        uint32_t w = static_cast<uint32_t>(fs.width > 1.f ? fs.width : 1.f);
        uint32_t h = static_cast<uint32_t>(fs.height > 1.f ? fs.height : 1.f);
        zcblive_on_swap_buffers(w, h);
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

            uint8_t act = mapTouchAction(uIndex);
            auto* dir = CCDirector::sharedDirector();
            auto* view = CCEGLView::get();
            auto ws = dir ? dir->getWinSize() : CCSize{1.f, 1.f};
            auto fs = view ? view->getFrameSize() : ws;
            float sx = ws.width > 0.f ? (fs.width / ws.width) : 1.f;
            float sy = ws.height > 0.f ? (fs.height / ws.height) : 1.f;

            for (auto it = pTouches->begin(); it != pTouches->end(); ++it) {
                bool consumed = false;
                if (auto* t = typeinfo_cast<CCTouch*>(*it)) {
                    auto loc = t->getLocationInView();
                    consumed = zcblive_on_touch(
                        act,
                        static_cast<int32_t>(t->getID()),
                        loc.x * sx,
                        loc.y * sy
                    );
                }
                if (consumed) {
                    anyConsumed = true;
                } else {
                    unconsumed.push_back(*it);
                }
            }

            if (anyConsumed) {
                if (unconsumed.empty()) return;
                CCSet rem;
                for (auto* obj : unconsumed) rem.addObject(obj);
                CCTouchDispatcher::touches(&rem, pEvent, uIndex);
                return;
            }
        }
        CCTouchDispatcher::touches(pTouches, pEvent, uIndex);
    }
};

class $modify(ZcbKeyboardDispatcher, CCKeyboardDispatcher) {
    bool dispatchKeyboardMSG(
        enumKeyCodes key,
        bool isKeyDown,
        bool isKeyRepeat,
        double timestamp
    ) {
        int32_t k = static_cast<int32_t>(key);
        if (key == KEY_Z) k = static_cast<int32_t>(KEY_One);
        if (zcblive_on_key(k, isKeyDown, isKeyRepeat)) return true;
        return CCKeyboardDispatcher::dispatchKeyboardMSG(
            key,
            isKeyDown,
            isKeyRepeat,
            timestamp
        );
    }
};

class $modify(ZcbIMEDispatcher, CCIMEDispatcher) {
    void dispatchInsertText(const char* text, int len, enumKeyCodes key) {
        if (text && len > 0) {
            std::string utf8(text, static_cast<size_t>(len));
            if (zcblive_on_text(utf8.c_str())) return;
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

class $modify(ZcbMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        auto ws = CCDirector::sharedDirector()->getWinSize();
        auto lbl = CCLabelBMFont::create("ZCB", "bigFont.fnt");
        lbl->setScale(0.45f);
        auto spr = CircleButtonSprite::create(
            lbl,
            CircleBaseColor::Green,
            CircleBaseSize::Small
        );
        auto btn = CCMenuItemSpriteExtra::create(
            spr,
            this,
            menu_selector(ZcbMenuLayer::onZcbButton)
        );
        auto menu = CCMenu::create();
        menu->setPosition({ws.width - 30.f, ws.height - 30.f});
        menu->addChild(btn);
        this->addChild(menu, 100);
        return true;
    }

    void onZcbButton(CCObject*) {
        toggleZcbMenu();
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

    AndroidRichInputEvent().listen(
        [](int64_t, int, int, AndroidRichInput const& input) {
            if (auto* s = std::get_if<AndroidScrollInput>(&input)) {
                if (zcblive_on_scroll(s->scrollX(), s->scrollY())) {
                    return ListenerResult::Stop;
                }
            }
            return ListenerResult::Propagate;
        }
    ).leak();

    zcblive_initialize();
    std::atexit(onUnload);
}

inline double getTime() {
    auto pl = PlayLayer::get();
    return pl ? pl->m_currentTime : 0.0;
}

void triggerPlayerButton(PlayerObject* self, PlayerButton button, bool push) {
    auto pl = PlayLayer::get();
    if (!pl && !LevelEditorLayer::get()) return;
    bool isLR = (button == PlayerButton::Left || button == PlayerButton::Right);
    if (isLR && !self->m_isPlatformer) return;

    zcblive_set_is_in_level(true);
    zcblive_set_playlayer_time(getTime());

    bool player1 = pl && (self == pl->m_player1);
    bool twoP = pl && pl->m_levelSettings && pl->m_levelSettings->m_twoPlayerMode;
    bool p2 = !player1 && pl && (twoP || zcblive_do_force_player2_sounds());
    zcblive_on_action(static_cast<uint8_t>(button), p2, push);
}

// clang-format off
class $modify(PlayerObject) {
    bool pushButton(PlayerButton button) {
        triggerPlayerButton(this, button, true);
        return PlayerObject::pushButton(button);
    }

    bool releaseButton(PlayerButton button) {
        triggerPlayerButton(this, button, false);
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

#include <Geode/Geode.hpp>
#include <Geode/binding/AchievementManager.hpp>
#include <Geode/binding/GameStatsManager.hpp>
#include <Geode/modify/CCScheduler.hpp>
#include <Geode/modify/CreatorLayer.hpp>
#include <Geode/modify/GameManager.hpp>
#include <Geode/modify/LevelPage.hpp>
#include <Geode/modify/MenuLayer.hpp>
#include <Geode/modify/OptionsLayer.hpp>
#include <Geode/modify/PauseLayer.hpp>
#include <Geode/modify/PlayLayer.hpp>
#include <Geode/modify/GJBaseGameLayer.hpp>
#include <Geode/modify/SecretLayer.hpp>
#include <Geode/modify/SecretLayer2.hpp>
#include <Geode/modify/SecretLayer4.hpp>
#include <set>
#include "client.hpp"
#include "tracker.hpp"

using namespace geode::prelude;

namespace {
    // "" for anything that is not an official level handled by the randomizer
    std::string officialName(GJGameLevel* level) {
        if (!level) return "";
        int id = level->m_levelID.value();
        if (id >= 1 && id <= 22) return LEVELS[id - 1];
        if (id >= 5001 && id <= 5004) return LEVELS[22 + id - 5001];
        return "";
    }
    bool blocked(std::string const& level) {
        auto& client = Client::get();
        return client.active() && !level.empty() && !client.levelAvailable(level);
    }
    void lockedAlert(std::string const& what) {
        FLAlertLayer::create("Zablokowane", "Potrzebujesz itemu: " + what, "OK")->show();
    }
    bool s_remoteDeath = false;
}

class $modify(CCScheduler) {
    void update(float dt) {
        CCScheduler::update(dt);
        static bool started = false;
        if (!started) {
            started = true;
            Client::get().connect();
        }
        Client::get().update(dt);
        // a DeathLink that arrives outside a level must not kill the next attempt
        if (!PlayLayer::get()) Client::get().pendingKill = false;
    }
};

class $modify(APPlayLayer, PlayLayer) {
    struct Fields {
        std::set<int> coins;
        bool quitting = false;
    };

    void addObject(GameObject* object) {
        // m_level is already set while objects are being loaded
        if (object && Client::get().active() && !officialName(m_level).empty()
            && Client::get().objectLocked(object->m_objectID)) {
            object->m_isNoTouch = true;
            object->m_isHide = true;
            object->setVisible(false);
        }
        PlayLayer::addObject(object);
    }

    void postUpdate(float dt) {
        PlayLayer::postUpdate(dt);
        if (blocked(officialName(m_level)) && !m_fields->quitting) {
            m_fields->quitting = true;
            lockedAlert("Level: " + officialName(m_level));
            this->onQuit();
            return;
        }
        if (Client::get().pendingKill && m_player1 && !m_player1->m_isDead) {
            Client::get().pendingKill = false;
            s_remoteDeath = true;
            this->destroyPlayer(m_player1, nullptr);
            s_remoteDeath = false;
        }
    }

    void destroyPlayer(PlayerObject* player, GameObject* object) {
        bool wasDead = player && player->m_isDead;
        PlayLayer::destroyPlayer(player, object);
        if (s_remoteDeath || wasDead || !player || !player->m_isDead) return;
        if (object && object == m_anticheatSpike) return;
        Client::get().death(m_isPracticeMode);
        auto name = officialName(m_level);
        if (LEVEL_STARS.contains(name) && !m_isPracticeMode && this->getCurrentPercentInt() >= 95) {
            Client::get().check("So Close");
        }
    }

    void resetLevel() {
        // platformer checkpoints keep collected coins, classic attempts start over
        if (!m_isPlatformer) m_fields->coins.clear();
        PlayLayer::resetLevel();
    }

    void levelComplete() {
        bool practice = m_isPracticeMode;
        std::vector<int> coins(m_fields->coins.begin(), m_fields->coins.end());
        PlayLayer::levelComplete();
        auto name = officialName(m_level);
        if (!name.empty()) Client::get().levelCompleted(name, practice, coins);
        else if (m_level && !practice) Client::get().onlineStars(m_level->m_levelID.value(), m_level->m_stars.value());
    }

    void rememberCoin(GameObject* object) {
        if (!object || object->m_objectID != 142) return;  // 142 = secret coin
        int number = static_cast<EffectGameObject*>(object)->m_secretCoinID;
        if (number < 1 || number > 3) return;
        m_fields->coins.insert(number);
    }
};

class $modify(GJBaseGameLayer) {
    void destroyObject(GameObject* object) {
        if (auto play = PlayLayer::get()) static_cast<APPlayLayer*>(play)->rememberCoin(object);
        GJBaseGameLayer::destroyObject(object);
    }
    void pickupItem(EffectGameObject* object) {
        if (auto play = PlayLayer::get()) static_cast<APPlayLayer*>(play)->rememberCoin(object);
        GJBaseGameLayer::pickupItem(object);
    }
};

class $modify(LevelPage) {
    void onPlay(CCObject* sender) {
        auto name = officialName(m_level);
        if (blocked(name)) return lockedAlert("Level: " + name);
        LevelPage::onPlay(sender);
    }
};

// achievements that cannot be derived from stats are recognised by their in-game title
class $modify(GameManager) {
    void reportAchievementWithID(char const* key, int percent, bool dontNotify) {
        GameManager::reportAchievementWithID(key, percent, dontNotify);
        if (percent < 100 || !Client::get().active()) return;
        auto all = AchievementManager::sharedState()->getAllAchievements();
        if (!all) return;
        for (auto dict : CCArrayExt<CCDictionary*>(all)) {
            auto id = typeinfo_cast<CCString*>(dict->objectForKey("identifier"));
            auto title = typeinfo_cast<CCString*>(dict->objectForKey("title"));
            if (!id || !title || std::string(id->getCString()) != key) continue;
            auto clean = string::toLower(std::string(title->getCString()));
            log::info("achievement: {} = {}", key, clean);
            for (auto name : {"Supporter", "RobTop Gamer", "Number One Fan", "GeometryTube", "Geometry Bird", "Master Detective"}) {
                if (clean.rfind(string::toLower(std::string(name)), 0) == 0) Client::get().check(name);
            }
        }
    }
};

class $modify(APMenuLayer, MenuLayer) {
    bool init() {
        if (!MenuLayer::init()) return false;
        if (auto menu = this->getChildByID("bottom-menu")) {
            auto sprite = ButtonSprite::create("AP");
            sprite->setScale(.8f);
            menu->addChild(CCMenuItemSpriteExtra::create(sprite, this, menu_selector(APMenuLayer::onTracker)));
            menu->updateLayout();
        }
        return true;
    }
    void onTracker(CCObject*) { openTracker(); }
    void onFacebook(CCObject* sender) { MenuLayer::onFacebook(sender); Client::get().check("Number One Fan"); }
    void onTwitter(CCObject* sender) { MenuLayer::onTwitter(sender); Client::get().check("Geometry Bird"); }
    void onYouTube(CCObject* sender) { MenuLayer::onYouTube(sender); Client::get().check("GeometryTube"); }
    void onRobTop(CCObject* sender) { MenuLayer::onRobTop(sender); Client::get().check("RobTop Gamer"); }
};

class $modify(APPauseLayer, PauseLayer) {
    void customSetup() {
        PauseLayer::customSetup();
        auto menu = CCMenu::create();
        auto sprite = ButtonSprite::create("AP");
        sprite->setScale(.6f);
        menu->addChild(CCMenuItemSpriteExtra::create(sprite, this, menu_selector(APPauseLayer::onTracker)));
        menu->setPosition({30.f, CCDirector::get()->getWinSize().height - 25.f});
        this->addChild(menu);
    }
    void onTracker(CCObject*) { openTracker(); }
};

// vaults are gated by items instead of the game's own requirements
class $modify(OptionsLayer) {
    void onSecretVault(CCObject* sender) {
        if (!Client::get().active()) return OptionsLayer::onSecretVault(sender);
        if (!Client::get().has("The Vault Key")) return lockedAlert("The Vault Key");
        CCDirector::get()->pushScene(CCTransitionFade::create(.5f, SecretLayer::scene()));
    }
};
class $modify(CreatorLayer) {
    void onSecretVault(CCObject* sender) {
        if (!Client::get().active()) return CreatorLayer::onSecretVault(sender);
        if (!Client::get().has("Vault of Secrets Key")) return lockedAlert("Vault of Secrets Key");
        CCDirector::get()->pushScene(CCTransitionFade::create(.5f, SecretLayer2::scene()));
    }
};
class $modify(SecretLayer) {
    void onSubmit(CCObject* sender) {
        std::string code = m_searchInput ? std::string(m_searchInput->getString()) : "";
        SecretLayer::onSubmit(sender);
        Client::get().vaultCode("vault", code);
    }
};
class $modify(SecretLayer2) {
    void onSubmit(CCObject* sender) {
        std::string code = m_searchInput ? std::string(m_searchInput->getString()) : "";
        SecretLayer2::onSubmit(sender);
        Client::get().vaultCode("secrets", code);
    }
};
class $modify(SecretLayer4) {
    void onSubmit(CCObject* sender) {
        std::string code = m_searchInput ? std::string(m_searchInput->getString()) : "";
        SecretLayer4::onSubmit(sender);
        Client::get().vaultCode("chamber", code);
    }
};

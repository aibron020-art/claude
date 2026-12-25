#include <Geode/Geode.hpp>
#include <Geode/ui/Popup.hpp>
#include <Geode/ui/ScrollLayer.hpp>
#include <Geode/binding/SecretLayer.hpp>
#include <Geode/binding/SecretLayer2.hpp>
#include <Geode/binding/SecretLayer4.hpp>
#include "client.hpp"
#include "tracker.hpp"

using namespace geode::prelude;

namespace {
    enum class Tab { Checks, Shop, Items };

    class Tracker : public Popup {
    protected:
        Tab m_tab = Tab::Checks;
        ScrollLayer* m_scroll = nullptr;

        bool init() {
            if (!Popup::init(440.f, 290.f)) return false;
            this->setTitle("Archipelago");

            auto menu = CCMenu::create();
            menu->setPosition({220.f, 242.f});
            this->addTab(menu, "Checki", -165.f, menu_selector(Tracker::onChecks));
            this->addTab(menu, "Sklep", -85.f, menu_selector(Tracker::onShop));
            this->addTab(menu, "Itemy", -10.f, menu_selector(Tracker::onItems));
            this->addTab(menu, "Vault", 70.f, menu_selector(Tracker::onVault));
            this->addTab(menu, "Secrets", 130.f, menu_selector(Tracker::onSecrets));
            this->addTab(menu, "Chamber", 190.f, menu_selector(Tracker::onChamber));
            m_mainLayer->addChild(menu);

            auto shade = CCLayerColor::create({0, 0, 0, 90}, 410.f, 210.f);
            shade->setPosition({15.f, 15.f});
            m_mainLayer->addChild(shade);

            // Geode's ScrollLayer is anchored at its centre, so the position is the middle of the list
            m_scroll = ScrollLayer::create({410.f, 210.f});
            m_scroll->setPosition({220.f, 120.f});
            m_mainLayer->addChild(m_scroll);
            this->refresh();
            return true;
        }

        void addTab(CCMenu* menu, char const* text, float x, SEL_MenuHandler callback) {
            auto sprite = ButtonSprite::create(text);
            sprite->setScale(.55f);
            auto button = CCMenuItemSpriteExtra::create(sprite, this, callback);
            button->setPosition({x, 0.f});
            menu->addChild(button);
        }

        void onChecks(CCObject*) { m_tab = Tab::Checks; this->refresh(); }
        void onShop(CCObject*) { m_tab = Tab::Shop; this->refresh(); }
        void onItems(CCObject*) { m_tab = Tab::Items; this->refresh(); }

        void openVault(char const* key, CCScene* (*scene)()) {
            if (!Client::get().has(key)) {
                FLAlertLayer::create("Zablokowane", fmt::format("Potrzebujesz: {}", key), "OK")->show();
                return;
            }
            CCDirector::get()->pushScene(CCTransitionFade::create(.5f, scene()));
        }
        void onVault(CCObject*) { this->openVault("The Vault Key", &SecretLayer::scene); }
        void onSecrets(CCObject*) { this->openVault("Vault of Secrets Key", &SecretLayer2::scene); }
        void onChamber(CCObject*) { this->openVault("Chamber of Time Key", &SecretLayer4::scene); }

        void onBuy(CCObject* sender) {
            if (!Client::get().buy(sender->getTag())) {
                FLAlertLayer::create("Sklep", "Za malo orbow.", "OK")->show();
            }
            this->refresh();
        }

        void refresh() {
            auto& client = Client::get();
            std::vector<std::pair<std::string, int>> rows;  // text, shop index (0 = plain row)
            rows.push_back({"Status: " + client.status(), 0});
            if (client.active()) {
                if (m_tab == Tab::Checks) {
                    for (auto const& name : LOCATION_NAMES) {
                        if (name.rfind("Shop Item ", 0) == 0 || client.checked(name) || !client.reachable(name)) continue;
                        auto hint = client.hint(name);
                        rows.push_back({hint.empty() ? name : name + "  [" + hint + "]", 0});
                    }
                } else if (m_tab == Tab::Shop) {
                    rows.push_back({fmt::format("Portfel: {} orbow", client.wallet()), 0});
                    auto entries = client.shop();
                    for (size_t i = 0; i < entries.size(); ++i) {
                        if (client.checked(fmt::format("Shop Item {}", i + 1))) continue;
                        rows.push_back({fmt::format("{} orbow: {}", entries[i].price, entries[i].label), static_cast<int>(i + 1)});
                    }
                } else {
                    for (auto const& name : ITEM_NAMES) if (client.has(name)) rows.push_back({name, 0});
                }
            }

            if (client.active() && rows.size() == 1) {
                rows.push_back({"Na tej zakladce nie ma teraz nic do pokazania.", 0});
            } else if (client.active() && m_tab == Tab::Checks) {
                rows.insert(rows.begin() + 1, {fmt::format("Mozliwe teraz: {}", rows.size() - 1), 0});
            }

            auto content = m_scroll->m_contentLayer;
            content->removeAllChildren();
            float const rowHeight = 20.f;
            float height = std::max(210.f, rows.size() * rowHeight);
            content->setContentSize({410.f, height});
            float y = height - rowHeight / 2;
            for (auto const& [text, shopIndex] : rows) {
                auto label = CCLabelBMFont::create(text.c_str(), "chatFont.fnt");
                label->setAnchorPoint({0.f, .5f});
                label->setPosition({4.f, y});
                label->limitLabelWidth(shopIndex ? 340.f : 400.f, .7f, .2f);
                content->addChild(label);
                if (shopIndex) {
                    auto menu = CCMenu::create();
                    menu->setPosition({380.f, y});
                    auto sprite = ButtonSprite::create("Kup");
                    sprite->setScale(.45f);
                    auto button = CCMenuItemSpriteExtra::create(sprite, this, menu_selector(Tracker::onBuy));
                    button->setTag(shopIndex);
                    menu->addChild(button);
                    content->addChild(menu);
                }
                y -= rowHeight;
            }
            m_scroll->scrollToTop();
        }

    public:
        static Tracker* create() {
            auto ret = new Tracker;
            if (ret->init()) {
                ret->autorelease();
                return ret;
            }
            delete ret;
            return nullptr;
        }
    };
}

void openTracker() {
    Tracker::create()->show();
}

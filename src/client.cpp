#include "client.hpp"
#include <Geode/binding/GameManager.hpp>
#include <Geode/binding/GameStatsManager.hpp>
#include <algorithm>
#include <ctime>

using namespace geode::prelude;

namespace {
    std::string str(matjson::Value const& v, std::string const& key) {
        return v.contains(key) ? v[key].asString().unwrapOr("") : "";
    }
    long long num(matjson::Value const& v, std::string const& key, long long fallback = 0) {
        return v.contains(key) ? v[key].asInt().unwrapOr(fallback) : fallback;
    }
    bool flag(matjson::Value const& v, std::string const& key) {
        return v.contains(key) && v[key].asBool().unwrapOr(false);
    }
    void notify(std::string const& text, NotificationIcon icon = NotificationIcon::Info) {
        Notification::create(text, icon, 2.5f)->show();
    }
    std::string locationName(long long id) {
        long long i = id - BASE_ID;
        return (i >= 0 && i < static_cast<long long>(LOCATION_NAMES.size())) ? LOCATION_NAMES[i] : "";
    }
    long long locationId(std::string const& name) {
        auto it = std::find(LOCATION_NAMES.begin(), LOCATION_NAMES.end(), name);
        return it == LOCATION_NAMES.end() ? -1 : BASE_ID + (it - LOCATION_NAMES.begin());
    }
    bool contains(std::vector<std::string> const& v, std::string const& s) {
        return std::find(v.begin(), v.end(), s) != v.end();
    }
}

Client& Client::get() {
    static Client instance;
    return instance;
}

void Client::connect() {
    m_socket.start(Mod::get()->getSettingValue<std::string>("server"));
}

void Client::send(matjson::Value const& packet) {
    auto array = matjson::Value::array();
    array.push(packet);
    m_socket.send(array.dump(matjson::NO_INDENTATION));
}

void Client::update(float dt) {
    for (auto const& text : m_socket.poll()) {
        auto parsed = matjson::parse(text);
        if (!parsed) {
            log::warn("Archipelago: unreadable packet ({} bytes)", text.size());
            continue;
        }
        auto packets = parsed.unwrap();
        for (auto const& packet : packets) this->handle(packet);
    }
    m_statTimer += dt;
    if (m_active && m_statTimer > 1.f) {
        m_statTimer = 0.f;
        this->refreshStats();
        this->checkGoal();
    }
}

void Client::handle(matjson::Value const& p) {
    auto cmd = str(p, "cmd");
    if (cmd == "RoomInfo") {
        m_seed = str(p, "seed_name");
        auto version = matjson::makeObject({{"major", 0}, {"minor", 6}, {"build", 4}, {"class", "Version"}});
        auto tags = matjson::Value::array();
        send(matjson::makeObject({
            {"cmd", "Connect"}, {"game", "Geometry Dash"},
            {"name", Mod::get()->getSettingValue<std::string>("slot")},
            {"password", Mod::get()->getSettingValue<std::string>("password")},
            {"uuid", "gd-" + Mod::get()->getSettingValue<std::string>("slot")},
            {"version", version}, {"items_handling", 7}, {"tags", tags}, {"slot_data", true}
        }));
    }
    else if (cmd == "ConnectionRefused") {
        notify("Archipelago: connection refused (check slot name / password)", NotificationIcon::Error);
    }
    else if (cmd == "DataPackage") {
        for (auto const& game : p["data"]["games"]) {
            auto gameName = game.getKey().value_or("");
            for (auto const& entry : game["item_name_to_id"]) {
                m_itemsByGame[gameName][entry.asInt().unwrapOr(0)] = entry.getKey().value_or("");
            }
        }
    }
    else if (cmd == "Connected") {
        m_slot = num(p, "slot");
        m_team = num(p, "team");
        m_slotData = p["slot_data"];
        for (auto const& info : p["slot_info"]) {
            m_slotGames[std::atoi(info.getKey().value_or("0").c_str())] = str(info, "game");
        }
        for (auto const& pl : p["players"]) m_players[num(pl, "slot")] = str(pl, "alias");

        // item names are only needed for the games that are in this multiworld
        auto games = matjson::Value::array();
        for (auto const& [slot, game] : m_slotGames) games.push(game);
        send(matjson::makeObject({{"cmd", "GetDataPackage"}, {"games", games}}));
        m_checked.clear();
        m_inventory.clear();
        this->load();
        for (auto const& id : p["checked_locations"]) m_checked.insert(locationName(id.asInt().unwrapOr(0)));
        m_active = true;

        // resend anything collected while offline
        auto ids = matjson::Value::array();
        for (auto const& name : m_checked) ids.push(locationId(name));
        send(matjson::makeObject({{"cmd", "LocationChecks"}, {"locations", ids}}));

        auto shopIds = matjson::Value::array();
        for (size_t i = 0; i < this->shop().size(); ++i) shopIds.push(locationId(fmt::format("Shop Item {}", i + 1)));
        send(matjson::makeObject({{"cmd", "LocationScouts"}, {"locations", shopIds}}));

        if (flag(m_slotData, "death_link")) {
            auto tags = matjson::Value::array();
            tags.push("DeathLink");
            send(matjson::makeObject({{"cmd", "ConnectUpdate"}, {"tags", tags}}));
        }
        notify("Archipelago: connected", NotificationIcon::Success);
    }
    else if (cmd == "ReceivedItems") {
        if (num(p, "index") == 0) m_inventory.clear();
        for (auto const& item : p["items"]) {
            auto i = num(item, "item") - BASE_ID;
            if (i >= 0 && i < static_cast<long long>(ITEM_NAMES.size())) m_inventory[ITEM_NAMES[i]]++;
        }
        // demon keys go into the real game stat, each one only once
        int keys = m_inventory["Demon Key"];
        if (m_inventory["Demon Key"] == 0) m_inventory.erase("Demon Key");
        if (keys > m_keysGiven) {
            GameStatsManager::sharedState()->incrementStat("21", keys - m_keysGiven);
            m_keysGiven = keys;
            this->save();
        }
    }
    else if (cmd == "RoomUpdate") {
        if (p.contains("checked_locations")) {
            for (auto const& id : p["checked_locations"]) m_checked.insert(locationName(id.asInt().unwrapOr(0)));
        }
    }
    else if (cmd == "LocationInfo") {
        for (auto const& item : p["locations"]) {
            auto name = locationName(num(item, "location"));
            if (name.rfind("Shop Item ", 0) != 0) continue;
            int owner = num(item, "player");
            m_shopLabels[std::atoi(name.c_str() + 10)] =
                fmt::format("{} dla {}", this->itemName(num(item, "item"), owner), this->player(owner));
        }
    }
    else if (cmd == "PrintJSON" && str(p, "type") == "ItemSend") {
        auto const& item = p["item"];
        int sender = num(item, "player");
        int receiver = num(p, "receiving");
        auto name = this->itemName(num(item, "item"), receiver);
        if (sender == m_slot && receiver == m_slot) notify("Znalazles: " + name, NotificationIcon::Success);
        else if (sender == m_slot) notify(fmt::format("Wyslano {} do {}", name, this->player(receiver)));
        else if (receiver == m_slot) notify(fmt::format("Otrzymano {} od {}", name, this->player(sender)), NotificationIcon::Success);
    }
    else if (cmd == "Bounced" && p.contains("data") && flag(m_slotData, "death_link") && p.contains("tags")) {
        auto source = str(p["data"], "source");
        if (source != Mod::get()->getSettingValue<std::string>("slot")) {
            pendingKill = true;
            notify("DeathLink od " + source, NotificationIcon::Warning);
        }
    }
}

std::string Client::player(int slot) const {
    auto it = m_players.find(slot);
    return it == m_players.end() ? fmt::format("Player {}", slot) : it->second;
}

std::string Client::itemName(long long id, int slot) const {
    auto game = m_slotGames.find(slot);
    if (game != m_slotGames.end()) {
        auto items = m_itemsByGame.find(game->second);
        if (items != m_itemsByGame.end()) {
            auto it = items->second.find(id);
            if (it != items->second.end()) return it->second;
        }
    }
    return fmt::format("item {}", id);
}

// ---- persistence (one record per seed + slot) ----

void Client::save() {
    if (m_seed.empty()) return;
    auto data = matjson::Value();
    auto list = [](auto const& set) {
        auto array = matjson::Value::array();
        for (auto const& v : set) array.push(v);
        return array;
    };
    data["checked"] = list(m_checked);
    data["bought"] = list(m_bought);
    data["online"] = list(m_onlineDone);
    auto baseline = matjson::Value();
    for (auto const& [k, v] : m_baseline) baseline[k] = v;
    data["baseline"] = baseline;
    data["deaths"] = m_deaths;
    data["spent"] = m_spent;
    data["keys"] = m_keysGiven;
    data["onlineStars"] = m_onlineStars;
    Mod::get()->setSavedValue<matjson::Value>(fmt::format("{}-{}", m_seed, m_slot), data);
}

void Client::load() {
    m_bought.clear(); m_onlineDone.clear(); m_baseline.clear();
    m_deaths = m_spent = m_keysGiven = m_onlineStars = 0;
    m_goalSent = false;
    auto data = Mod::get()->getSavedValue<matjson::Value>(fmt::format("{}-{}", m_seed, m_slot));
    if (data.contains("checked")) for (auto const& v : data["checked"]) m_checked.insert(v.asString().unwrapOr(""));
    if (data.contains("bought")) for (auto const& v : data["bought"]) m_bought.insert(v.asString().unwrapOr(""));
    if (data.contains("online")) for (auto const& v : data["online"]) m_onlineDone.insert(v.asInt().unwrapOr(0));
    m_deaths = num(data, "deaths");
    m_spent = num(data, "spent");
    m_keysGiven = num(data, "keys");
    m_onlineStars = num(data, "onlineStars");
    for (auto key : {"1", "2", "6", "9", "13", "14"}) {
        m_baseline[key] = data.contains("baseline") ? num(data["baseline"], key, this->stat(key)) : this->stat(key);
    }
    this->save();
}

int Client::stat(char const* key) const {
    return GameStatsManager::sharedState()->getStat(key);
}

int Client::delta(char const* key) const {
    auto it = m_baseline.find(key);
    return it == m_baseline.end() ? 0 : std::max(0, this->stat(key) - it->second);
}

int Client::filler(char const* kind) const {
    int total = 0;
    for (auto const& f : FILLERS) {
        if (std::string_view(f.kind) != kind) continue;
        auto it = m_inventory.find(f.name);
        if (it != m_inventory.end()) total += it->second * f.amount;
    }
    return total;
}

// ---- levels and locations ----

std::vector<std::string> Client::requirements(std::string const& level) const {
    std::vector<std::string> out;
    if (m_slotData.contains("requirements") && m_slotData["requirements"].contains(level)) {
        for (auto const& v : m_slotData["requirements"][level]) out.push_back(v.asString().unwrapOr(""));
    }
    return out;
}

bool Client::objectLocked(int objectID) const {
    for (auto const& [item, ids] : ITEM_OBJECTS) {
        if (std::find(ids.begin(), ids.end(), objectID) == ids.end()) continue;
        bool isMode = item == "Ball Portal" || item == "UFO Portal" || item == "Wave Portal"
            || item == "Robot Portal" || item == "Spider Portal" || item == "Swing Portal";
        if (!isMode && !flag(m_slotData, "object_sanity")) return false;
        return !this->has(item);
    }
    return false;
}

bool Client::levelAvailable(std::string const& level) const {
    return this->has("Level: " + level);
}

bool Client::exists(std::string const& location) const {
    if (location.rfind("Shop Item ", 0) == 0) {
        return std::atoi(location.c_str() + 10) <= static_cast<int>(this->shop().size());
    }
    return locationId(location) >= 0;
}

bool Client::checked(std::string const& location) const {
    return m_checked.contains(location);
}

void Client::check(std::string const& location) {
    if (!m_active || this->checked(location) || !this->exists(location)) return;
    m_checked.insert(location);
    this->save();
    auto ids = matjson::Value::array();
    ids.push(locationId(location));
    send(matjson::makeObject({{"cmd", "LocationChecks"}, {"locations", ids}}));
}

bool Client::reachable(std::string const& location) {
    auto ready = [this](std::string const& level) {
        if (!this->levelAvailable(level)) return false;
        for (auto const& item : this->requirements(level)) if (!this->has(item)) return false;
        static std::vector<std::string> const tower = {"The Tower", "The Sewers", "The Cellar", "The Secret Hollow"};
        auto it = std::find(tower.begin(), tower.end(), level);
        if (it != tower.end()) {
            for (auto prev = tower.begin(); prev != it; ++prev) if (!this->levelAvailable(*prev)) return false;
        }
        return true;
    };
    auto count = [&](std::vector<std::string> const& levels) {
        return static_cast<int>(std::count_if(levels.begin(), levels.end(), ready));
    };
    if (auto dash = location.find(" - "); dash != std::string::npos) return ready(location.substr(0, dash));
    for (auto const& v : VAULT_CODES) {
        if (location == v.location) {
            std::string vault = v.vault;
            if (std::string_view(v.code) == "glubfub" && !this->has("The Vault Key")) return false;
            return this->has(vault == "vault" ? "The Vault Key" : vault == "secrets" ? "Vault of Secrets Key" : "Chamber of Time Key");
        }
    }
    if (location == "Beat 5 Insane Levels") return count(INSANE_LEVELS) >= 5;
    if (location.rfind("Beat ", 0) == 0) return count(DEMON_LEVELS) >= std::atoi(location.c_str() + 5);
    if (location == "Steamrolling") return ready("Stereo Madness") && ready("Back On Track") && ready("Polargeist");
    if (location == "SteamStep") return ready("Clubstep");
    int number = std::atoi(location.c_str());
    if (location.find(" Stars") != std::string::npos) {
        int stars = 0;
        for (auto const& [level, value] : LEVEL_STARS) if (ready(level)) stars += value;
        return stars + m_onlineStars >= number;
    }
    if (location.find(" Secret Coins") != std::string::npos) {
        return 3 * count(LEVELS) + (this->has("The Vault Key") ? 1 : 0) + (this->has("Vault of Secrets Key") ? 1 : 0) >= number;
    }
    if (location.rfind("Shop Item ", 0) == 0) {
        int index = std::atoi(location.c_str() + 10);
        auto entries = this->shop();
        return index >= 1 && index <= static_cast<int>(entries.size()) && this->wallet() >= entries[index - 1].price;
    }
    return true;
}

std::string Client::hint(std::string const& location) const {
    for (auto const& v : VAULT_CODES) {
        if (location != v.location) continue;
        std::string code = v.code;
        if (code == "{username}") return "kod: " + std::string(GameManager::sharedState()->m_playerName);
        if (code == "{stars}") return fmt::format("kod: {} (twoja liczba gwiazdek)", this->stat("6"));
        if (code == "sparky") return "kod: sparky (moneta Spooky'ego)";
        if (code == "cod3breaker") return "kod: cod3breaker, potem zagadka Keymastera";
        if (code.find(',') != std::string::npos) return "kody po kolei: " + code;
        return "kod: " + code;
    }
    return "";
}

// ---- progress events ----

void Client::levelCompleted(std::string const& level, bool practice, std::vector<int> const& coins) {
    bool tower = !LEVEL_STARS.contains(level);
    if (practice) {
        this->check(level + " - Practice");
        return;
    }
    this->check(level + (tower ? " - Complete" : " - Normal"));
    for (int coin : coins) this->check(fmt::format("{} - Coin {}", level, coin));
    bool all = true;
    for (int i = 1; i <= 3; ++i) all = all && this->checked(fmt::format("{} - Coin {}", level, i));
    if (all) this->check(level + " - All 3 Coins");

    auto done = [this](std::string const& name) { return this->checked(name + " - Normal"); };
    if (std::count_if(INSANE_LEVELS.begin(), INSANE_LEVELS.end(), done) >= 5) this->check("Beat 5 Insane Levels");
    auto demons = std::count_if(DEMON_LEVELS.begin(), DEMON_LEVELS.end(), done);
    if (demons >= 1) this->check("Beat 1 Demon");
    if (demons >= 2) this->check("Beat 2 Demons");
    if (demons >= 3) this->check("Beat 3 Demons");
    if (done("Stereo Madness") && done("Back On Track") && done("Polargeist")) this->check("Steamrolling");
    if (done("Clubstep")) this->check("SteamStep");
    this->refreshStats();
    this->checkGoal();
}

void Client::onlineStars(int levelID, int stars) {
    if (!m_active || stars <= 0 || !m_onlineDone.insert(levelID).second) return;
    m_onlineStars += stars;
    this->save();
}

void Client::refreshStats() {
    if (!m_active) return;
    for (int n : {1000, 10000, 20000}) if (this->delta("1") >= n) this->check(fmt::format("{} Jumps", n));
    for (int n : {100, 500, 2000}) if (this->delta("2") >= n) this->check(fmt::format("{} Attempts", n));
    for (int n : {1, 50, 100, 200, 500, 750}) if (this->delta("9") >= n) this->check(fmt::format("Destroy {} Players", n));
    int diamonds = this->delta("13") + this->filler("diamonds");
    for (int n : {100, 250}) if (diamonds >= n) this->check(fmt::format("{} Diamonds", n));

    int stars = m_onlineStars;
    for (auto const& [level, value] : LEVEL_STARS) if (this->checked(level + " - Normal")) stars += value;
    for (int n : {100, 200}) if (stars >= n) this->check(fmt::format("{} Stars", n));

    int coins = 0;
    for (auto const& name : m_checked) if (name.find(" - Coin ") != std::string::npos) ++coins;
    for (auto extra : {"Vault: Thief!", "Secrets: Glubfub", "Master Detective"}) coins += this->checked(extra) ? 1 : 0;
    for (int n = 5; n <= 80; n += 5) if (coins >= n) this->check(fmt::format("{} Secret Coins", n));
}

void Client::death(bool practice) {
    if (!m_active || !flag(m_slotData, "death_link")) return;
    if (practice && !flag(m_slotData, "practice_deaths")) return;
    int every = std::max(1, static_cast<int>(num(m_slotData, "death_link_amnesty", 1)));
    ++m_deaths;
    if (m_deaths >= every) {
        m_deaths = 0;
        auto tags = matjson::Value::array();
        tags.push("DeathLink");
        auto slot = Mod::get()->getSettingValue<std::string>("slot");
        send(matjson::makeObject({{"cmd", "Bounce"}, {"tags", tags}, {"data", matjson::makeObject({
            {"time", static_cast<double>(std::time(nullptr))}, {"source", slot},
            {"cause", slot + " rozbil sie w Geometry Dash"}})}}));
        notify("Wyslano DeathLink", NotificationIcon::Warning);
    }
    this->save();
}

void Client::checkGoal() {
    if (!m_active || m_goalSent) return;
    int goal = num(m_slotData, "goal");
    std::vector<std::string> targets = goal == 0 ? DEMON_LEVELS : goal == 1 ? LEVELS : std::vector<std::string>{"Dash"};
    for (auto const& level : targets) {
        if (!this->checked(level + (LEVEL_STARS.contains(level) ? " - Normal" : " - Complete"))) return;
    }
    m_goalSent = true;
    send(matjson::makeObject({{"cmd", "StatusUpdate"}, {"status", 30}}));
    notify("CEL OSIAGNIETY!", NotificationIcon::Success);
}

// ---- shop and vaults ----

int Client::wallet() {
    return this->delta("14") + this->filler("orbs") - m_spent;
}

std::vector<ShopEntry> Client::shop() const {
    std::vector<ShopEntry> out;
    if (!m_slotData.contains("shop_prices")) return out;
    int i = 1;
    for (auto const& price : m_slotData["shop_prices"]) {
        auto it = m_shopLabels.find(i++);
        out.push_back({static_cast<int>(price.asInt().unwrapOr(0)), it == m_shopLabels.end() ? "???" : it->second});
    }
    return out;
}

bool Client::buy(int index) {
    auto entries = this->shop();
    auto name = fmt::format("Shop Item {}", index);
    if (index < 1 || index > static_cast<int>(entries.size()) || this->checked(name)) return false;
    if (this->wallet() < entries[index - 1].price) return false;
    m_spent += entries[index - 1].price;
    this->check(name);
    return true;
}

void Client::vaultCode(std::string const& vault, std::string const& raw) {
    auto code = string::toLower(string::trim(raw));
    if (code.empty()) return;
    if (vault == "vault") {
        static std::vector<std::string> const order = {"8", "16", "30", "32", "46", "84"};
        if (m_vaultSequence.size() < order.size() && code == order[m_vaultSequence.size()]) m_vaultSequence.push_back(code);
        else m_vaultSequence.clear();
        if (m_vaultSequence.size() == order.size()) this->check("Vault: Doomed us all!");
    }
    for (auto const& v : VAULT_CODES) {
        if (vault != v.vault) continue;
        std::string expected = v.code;
        if (expected == "{username}") expected = string::toLower(std::string(GameManager::sharedState()->m_playerName));
        if (expected == "{stars}") expected = std::to_string(this->stat("6"));
        if (code == expected) this->check(v.location);
    }
    this->refreshStats();
}

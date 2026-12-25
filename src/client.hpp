#pragma once
#include <Geode/Geode.hpp>
#include <map>
#include <set>
#include <string>
#include <vector>
#include "ids.hpp"
#include "socket.hpp"

struct ShopEntry { int price; std::string label; };

class Client {
public:
    static Client& get();

    void connect();
    void update(float dt);
    bool active() const { return m_active; }          // slot data received (or cached)
    std::string status() { return m_socket.status(); }

    bool has(std::string const& item) const { return m_inventory.contains(item); }
    bool objectLocked(int objectID) const;
    bool levelAvailable(std::string const& level) const;
    std::vector<std::string> requirements(std::string const& level) const;

    bool exists(std::string const& location) const;
    bool checked(std::string const& location) const;
    void check(std::string const& location);
    bool reachable(std::string const& location);
    std::string hint(std::string const& location) const;

    void levelCompleted(std::string const& level, bool practice, std::vector<int> const& coins);
    void onlineStars(int levelID, int stars);
    void refreshStats();
    void death(bool practice);
    void checkGoal();

    int wallet();
    std::vector<ShopEntry> shop() const;
    bool buy(int index);
    void vaultCode(std::string const& vault, std::string const& code);

    bool pendingKill = false;

private:
    void handle(matjson::Value const& packet);
    void send(matjson::Value const& packet);
    void save();
    void load();
    int stat(char const* key) const;
    int delta(char const* key) const;
    int filler(char const* kind) const;
    std::string player(int slot) const;
    std::string itemName(long long id, int slot) const;

    Socket m_socket;
    bool m_wasConnected = false, m_active = false, m_goalSent = false;
    float m_statTimer = 0.f;
    int m_slot = 0, m_team = 0, m_deaths = 0, m_spent = 0, m_keysGiven = 0;
    std::string m_seed;
    matjson::Value m_slotData;
    std::map<std::string, int> m_inventory;
    std::set<std::string> m_checked, m_bought;
    std::set<int> m_onlineDone;
    std::map<std::string, int> m_baseline;
    int m_onlineStars = 0;
    std::vector<std::string> m_vaultSequence;
    std::map<int, std::string> m_players, m_slotGames;
    std::map<std::string, std::map<long long, std::string>> m_itemsByGame;
    std::map<int, std::string> m_shopLabels;
};

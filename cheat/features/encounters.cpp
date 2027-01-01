#include "encounters.h"
#include "config.h"
#include "../game/race.h"
#include "../game/text.h"
#include "../game/ui.h"
#include "../offsets.h"
#include "../utils/binfile.h"
#include "../utils/caller.h"
#include "../utils/hook.h"
#include "../utils/hookguard.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <ctime>
#include <map>
#include <mutex>

bool features::encounters::enabled = true;

namespace {

using features::encounters::Player;

using ReadRacer_t    = bool(*)(void* stream, uint8_t* racer);
using FillOpponent_t = void(*)(uintptr_t widget, const uintptr_t* opponent);
using HashAccount_t  = uint8_t*(*)(uint8_t* out, const uintptr_t* name);
using AccountId      = std::array<uint8_t, offsets::RACER_MESSAGE_ACCOUNT_SIZE>;

constexpr char     kFileName[]   = "a9tool_encounters.bin";
constexpr uint32_t kFileFormat   = 0x324e4541; // "AEN2"
constexpr uint32_t kFormatWithoutUsers = 0x314e4541; // "AEN1"
// Longer than any player name; stops a read of something that is not a text.
constexpr size_t   kMaxNameLength = 127;
// A race that has not started by then was cancelled.
constexpr ULONGLONG kMaxLoadingMs = 180'000;

struct Known {
    Player player;
    bool   own;
};

struct Racer {
    AccountId account;
    uintptr_t message; // only compared, to recognise a racer that is sent again
    Player    before;
    bool      recorded;
};

ReadRacer_t    o_read_racer    = nullptr;
FillOpponent_t o_fill_opponent = nullptr;
HashAccount_t  o_hash_account  = nullptr;
uintptr_t      s_base          = 0;
bool           s_hooked        = false;

// The racers may be read on a network thread, and the menu is drawn on another one.
std::mutex                 s_mutex;
std::map<AccountId, Known> s_known;
std::vector<Racer>         s_racers;      // of the last race
bool                       s_raced = false; // that race has started
ULONGLONG                  s_received_at = 0;

std::atomic<bool>     s_unrecorded{false};
std::atomic<bool>     s_needs_own{false};
std::atomic<uint32_t> s_revision{0};

std::string string_at(uintptr_t string) {
    return string ? mem::read_string(string + offsets::STRING_CHARS, kMaxNameLength)
                  : std::string();
}

std::string hex(const AccountId& account) {
    constexpr char kDigits[] = "0123456789abcdef";
    std::string text;
    for (const uint8_t byte : account) {
        text += kDigits[byte >> 4];
        text += kDigits[byte & 0xf];
    }
    return text;
}

Player with_id(Player player, const AccountId& account) {
    player.id = hex(account);
    return player;
}

// The functions below need the mutex.

bool is_own(const AccountId& account) {
    const auto known = s_known.find(account);
    return known != s_known.end() && known->second.own;
}

void save() {
    binfile::Writer file;
    for (const auto& [account, known] : s_known) {
        for (const uint8_t byte : account) file.put(byte);
        file.put(known.player.name);
        file.put(known.player.races);
        file.put(known.player.first_met);
        file.put(known.player.last_met);
        file.put(static_cast<uint8_t>(known.own));
        file.put(known.player.user);
    }
    char path[MAX_PATH];
    if (!features::config::file_path(kFileName, path, sizeof(path)) ||
        !file.save(path, kFileFormat))
        logger::write("[encounters] the players could not be saved\n");
}

bool last_race_is_over() {
    return s_raced ? !game::race_running() : GetTickCount64() - s_received_at > kMaxLoadingMs;
}

void add_racer(const AccountId& account, uintptr_t message, const std::string& name) {
    const auto same_account = [&](const Racer& racer) { return racer.account == account; };
    const auto sent_before  = [&](const Racer& racer) {
        return same_account(racer) && racer.message == message;
    };
    if (std::any_of(s_racers.begin(), s_racers.end(), sent_before)) return;
    if (last_race_is_over()) {
        s_racers.clear();
        s_raced = false;
    }
    if (std::any_of(s_racers.begin(), s_racers.end(), same_account)) return;

    const auto known  = s_known.find(account);
    Player     before = known != s_known.end() ? known->second.player : Player{};
    before.name       = name;
    s_racers.push_back({ account, message, before, false });
    s_received_at = GetTickCount64();
    s_unrecorded  = true;
    s_needs_own   = std::none_of(s_racers.begin(), s_racers.end(),
                                 [](const Racer& racer) { return is_own(racer.account); });
    ++s_revision;
}

void record_racers() {
    const int64_t now = std::time(nullptr);
    int recorded = 0, met_before = 0, with_profile = 0;
    for (Racer& racer : s_racers) {
        if (racer.recorded) continue;
        racer.recorded = true;
        Known& known   = s_known[racer.account];
        known.player.name = racer.before.name;
        known.player.user = racer.before.user;
        if (known.own) continue;
        if (known.player.races++ == 0) known.player.first_met = now;
        known.player.last_met = now;
        ++recorded;
        met_before += racer.before.races > 0;
        with_profile += !racer.before.user.empty();
    }
    logger::write("[encounters] recorded %d player(s), %d met before, %d with a profile\n",
                  recorded, met_before, with_profile);
    save();
    ++s_revision;
}

void set_user(const AccountId& account, const std::string& user) {
    const auto racer = std::find_if(s_racers.begin(), s_racers.end(),
                                    [&](const Racer& r) { return r.account == account; });
    if (racer == s_racers.end() || racer->before.user == user) return;
    racer->before.user = user;
    ++s_revision;
}

bool hk_read_racer(void* stream, uint8_t* racer) {
    hookguard::Scope guard;
    const bool ok = o_read_racer(stream, racer);
    if (!ok || !features::encounters::enabled) return ok;

    const uintptr_t message = reinterpret_cast<uintptr_t>(racer);
    AccountId       account{};
    uintptr_t       name = 0;
    if (mem::safe_read(message + offsets::RACER_MESSAGE_ACCOUNT, account.data(), account.size()) &&
        mem::safe_read(message + offsets::RACER_MESSAGE_NAME, &name, sizeof(name)) &&
        account != AccountId{}) {
        const std::string text = string_at(name);
        std::lock_guard<std::mutex> lock(s_mutex);
        add_racer(account, message, text);
    }
    return ok;
}

uint8_t* hk_hash_account(uint8_t* out, const uintptr_t* name) {
    hookguard::Scope guard;
    const uintptr_t caller = reinterpret_cast<uintptr_t>(CALLER_ADDRESS());
    uint8_t* const  result = o_hash_account(out, name);
    if (caller != s_base + offsets::MATCH_RACER_RETURN_RVA || !features::encounters::enabled)
        return result;

    const uintptr_t player = reinterpret_cast<uintptr_t>(name) - offsets::ANNOUNCED_PLAYER_NAME;
    AccountId       account{};
    uintptr_t       user     = 0;
    uint8_t         has_user = 0;
    if (mem::safe_read(reinterpret_cast<uintptr_t>(out), account.data(), account.size()) &&
        mem::safe_read(player + offsets::ANNOUNCED_PLAYER_HAS_USER, &has_user, sizeof(has_user)) &&
        has_user &&
        mem::safe_read(player + offsets::ANNOUNCED_PLAYER_USER, &user, sizeof(user))) {
        const std::string text = string_at(user);
        std::lock_guard<std::mutex> lock(s_mutex);
        if (!text.empty()) set_user(account, text);
    }
    return result;
}

void hk_fill_opponent(uintptr_t widget, const uintptr_t* opponent) {
    hookguard::Scope guard;
    o_fill_opponent(widget, opponent);
    if (!features::encounters::enabled) return;

    const std::string name = string_at(*opponent);
    const std::string note = features::encounters::note(name);
    size_t            racers = 0;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        racers = s_racers.size();
    }
    logger::write("[encounters] loading screen: %u racer(s) known, note \"%s\"\n",
                  static_cast<unsigned>(racers), note.c_str());
    const uintptr_t user_info = mem::read<uintptr_t>(widget + offsets::OPPONENT_USER_INFO);
    if (!note.empty() && user_info)
        game::ui::set_text(mem::read<void*>(user_info + offsets::USER_INFO_NAME_LABEL),
                           name + "  (" + note + ")");
}

} // namespace

void features::encounters::load() {
    char            path[MAX_PATH];
    binfile::Reader file;
    if (!config::file_path(kFileName, path, sizeof(path))) return;
    const bool with_users = file.load(path, kFileFormat);
    if (!with_users && !file.load(path, kFormatWithoutUsers)) return;

    const auto read_account = [&](AccountId& account) {
        return std::all_of(account.begin(), account.end(),
                           [&](uint8_t& byte) { return file.get(byte); });
    };
    std::lock_guard<std::mutex> lock(s_mutex);
    AccountId account{};
    Player    player{};
    uint8_t   own = 0;
    while (read_account(account) && file.get(player.name) && file.get(player.races) &&
           file.get(player.first_met) && file.get(player.last_met) && file.get(own) &&
           (!with_users || file.get(player.user)))
        s_known[account] = { player, own != 0 };
    logger::write("[encounters] loaded %u player(s)\n", static_cast<unsigned>(s_known.size()));
    ++s_revision;
}

void features::encounters::install_hook(uintptr_t base) {
    s_base   = base;
    s_hooked = hook::create("read_racer", base, offsets::READ_RACER_RVA, hk_read_racer,
                            &o_read_racer);
    hook::create("hash_racer_account", base, offsets::HASH_RACER_ACCOUNT_RVA, hk_hash_account,
                 &o_hash_account);
    if (game::text::can_make_strings(base))
        hook::create("fill_opponent", base, offsets::FILL_OPPONENT_RVA, hk_fill_opponent,
                     &o_fill_opponent);
}

bool features::encounters::available() { return s_hooked; }

void features::encounters::race_tick() {
    if (!s_unrecorded) return;
    std::lock_guard<std::mutex> lock(s_mutex);
    s_unrecorded = false;
    if (!s_raced && last_race_is_over()) {
        s_racers.clear();
        return;
    }
    s_raced = true;
    record_racers();
}

bool features::encounters::needs_own_name() { return s_needs_own; }

void features::encounters::set_own_name(const std::string& name) {
    std::lock_guard<std::mutex> lock(s_mutex);
    const auto has_name = [&](const Racer& racer) { return racer.before.name == name; };
    const auto own      = std::find_if(s_racers.begin(), s_racers.end(), has_name);
    if (!s_raced || own == s_racers.end()) return;
    s_needs_own = false;
    if (std::count_if(s_racers.begin(), s_racers.end(), has_name) != 1) {
        logger::write("[encounters] another player has your name, trying again next race\n");
        return;
    }
    s_known[own->account] = { { name, 0, 0, 0, {}, {} }, true };
    logger::write("[encounters] your own account is known now\n");
    save();
    ++s_revision;
}

std::string features::encounters::note(const std::string& name) {
    if (!enabled || name.empty()) return {};
    std::lock_guard<std::mutex> lock(s_mutex);
    const Racer* match = nullptr;
    for (const Racer& racer : s_racers) {
        if (racer.before.name != name) continue;
        if (match) return {};
        match = &racer;
    }
    if (!match || match->before.races == 0 || is_own(match->account)) return {};
    return "met " + std::to_string(match->before.races) + "x, " +
           format_age(match->before.last_met);
}

std::vector<Player> features::encounters::last_race() {
    std::lock_guard<std::mutex> lock(s_mutex);
    std::vector<Player> players;
    for (const Racer& racer : s_racers)
        if (!is_own(racer.account)) players.push_back(with_id(racer.before, racer.account));
    return players;
}

std::vector<Player> features::encounters::history() {
    std::vector<Player> players;
    {
        std::lock_guard<std::mutex> lock(s_mutex);
        for (const auto& [account, known] : s_known)
            if (!known.own) players.push_back(with_id(known.player, account));
    }
    std::sort(players.begin(), players.end(),
              [](const Player& a, const Player& b) { return a.last_met > b.last_met; });
    return players;
}

uint32_t features::encounters::revision() { return s_revision; }

void features::encounters::clear() {
    std::lock_guard<std::mutex> lock(s_mutex);
    for (auto it = s_known.begin(); it != s_known.end();)
        it = it->second.own ? std::next(it) : s_known.erase(it);
    for (Racer& racer : s_racers) racer.before.races = 0;
    logger::write("[encounters] all players forgotten\n");
    save();
    ++s_revision;
}

std::string features::encounters::format_age(int64_t time) {
    constexpr int64_t kMinute = 60, kHour = 60 * kMinute, kDay = 24 * kHour;
    const auto ago = [](int64_t count, const char* unit) {
        return std::to_string(count) + " " + unit + (count == 1 ? " ago" : "s ago");
    };
    const int64_t age = std::time(nullptr) - time;
    if (age < kMinute) return "just now";
    if (age < kHour) return ago(age / kMinute, "minute");
    if (age < kDay) return ago(age / kHour, "hour");
    return ago(age / kDay, "day");
}

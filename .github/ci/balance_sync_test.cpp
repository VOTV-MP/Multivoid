#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace fixture {
bool sendOk = false, readable = true, writable = true;
int attempts = 0, delivered = 0, hud = 0;
int32_t points = 100, received = 0;
bool watchOk = false, withheld = false;
int watches = 0;
}
namespace coop::net {
enum class Role { Host, Client };
enum class ReliableKind { BalanceSync };
struct BalancePayload { int32_t total; };
struct Session {
    Role side = Role::Host;
    bool live = true;
    bool connected() const { return live; }
    Role role() const { return side; }
    bool SendReliable(ReliableKind, const void* data, int) {
        ++fixture::attempts;
        if (!fixture::sendOk) return false;
        ++fixture::delivered;
        fixture::received = static_cast<const BalancePayload*>(data)->total;
        return true;
    }
    bool SendReliableToSlot(int, ReliableKind kind, const void* data, int size) {
        return SendReliable(kind, data, size);
    }
};
}
namespace ue_wrap::economy {
bool ReadPoints(int32_t* value) { *value = fixture::points; return fixture::readable; }
bool WritePoints(int32_t value) {
    if (!fixture::writable) return false;
    fixture::points = value;
    return true;
}
void RefreshPointsHud() { ++fixture::hud; }
void AddPoints(int32_t amount) { fixture::points += amount; }
}
namespace ue_wrap::game_thread {
template<class F> void Post(F callback) { callback(); }
}
// The script gate, its fact row and the drill's red, as balance_sync.cpp uses them. A watch taken is the body of
// addPoints: fixture::body() is the game having run it.
namespace ue_wrap::script_gate {
struct Call {};
using PostFn = void (*)(const Call&);
PostFn g_post = nullptr;
bool WatchName(int, int, std::nullptr_t, PostFn post) {
    if (!fixture::watchOk) return false;
    ++fixture::watches;
    g_post = post;
    return true;
}
}
namespace ue_wrap::world_identity {
using GameplayFn = void (*)() noexcept;
GameplayFn g_gameplay = nullptr;
int g_listeners = 0;
bool AddGameplayListener(GameplayFn fn) { ++g_listeners; g_gameplay = fn; return true; }
}
namespace coop::dev::state_events_drill {
enum class Lane { Balance };
bool Withholds(Lane) { return fixture::withheld; }
}
namespace fixture {
void body() {
    if (ue_wrap::script_gate::g_post) ue_wrap::script_gate::g_post(ue_wrap::script_gate::Call{});
}
}
#define UE_FACT_FN(ident, ...) namespace { const int ident = 0; }
#define UE_LOGI(...) ((void)0)
#define UE_LOGW(...) ((void)0)
#define UE_LOGE(...) ((void)0)
#include BALANCE_SYNC_SOURCE

int main() {
    using namespace fixture;
    namespace B = coop::balance_sync;
    int checks = 0;
    auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) std::fprintf(stderr, "FAIL: %s\n", message);
        return ok;
    };
    coop::net::Session session;
    B::SetSession(&session);
    watchOk = true;
    B::SetSession(&session);
    B::SetSession(&session);
    if (!check(watches == 1, "a refused watch is asked again, a taken one once")) return 1;
    sendOk = true;
    B::Tick();
    if (!check(attempts == 0, "nothing is sent before addPoints has run")) return 1;
    sendOk = false;
    body();
    B::Tick();
    if (!check(attempts == 1 && delivered == 0, "owed broadcast refused")) return 1;
    sendOk = true;
    B::Tick();
    if (!check(attempts == 2 && delivered == 1 && received == 100, "owed balance retries after refusal")) return 1;
    B::Tick();
    if (!check(attempts == 2, "nothing is owed after the send")) return 1;
    points = -25;
    sendOk = false;
    body();
    B::Tick();
    B::Tick();
    if (!check(attempts == 4 && delivered == 1, "changed balance keeps retrying")) return 1;
    points = 0;
    sendOk = true;
    B::Tick();
    if (!check(delivered == 2 && received == 0, "retry sends latest balance")) return 1;
    body();
    B::OnDisconnect();
    B::Tick();
    if (!check(attempts == 5, "session reset drops what is owed")) return 1;
    readable = false;
    points = 500;
    body();
    B::Tick();
    if (!check(attempts == 5, "unresolved balance is not published")) return 1;
    readable = true;
    B::Tick();
    if (!check(attempts == 6 && received == 500, "unresolved balance stays owed")) return 1;
    readable = false;
    B::SendCurrentToSlot(1);
    if (!check(attempts == 6, "an unreadable connect seed sends nothing")) return 1;
    readable = true;
    B::Tick();
    if (!check(attempts == 7, "an unreadable connect seed leaves the balance owed")) return 1;
    withheld = true;
    body();
    B::Tick();
    if (!check(attempts == 7, "the drill's red keeps no mark")) return 1;
    withheld = false;
    ue_wrap::world_identity::g_gameplay();
    B::Tick();
    B::Tick();
    if (!check(attempts == 8 && ue_wrap::world_identity::g_listeners == 1, "a begun world tells its balance once")) return 1;
    session.side = coop::net::Role::Client;
    writable = false;
    B::ApplyFromHost(42);
    B::Tick();
    if (!check(points == 500 && hud == 0, "client waits for writable save")) return 1;
    writable = true;
    B::Tick();
    B::Tick();
    if (!check(points == 42 && hud == 1 && attempts == 8,
               "client applies pending balance once without broadcasting")) return 1;
    B::SetSession(nullptr);
    std::printf("balance sync: %d checks passed\n", checks);
}

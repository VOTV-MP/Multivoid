// coop/interactables/laptop_camera_words.h -- what the two roles of the laptop cameras' lane share: the words of the
// wire and the queue they wait in, the lit camera and every camera's light, a word's write onto a camera, the aim last
// told, and the [dev] red arms. Private to the lane's own files; the rest of the mod knows
// coop/interactables/laptop_camera.h. Game thread.

#pragma once

#include "coop/net/intent_bucket.h"
#include "coop/net/protocol.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace coop::laptop_camera::words {

namespace wire = coop::net::laptop_camera_wire;
using Payload = coop::net::LaptopCameraPayload;

inline constexpr const wchar_t* kClaim = L"laptop";
inline constexpr uint8_t kPick = 1;  // `changed` of a lit word waiting on the host: its pick was admitted
// What a sender says, on either role: ten a second.
inline constexpr coop::net::IntentBudget kSendBudget{1.0f, 10.0f};

std::wstring NameOf(const Payload& word);
Payload LitWord(const std::wstring& key);
// One camera's word without its values, for the host's own change: they are read when the word goes.
Payload CameraSubject(const std::wstring& key, uint8_t changed);
// What `cam` holds now, under `key`. A name longer than the game lets a player type (the cursed camera's) is cut.
bool CameraWord(const std::wstring& key, void* cam, Payload& word);

struct Queued {
    Payload      word{};
    std::wstring key;           // word.key as a string
    uint64_t     queuedAt = 0;  // the index pass its key came at
};

// Words waiting to go, or to be judged: first in first out, one entry a subject (the lit key, or one camera), so a
// burst is the newest of each.
class WordQueue {
public:
    static constexpr size_t kMax = 64;
    // `newer` joins its subject's entry in that entry's place, or goes last. False when the queue is full.
    bool Push(const Payload& newer);
    // The subject's entry loses these bits: a newer change of them came from elsewhere.
    void Strip(const Payload& subject, uint8_t bits);
    bool HasLit() const;
    bool HasCamera(const std::wstring& key) const;
    bool Empty() const { return items_.empty(); }
    size_t Size() const { return items_.size(); }
    const Queued& At(size_t i) const { return items_[i]; }
    void Erase(size_t i) { items_.erase(items_.begin() + static_cast<std::ptrdiff_t>(i)); }
    void Clear() { items_.clear(); }

private:
    std::vector<Queued> items_;
};

// The lit camera: an actor, and the key it had when it was last told (empty for a camera that had none). Unknown until
// a pick or a word, and no light is touched until then.
const std::wstring& LitKey();
void* LitActor();  // null when it is gone, or not known here
void PickLit(void* cam, const std::wstring& key);
// A word: the key, and this peer's camera of it, or none. The camera lit before goes out.
void TakeLit(const std::wstring& key);
bool LitMoved(std::wstring& key);       // the actor lives and is keyed otherwise than told: the key it has now
void RekeyLit(const std::wstring& key);
void ForgetLit();
// Every indexed camera's `spec` to whether it is the lit one: by the actor while it lives, by the key while it is not
// known here.
void Sweep();
void SetSpec(void* cam, bool on);

struct Aim {
    float x = 0, y = 0, zoom = 0;
    bool operator==(const Aim& o) const { return x == o.x && y == o.y && zoom == o.zoom; }
};
bool ReadAim(void* cam, Aim& aim);
// A word's aim or name onto `cam`, and onto the laptop's widget where that shows the camera.
void ApplyAim(void* cam, const Payload& word);
void ApplyName(void* cam, const Payload& word);
bool Applying();  // the lane's own write is running: its watches stay silent

// The aim last told of the laptop's camera: the remote-control module's keys post on every frame.
bool AimTold(void* cam, const Aim& now);
void TellAim(void* cam, const Aim& now);
void SeeAim(void* cam);  // a pick turns nothing: what the camera shows now is no change

// An index reads a new camera's key at a full pass only: one is asked for, once a camera.
void AskForKey(void* cam);
void ForgetCameras();  // the aim memory and the last ask

// [dev] The red arms: the host judges and logs, and holds the word back.
bool LightOff();
bool JoinOff();
bool Held(uint8_t changed);  // camera_aim_off or camera_name_off holds a change of these bits

// What a peer sent and was refused, both roles.
void Refuse(uint8_t sender, const char* why);
void FlushRefusals();
void ClearRefusals();

}  // namespace coop::laptop_camera::words

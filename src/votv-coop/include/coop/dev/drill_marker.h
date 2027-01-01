// coop/dev/drill_marker.h -- [dev] a drill's reliable ordered marker (ReliableKind::DevDrillMarker).
//
// A two-peer drill that must judge "after the lane's own earlier messages have landed" sends a marker behind them: the
// reliable stream is ordered, so everything the sender sent before the marker has been received before it is. The receiver
// keeps, per tag, the last token and a count. Dropped at the door until a drill enables the module (Enable), and said once
// when one arrives before. Game thread.

#pragma once

#include "coop/net/protocol.h"

#include <cstdint>

namespace coop::net { class Session; }

namespace coop::dev::drill_marker {

// Whose marker it is: one tag per drill.
enum class Tag : uint16_t {
    kChurn = 1,        // the butter churn drill
    kSwitchSmoke = 2,  // the switch drill's smoke arm
    kDoorDent = 3,     // the door drill's dent arms: the host's leaves at the hit, in the token
    kDoorDentJoin = 4, // the same drill's joiner leg: the host's leaves, sent after the joiner's snapshot
    kBulk = 5,         // the bulk transfer's drill
    kCraft = 6,        // the craft drill: the workbench's bench, ask, done and ended words
    kDetector = 7,     // the metal detector drill: the client's counts, behind its checks
    kVending = 8,      // the vending drill: the machine and coin the host names, the reds it says, the client's legs
    kCrematorFuel = 9, // the cremator fuel drill: the machine or can the host names, what it holds, the client's press and forged records
    kClaims = 10,       // the claims drill: the lane's drop word, the verdict's end word, the flood's parts
    kPropActVerb = 11,  // the chest and hive drill: the props the host names, the asks the clients press, the host's states and verdicts
    kGrime = 12,       // the grime twin drill: a client's strokes, sent behind its asks (kGrimeStrokes); the host's judge fences on it; and a joiner's armed word
    kRagdoll = 13,     // the fallen peer's drill: the viewer's go, rise, enough and done words, the sender's get-up and stand words
    kHolidays = 14,     // the holidays drill: the host's word that the set is forced, the client's ready word, the verdict's end word
    kPropActDrill = 15, // the act drill's client-to-host step words: upright, grabbed and the verdict of a step
    kContent = 16,      // the content drill: the host's commands, the clients' reports of the object-content lane's events and the CRCs behind them
    kPropActFire = 17,  // the fire drill: the prop the host names, the words that say the copy is bound, lit and judged
    kPropActPort = 18,  // the ported families' drill: the props the host names, each step's answer, the host's states
    kPicture = 19,      // the custom picture drill: the piece the host names, the names it holds, the client's pick
    kAddComponentProbe = 20,  // the AddComponent probe's measure mode: the host's word naming the box its client measures
    kWindow = 21,       // the bay window drill: the stream position the host marks, the client's report and its hash, the ready and acted words
    kVoiceRadio = 22,   // the voice engine drill's radio arms: the peer's ready word and the listener's go word
    kVoiceTone = 23,    // the voice engine drill's other arms: the speaker's tone, in Hz, as the token
    kPropHealth = 24,   // the prop health drill: the bottle the host names, the health words, the judge and the ended words
    kPropTape = 25,     // the tape drill: the bottle the host names, the health words, the judge, the hand-gone and the ended words
    kMute = 26,          // the mute drill: the legs the host announces and ends, the clients' ready, done and failed words
    kRadioRule = 28,     // the radio rule drill: the legs the host announces, the clients' ready, done and failed words
    kWisps = 29,        // the wisp drill: the host's marker behind a touch or an ignite
    kBirths = 30,       // the creature births' drill: the class and count the host's game bore
    kLaptopPower = 31,   // the computer's power measure: the client's reading, entries and rest words, the host's asks
    kPcPower = 32,       // the computer's power drill: the host's walk, press, ask and leave words, the client's answers
    kHostileWorld = 33,  // the hostile drill's computer leg: the sender's word that it cannot send its flood
    kCheatCreature = 34,  // the cheat drill's creature arm: the guest's point, X then Y as float bits
    kEngineHoles = 36,   // the engine holes drill: the host's go and ack, the guest's leg results
    kPcParts = 37,       // the base computer's loose parts' drill: the step words, the answers and the host's copies
    kStrike = 38,       // the strike drill: the host's points, X then Y then Z as float bits, and both sides' step words
    kPileTake = 39,      // the pile take drill: the peers' words, each token the sender's slot, the word and a value
    kAway = 40,        // the away drill: the guest's states and the host's answers, each token a word in the top byte and a value
    kOpening = 41,     // the opening drill: the peers' step words and the element ids they name, the word in the top byte
    kErie = 42,          // the Erie drill: the Erie the host names, the verdict's end word
    kStateEvents = 43,   // the state events drill: each step's word and its value, and both sides' answers
    kDeadBody = 44,      // the dead body drill: the step words, the word in the low byte and the sender's slot above it
    kEnds = 45,          // the end drill: each step's word in the low byte, its value (an id, a number or flags) above it
    kKerfurConvert = 46,  // the kerfur conversion drill: a step's word in the low byte, its id or reason above it
    kKerfurColour = 47,  // the kerfur colour drill: each step's word in the low byte, its value (a look, an element id) above it
    kSleepEvents = 48,   // the sleep events drill: the host's ready and rest words, slot 1's sleep, wake, dream and forged words
    kSelfEnd = 49,       // the self-ending props' drill: a step's word, the sender's slot and a value
    kCharger = 50,       // the battery charger's drill: a step's word in the top byte, its value below it
    kChildRelease = 51,  // the child release drill: the microwave the host names, the client's step words
    kDiscTake = 52,      // the disc take drill: the disc the host names, the client's grip and the rows it pocketed
    kDeckRow = 53,       // the deck row drill: the client's ready word, the host's play by its generation, the client's answer
    kPlacedEnd = 54,     // the placed end drill: each side's words, the word in the top byte, an element id below it
    kBreakBlast = 55,    // the break blast drill: a step's word in the top byte, an element id or a count below it
    kZeroGravity = 56,   // the zero gravity event's drill: a step's word in the top byte, its value below it
    kAskStuck = 57,     // the ask-stuck drill: a step's word in the top byte, its value below it
    kHole = 58,          // the hole drill: a step's word in the top byte, its value below it
    kChair = 59,         // the chair drill: a step's word in the top byte, its value below it
    kSkinMuffle = 60,  // the skin muffle drill: slot 1's word of what the host's body answers the sound channel
    kRpgHard = 61,     // the RPG fault drill: the guest's result of one arm, the arm in the high byte and the result in the low
    kBucketFill = 62,    // the bucket fill drill: a step's word in the top byte, an element id, a level or a count below it
    kAtvWash = 63,       // the ATV wash drill: a step's word in the top byte, its value below it
    kWheelWash = 64,       // the wheel wash drill: a step's word in the top byte, its value below it
    kFixtureWash = 65,       // the fixture wash drill: a step's word in the top byte, its value below it
    kSoap = 66,          // the soap drill: the host's bar eid and go, the client's count after each use (its number in the top byte)
    kNotebookDrop = 67,  // the notebook drill's drop arm: both peers' step words, the word in the top byte
    kPileTwin = 68,      // the pile twin drill: each peer's step word, the word in the top byte, a count below it
    kConsole = 69,       // the console drill: a step's word in the top byte, the sender's slot below it, a value in the low half
    kModules = 70,      // the module drill: a step's word in the top byte, the sender's slot below it, a value in the low half
    kMicToy = 71,       // the repeater toy's drill: a word in the top byte, a value below it
    kSnowman = 72,       // the snowman drill: a step's word in the top byte, an element id or the step below it
    kEcho = 73,        // the echo drill: the host's tone, clip and end words and the client's answers, the word in the top byte
    kToyVoice = 74,    // the toy voice drill: a word in the top byte, its value below it
    kOil = 75,           // the oil stains' drill: a step's word in the top byte, a stain's place hash or a count below it
    kHexPillar = 76,     // the basalt pillars' drill: the host's mark behind what the guest is then asked about
    kGhostCar = 77,      // the ghost car's drill: the host's mark behind its car's birth and behind its strike
    kChamber = 78,       // the teleport chamber's drill: the host's two marks behind its chamber's and gun's births, each the id
    kRodStrike = 79,     // the lightning rod's drill: the host's mark behind its strikes
    kFiretank = 80,     // the Firetank's drill: a step's word in the top byte, its element id or count below it
    kCamera = 81,       // the laptop camera drill: a word in the top byte, the sender's slot below it, a value in the low half
    kDeskBlast = 82,    // the desk blast drill: a word in the top byte, the sender's slot below it, a value in the low half
    kLightString = 83,  // the strings of lights' drill: the guest's asks are all sent ahead of this; the host's words too
    kPhotoAlbum = 84,   // the photo album drill: a word in the top byte, the sender's slot below it, a value in the low half
    kRide = 85,          // the ride drill: a step's word in the top byte, its value below it
    kWire = 86,          // the wire drill: the host's running number, sent behind what the guest is then asked about
    kFurfur = 87,       // the Furfur drill: the host's order to a slot, the guest's one answer (coop/dev/furfur_drill)
    kLightning = 89,    // the lightning drill: the host's mark behind its strikes
    kBirthsThief = 90,  // the births drill's step thief: the host's mark behind the end of its drive of the pillow
    kStoryTrigger = 95,  // the story triggers' drill: the host's word (top byte) sent behind each cue it caused
    kSkullzone = 96,     // the skull ritual's drill: the host's word (top byte) behind each cue it caused
    kWorldSpeed = 97,    // the world speed drill: the host's word (top byte) sent behind each speed or press it means
    kGuestActs = 98,    // the guest's acts drill: a word in the top byte, an element id, a count or a reason below it
    kLocker = 106,        // the lockers drill: the host's round marks behind its cues, the guest's step words
    kDropper = 107,       // the saucer drill: the host's mark behind what a returning guest is told
    kMadness = 108,       // the combat event's drill: the host's mark behind a guest's shots, and the guest's back
    kArirRep = 109,      // the reputation drill: the host's marker behind what a guest is then asked for
    kOwnRoll = 99,       // the own-roll drill: the host's mark behind each of its acts, and the one that ends a guest's walk or spray
    kVirusScreens = 101,  // the virus screens' drill: the host's mark behind what the guest is then asked to judge
    kGoose = 102,        // the goose drill: a step's word in the top byte, an element id or a count below it
    kStory = 103,        // the story events' drill: the host's mark behind what the guest is then asked about
    kEaster = 104,       // the Easter event's drill: the host's mark behind what the guest is then asked about
    kCount = 110,
};

// kGrime's tokens: the client's last stroke is made and every ask it sent is ahead of this marker on the ordered stream
// (kGrimeStrokes); the client's world is announced and its sweep armed (kGrimeArmed, the join arms).
inline constexpr uint32_t kGrimeStrokes = 1;
inline constexpr uint32_t kGrimeArmed = 2;

// How many markers per tag are kept: a drill that sends a table of numbers (the window drill's signatures) reads them in order, and
// they must not have been overwritten by the time it does.
inline constexpr uint32_t kRing = 1024;

// Turn the door on. A drill calls it when it starts; nothing else reads a marker.
void Enable();

// Send a marker: to the host from a client, to every client from the host, or to one slot from the host. False when the
// session refused it.
bool Send(coop::net::Session& session, Tag tag, uint32_t token);
bool SendToSlot(coop::net::Session& session, int slot, Tag tag, uint32_t token);

// One marker off the wire. A no-op until Enable.
void OnMarker(int senderSlot, const coop::net::DevDrillMarkerPayload& p);

// The last token received under `tag` (0 before any) and how many markers of it have been received.
uint32_t Last(Tag tag);
uint32_t Count(Tag tag);
// The token of the marker received at `index` under `tag` (0-based, in arrival order): 0 before it arrived or once more than
// kRing later ones have.
uint32_t TokenAt(Tag tag, uint32_t index);

// A token whose word stands in its top byte and its value in the low 24 bits, as many drills pack it. FindWord: the value of
// the first kept marker of `tag` with that word, false while none has come.
constexpr uint32_t WordToken(uint8_t word, uint32_t value = 0) { return (static_cast<uint32_t>(word) << 24) | (value & 0xFFFFFFu); }
bool FindWord(Tag tag, uint8_t word, uint32_t& value);

}  // namespace coop::dev::drill_marker

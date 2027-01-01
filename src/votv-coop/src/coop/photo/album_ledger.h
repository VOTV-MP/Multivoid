// coop/photo/album_ledger.h -- the photo album's rules with no engine and no wire in them: what one peer is owed and in
// which order, the pictures that wait to be written, the bytes of lately emptied entries, and the numbers, limits and paces.
// Private to coop/photo.

#pragma once

#include "coop/net/intent_bucket.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <utility>
#include <vector>

namespace coop::album_ledger {

// A peer's own picture takes a number with n % kNumberStep == its slot, so two players who photograph at once never give
// two pictures one number. Fixed at the number of seats: a step that grew as players sat down would repeat a number.
inline constexpr uint32_t kNumberStep = 16;
inline constexpr uint32_t kGuestNumberBound = 32768;  // a guest adds under this number
inline constexpr uint32_t kNumberBound = 65536;      // no number at or past this is believed from anyone
inline constexpr uint32_t kReachPastEnd = 256;       // how far past the album's end a guest's number may stand

// A guest adds a picture while the album, the host's counted, holds fewer pictures than this and fewer bytes of them than
// that; and a guest's print adds its printed copy while the printed copies, the host's counted, stay within a room of their
// own. A print takes none of the pictures' room.
inline constexpr int      kGuestPictureRoom = 256;
inline constexpr uint64_t kGuestPictureByteRoom = 32ull << 20;
inline constexpr uint64_t kGuestPrintByteRoom = 32ull << 20;
inline constexpr uint32_t kGuestPictureBytes = 512u << 10;  // one picture of a guest's
inline constexpr uint32_t kPictureBytes = 2u << 20;         // one picture of the host's

inline constexpr int kArrivalRoom = 16;       // pictures that wait to be written, on a guest
// On the host, from each guest, judged at the door: what is already crossing past it is bounded by the pace's burst.
inline constexpr int kArrivalsPerGuest = 2;
inline constexpr int kKeptEmptied = 32;       // emptied entries whose bytes are kept, for a print that crosses a deletion
inline constexpr int kWordsPerMessage = 32;

// What the host takes from one guest, and the same pace a little slower on the sending side, so that an honest sender
// never meets the bound.
inline constexpr coop::net::IntentBudget kPictureTake{8.0f, 1.0f};
inline constexpr coop::net::IntentBudget kPictureSend{8.0f, 0.9f};
// How fast one guest may lengthen the album: a number of its own a picture at the pace above, and one jump as far as the
// reach lets it. A number whose picture was printed stays used for the life of the save, so numbers are not given away faster.
inline constexpr coop::net::IntentBudget kNumberTake{272.0f, 16.0f};
inline constexpr coop::net::IntentBudget kWordTake{64.0f, 4.0f};
inline constexpr coop::net::IntentBudget kWordSend{64.0f, 3.8f};

// The smallest number of `slot`'s own at or past `atLeast`.
uint32_t NextOwnNumber(uint32_t atLeast, uint32_t slot);
bool     OwnNumber(uint32_t number, uint32_t slot);
bool     NumberInReach(uint32_t number, uint32_t albumEnd);
bool     PicturesHaveRoom(int pictures, uint64_t bytes, size_t more);
bool     PrintsHaveRoom(uint64_t printedBytes, size_t more);

enum class Word : uint8_t { Printed, Deleted };
enum class StreamEnd : uint8_t { Done, Again, Refused };

// What one peer is owed, by number. The words about a number go after its picture, printed before deleted. One picture
// travels at a time, the lowest number first.
class Ledger {
public:
    void OwePicture(uint32_t number);
    void OwePrinted(uint32_t number);
    // A picture that has not started and was not printed is owed no more, and nothing is said about it.
    void OweDeleted(uint32_t number);

    // The picture to start now; false while one travels or none is owed.
    bool NextPicture(uint32_t& number) const;
    void Started(uint32_t number);
    void Ended(uint32_t number, StreamEnd end);
    void Drop(uint32_t number);

    // Up to `max` numbers whose word `w` may go now. `ahead` lets a word overtake its picture, a drill's red arm.
    int  Words(Word w, uint32_t* out, int max, bool ahead = false) const;
    void WordSent(uint32_t number, Word w);

    bool Empty() const { return owed_.empty(); }

private:
    struct Owed {
        bool picture = false, printed = false, deleted = false;
    };
    void Tidy(std::map<uint32_t, Owed>::iterator it);
    bool Travels(uint32_t number) const { return travelling_ && travels_ == number; }

    std::map<uint32_t, Owed> owed_;
    bool                     travelling_ = false;
    uint32_t                 travels_ = 0;
};

// A word said about a picture that still waits, and the connection that said it.
struct Noted {
    Word     word;
    uint32_t from;
};

// A picture that has arrived and waits to be written.
struct Arrival {
    uint32_t             number = 0;
    int                  slot = 0;        // the sender's
    uint32_t             connection = 0;  // the sender's, so a slot's next occupant is not taken for it
    std::vector<uint8_t> bytes;
    std::vector<Noted>   words;
};

class Arrivals {
public:
    // A picture of the same number that waits is replaced, its words with it.
    void Add(Arrival&& arrival);
    bool Has(uint32_t number) const;
    // Notes a word on the waiting picture of `number`, once each; false when none waits.
    bool Note(uint32_t number, Word w, uint32_t from);
    bool Pop(Arrival& out);  // the oldest
    void Clear() { waiting_.clear(); }

    int      Size() const { return static_cast<int>(waiting_.size()); }
    int      From(int slot) const;
    uint64_t Bytes() const;
    uint32_t End() const;  // one past the highest number that waits; 0 when none

private:
    std::deque<Arrival> waiting_;
};

// The bytes of the last kKeptEmptied emptied entries.
class Kept {
public:
    void Put(uint32_t number, std::vector<uint8_t>&& bytes);
    const std::vector<uint8_t>* Of(uint32_t number) const;
    void Clear() { kept_.clear(); }

private:
    std::deque<std::pair<uint32_t, std::vector<uint8_t>>> kept_;
};

// The boot check of these rules: one line, FAIL lines on a defect.
bool RunSelftest();

}  // namespace coop::album_ledger

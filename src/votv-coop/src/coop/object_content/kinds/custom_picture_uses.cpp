// coop/object_content/kinds/custom_picture_uses.cpp -- which of the host's custom pictures are in use (see
// coop/object_content/kinds/custom_picture.h, custom_picture_host.cpp): the ledger of what each live piece names.
//
// A key is IN USE while at least one of the host's live pieces names it: the count is the pieces, not the paints (a piece
// repainted from X to Y moves one count). The host retires a key whose count reaches zero (custom_picture_host RetireKey). The
// map is keyed by the piece's pointer and emptied by the object index's delete event, never by a walk; each entry carries the
// internal index the piece was entered under, since a delete event for another index is a successor's at the same address.

#include "custom_picture_detail.h"

#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>

namespace coop::object_content::custom_picture::uses {
namespace {

// What a piece names, and the internal index it was entered under.
struct PieceUse {
    std::wstring key;
    int32_t      index = -1;
};
std::unordered_map<void*, PieceUse>     g_pieceKey;
std::unordered_map<std::wstring, int>   g_uses;

}  // namespace

bool Move(void* piece, const std::wstring& key, std::wstring& retired, int32_t index) {
    const auto it = g_pieceKey.find(piece);
    if (it != g_pieceKey.end() && it->second.key == key) {
        if (index >= 0) it->second.index = index;   // a successor at the same address: its own index
        return false;
    }
    bool gone = false;
    if (it != g_pieceKey.end()) {
        const std::wstring old = it->second.key;
        if (--g_uses[old] <= 0) {
            g_uses.erase(old);
            retired = old;
            gone = true;
        }
        if (key.empty()) {
            g_pieceKey.erase(it);
        } else {
            it->second.key = key;
            if (index >= 0) it->second.index = index;
        }
    } else if (!key.empty()) {
        g_pieceKey[piece] = PieceUse{key, index};
    }
    if (!key.empty()) ++g_uses[key];
    return gone;
}

bool EnteredAt(void* piece, int32_t index) {
    const auto it = g_pieceKey.find(piece);
    return it != g_pieceKey.end() && it->second.index == index;
}

size_t Count(const std::wstring& key) {
    const auto it = g_uses.find(key);
    return it == g_uses.end() ? 0 : static_cast<size_t>(it->second);
}

size_t Pieces() { return g_pieceKey.size(); }

void Clear() {
    g_pieceKey.clear();
    g_uses.clear();
}

void SelfTest(const std::function<void(bool, const char*)>& check) {
    Clear();
    int p1 = 0, p2 = 0;
    const std::wstring kx = L"0x.png", ky = L"0y.png";
    std::wstring gone;
    check(!Move(&p1, kx, gone) && Count(kx) == 1, "a piece naming a key uses it");
    check(!Move(&p1, kx, gone) && Count(kx) == 1, "a repaint of the same key is not a second use: the count is the pieces");
    check(Move(&p1, ky, gone) && gone == kx && Count(kx) == 0 && Count(ky) == 1,
          "a piece repainted to another key retires the first, which no piece names");
    Move(&p2, ky, gone);
    check(Count(ky) == 2 && !Move(&p1, kx, gone) && Count(ky) == 1, "a key on two pieces survives the end of one");
    check(Move(&p1, std::wstring(), gone) && gone == kx && Count(kx) == 0 && Count(ky) == 1 && Pieces() == 1,
          "a piece that names nothing lets its key go");
    check(Move(&p2, std::wstring(), gone) && gone == ky && Pieces() == 0, "the last piece of a key ends it");
    check(!Move(&p1, std::wstring(), gone), "a piece that named nothing ends nothing");
    Move(&p1, kx, gone, 7);
    check(EnteredAt(&p1, 7) && !EnteredAt(&p1, 8) && !EnteredAt(&p2, 7), "a piece is entered under its own index");
    Move(&p1, kx, gone, 9);
    check(EnteredAt(&p1, 9) && !EnteredAt(&p1, 7) && Count(kx) == 1, "a successor at the same address takes its own index and is no second use");
    Move(&p1, ky, gone, 11);
    check(EnteredAt(&p1, 11) && Count(kx) == 0 && Count(ky) == 1, "a repaint to another key moves the index with it");
    Clear();
    check(Pieces() == 0 && Count(ky) == 0, "a world change empties the ledger");
}

}  // namespace coop::object_content::custom_picture::uses

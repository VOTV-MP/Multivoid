// coop/element/building.h -- the Building Element subclass, a peer of `Prop` under `coop::element::Element`:
// the identity row of a building piece (a nail, a wall, an unfinished wall, a poster). Like a prop it carries
// the actor_save key as its name and the blueprint class as its type name; unlike a prop it has no drive, no
// grab and no pile life, so it is its own type and the prop lane's eid reads never resolve it. Owned by
// `element::BuildingMirrors()`.

#pragma once

#include "coop/element/element.h"

#include <cstdint>
#include <string>

namespace coop::element {

class Building : public Element {
public:
    Building() : Element(ElementType::Building) {}

    // The key the piece was found with when the host made it unique (the name is the key it carries now), empty when
    // it was never re-keyed. A joiner's copy of the piece carries this one.
    const std::string& OrigKey() const { return m_origKey; }
    void SetOrigKey(std::string key) { m_origKey = std::move(key); }

    // Whether the host's wall took damage since this process loaded it: the game's damage body shows a crack of
    // health/100 where a load restores health/maxHealth, so a peer applying the wall's record needs to know which the
    // host's wall shows. Set by the damage watch, never cleared.
    bool DamagedSinceLoad() const { return m_damagedSinceLoad; }
    void SetDamagedSinceLoad() { m_damagedSinceLoad = true; }

    // A digest of the record and damage latch the host last sent to every client for this piece, 0 when none is known to
    // be held: a changed piece whose record digests the same sends nothing.
    uint64_t SentDigest() const { return m_sentDigest; }
    void SetSentDigest(uint64_t digest) { m_sentDigest = digest; }

private:
    std::string m_origKey;
    bool        m_damagedSinceLoad = false;
    uint64_t    m_sentDigest = 0;
};

}  // namespace coop::element

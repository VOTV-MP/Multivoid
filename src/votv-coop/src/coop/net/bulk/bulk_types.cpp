// coop/net/bulk/bulk_types.cpp -- see coop/net/bulk/bulk_types.h.

#include "coop/net/bulk/bulk_types.h"

#include "coop/net/bulk/bulk_log.h"

namespace coop::net::bulk {

bool TypeSpec::SameAs(const TypeSpec& o) const {
    return type == o.type && maxBytes == o.maxBytes && maxRawBytes == o.maxRawBytes &&
           allowDeflate == o.allowDeflate && directions == o.directions && emptyAllowed == o.emptyAllowed &&
           preWorld == o.preWorld && priority == o.priority && sink == o.sink;
}

bool TypeRegistry::Register(const TypeSpec& spec) {
    if (spec.type >= kMaxTypes || !spec.sink || (spec.directions & (kHostToClient | kClientToHost)) == 0 ||
        (spec.directions & ~(kHostToClient | kClientToHost)) != 0) {
        BULK_LOGE("bulk: RegisterType refused a bad spec (type %u)", static_cast<unsigned>(spec.type));
        return false;
    }
    Slot& s = slots_[spec.type];
    if (s.set.load(std::memory_order_acquire)) {
        if (s.spec.SameAs(spec)) return true;
        BULK_LOGE("bulk: RegisterType refused a changed spec for type %u", static_cast<unsigned>(spec.type));
        return false;
    }
    s.spec = spec;
    s.set.store(true, std::memory_order_release);
    return true;
}

const TypeSpec* TypeRegistry::Find(TypeId type) const {
    if (type >= kMaxTypes) return nullptr;
    const Slot& s = slots_[type];
    return s.set.load(std::memory_order_acquire) ? &s.spec : nullptr;
}

TypeRegistry& Types() {
    static TypeRegistry registry;
    return registry;
}

bool RegisterType(const TypeSpec& spec) { return Types().Register(spec); }

const char* ReasonName(Reason r) {
    switch (r) {
    case Reason::Applied:     return "applied";
    case Reason::UnknownType: return "unknown-type";
    case Reason::Direction:   return "direction";
    case Reason::Bound:       return "bound";
    case Reason::Busy:        return "busy";
    case Reason::PreWorld:    return "pre-world";
    case Reason::Crc:         return "crc";
    case Reason::Inflate:     return "inflate";
    case Reason::SinkRefused: return "sink-refused";
    case Reason::Abort:       return "abort";
    case Reason::Leaving:     return "leaving";
    case Reason::World:       return "world";
    case Reason::Malformed:   return "malformed";
    }
    return "?";
}

}  // namespace coop::net::bulk

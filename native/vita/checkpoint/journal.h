#pragma once

#include "../creation/creation.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace dao::vita::adventure::checkpoint {
constexpr unsigned slotCount = 8, maxTicks = 1000000, maxFileBytes = 4u << 20;

struct Identity {
    std::string content; // release or manifest identifier, 32 or 64 lowercase hex digits
    std::uint32_t revision{}; // bump when replay semantics change
    std::array<std::uint32_t,4> seed{}; // initial simulation state
    bool operator==(const Identity &) const;
};

// CRC32 over canonical fields, independent of object layout, host locale
// and padding. Hash gameplay state only. Include sizes before variable
// lists and iterate unordered containers in a stable order.
class Digest {
    std::uint32_t value_{~0u};
public:
    Digest &bytes(const void *source,std::size_t size);
    Digest &word(std::uint32_t value);
    Digest &scalar(float value);
    Digest &text(std::string_view value); // length, then bytes
    std::uint32_t value() const { return ~value_; }
};

// Adapters are templates to avoid linking rendering or physics into the
// storage layer. The input path copies every simulation field exactly.
struct Controls {
    float right{}, forward{}, lookX{}, lookY{}, zoom{};
    bool inspect{}, reset{}, order{};
    std::optional<float> face;
    template<class Input> void apply(Input &input) const
    {
        input.right = right;
        input.forward = forward;
        input.lookX = lookX;
        input.lookY = lookY;
        input.zoom = zoom;
        input.inspect = inspect;
        input.reset = reset;
        input.order = order;
        input.face = face;
    }
};

enum class Kind { tick, pause, key, use, attack, transition };
struct Event {
    Kind kind{};
    Controls controls;
    unsigned key{}, index{}, slot{};
    bool accepted{}; // return value of a direct use or attack
    std::string area;
    bool committed{}; // result of finishing a pending transition
    std::uint32_t stamp{};
};

class Cursor;
class Store;
class Journal {
public:
    explicit Journal(Identity identity,std::optional<creation::Draft> draft = {});
    ~Journal();
    Journal(Journal &&) noexcept;
    Journal &operator=(Journal &&) noexcept;
    const Identity &identity() const;
    const std::optional<creation::Draft> &draft() const;
    unsigned ticks() const;
    // Revision 1 recorded no passive recovery. Migrated journals retain
    // the precise boundary between those inputs and new gameplay.
    unsigned legacyTicks() const;
    void finishLegacyReplay();
    unsigned events() const;
    unsigned bytes() const; // compressed event bytes
    void tick(const Controls &);
    template<class Input> void tick(const Input &input)
    {
        tick(Controls{input.right,input.forward,input.lookX,input.lookY,input.zoom,
                      input.inspect,input.reset,input.order,input.face});
    }
    void pause();
    void key(unsigned button);
    void use(unsigned index,unsigned slot,bool accepted);
    void attack(unsigned index,bool accepted);
    void transition(std::string_view area,bool committed,std::uint32_t stamp);
private:
    friend class Cursor;
    friend class Store;
    struct Data;
    std::unique_ptr<Data> data;
};

// The journal must remain alive and unchanged for the duration of replay.
class Cursor {
public:
    explicit Cursor(const Journal &journal);
    bool next(Event &event);
private:
    const Journal &journal;
    unsigned length{}, offset{}, repeats{};
    Controls controls;
};

enum class Status { empty, ready, incompatible, corrupt };
struct Info {
    Status status{Status::empty};
    std::uint64_t generation{};
    unsigned ticks{}, events{};
    bool hasDraft{}, hasPrevious{}, recovered{};
};
// Derived from a verified journal for local slot browsing. No extra fields
// are serialized and a rejected transition cannot change the displayed area.
struct SlotTitle {
    std::string hero,area;
};
struct SlotSummary {
    Info info;
    SlotTitle current,previous;
};
struct Saved {
    Journal journal;
    std::uint32_t finalStamp{};
    std::uint64_t generation{};
    bool recovered{};
    std::uint32_t checksum{};
};

// Optional acceleration for a fully verified journal. The bytes describe
// entry into the last committed area, before running its arrival scripts.
// They are never authoritative. A missing or stale file costs a replay.
struct Arrival {
    unsigned events{}, ticks{}, stamp{};
    std::vector<std::uint8_t> data;
};

// One writer per slot. Save only at a committed simulation boundary.
// A slot uses two numbered generations under a private local directory.
class Store {
    std::string root;
public:
    explicit Store(std::string directory);
    // Only a caller able to verify and migrate an older simulation can
    // opt into that revision. Content and initial random state must match.
    Info inspect(unsigned slot,const Identity &expected,unsigned legacyRevision=0) const;
    SlotSummary describe(unsigned slot,const Identity &expected,unsigned legacyRevision=0) const;
    std::uint64_t save(unsigned slot,const Journal &,std::uint32_t finalStamp,
                       const Arrival *arrival=nullptr) const;
    Saved load(unsigned slot,const Identity &expected,bool previous=false,unsigned legacyRevision=0) const;
    std::optional<Arrival> arrival(unsigned slot,const Saved &saved) const;
};
} // namespace dao::vita::adventure::checkpoint

// Game access for GTA VI Xbox Series 1.0.2.1 (game_scarlett_master.exe,
// TimeDateStamp 0x6AF783D4, SizeOfImage 0x0B06D000). Every address below is
// documented in plugin/RE.md and checked against the bytes of this build at
// startup; on any mismatch init() fails and the plugin does nothing.
// All calls into the game are wrapped in SEH and must run on the game's
// script thread (the VISE script tick).
#pragma once

#include <cstddef>
#include <cstdint>

namespace ls::game {

// RVAs (ImageBase 0x140000000).
inline constexpr uint32_t kImageSize = 0x0B06D000u;
inline constexpr uint32_t kTimeDateStamp = 0x6AF783D4u;

inline constexpr uintptr_t kRvaPedResolve = 0x0526E340u;          // (const Ped handle*) -> CPed*
inline constexpr uintptr_t kRvaPedGetCreature = 0x05028560u;      // (CPed*) -> crCreature* ([cped + 0xD8])
inline constexpr uintptr_t kRvaRigCompType = 0x0A95DF30u;         // u8 crCreatureComponentRig type index (0x0C)
inline constexpr uintptr_t kRvaRigCompCtor = 0x00885F80u;         // crCreatureComponentRig ctor (writes vtable 0x0667AC30)
inline constexpr uintptr_t kRvaRigCompVtbl = 0x0667AC30u;         // crCreatureComponentRig vtable
inline constexpr uintptr_t kRvaRigCompVtbl0 = 0x00B0AAE0u;        // vtbl[0]: scalar deleting destructor
inline constexpr uintptr_t kRvaRigCompGetType = 0x047B4000u;      // vtbl[11]: returns &kRvaRigCompType
inline constexpr uintptr_t kRvaRigCompLookupSite = 0x04F95115u;   // call PedGetCreature -> creature[type+0xC0] -> [+0x10]
inline constexpr uintptr_t kRvaSetRigFloat = 0x04F95310u;         // (rigComp*, u32 control, float value)
inline constexpr uintptr_t kRvaCrFrameGetFloat = 0x00005D30u;     // (buf, dofs, count, track, control, float* out) -> bool
inline constexpr uintptr_t kRvaRigEvalGetNumber = 0x04DA6C30u;    // reads [rigComp+0x68/+0x70] track 0x2DEEFADD via 0x00005D30
inline constexpr uintptr_t kRvaRecordTable = 0x07C17EA0u;         // pointer to the value-record Swiss table
inline constexpr uintptr_t kRvaLookupRecordRigParams = 0x02BDED10u; // (u32 record) -> Array 2 ({cap, count, RigParamEntry*})
inline constexpr uintptr_t kRvaRigParamApply = 0x05520220u;       // applies RigParamEntry to rigComp via SetRigFloat
inline constexpr uintptr_t kRvaRigParamRemove = 0x01FCAA70u;      // resets scalar RigParamEntry to 0.0f via SetRigFloat

// The game's pool of outfit collections (MISC::_REQUEST_OUTFIT_COLLECTION
// handles: low 16 bits the slot, high 16 its generation). Layout as VISE's
// vise-menu reads it (scarlett_runtime.cpp read_collection_pairs /
// read_collection_appearance): count at +0x4, slots of 0x80 bytes from +0x8;
// a slot's 12-byte request at +0x00, item count at +0x4C, 8-byte pairs at
// [+0x50], generation at +0x78, ready at +0x7B, armed flags at +0x7C/+0x7D.
inline constexpr uintptr_t kRvaOutfitCollectionPool = 0x078A34D0u;
inline constexpr uintptr_t kRvaOutfitCollectionLookup = 0x02772490u; // (u32 coll) -> pool slot* (checks pool RVA)
inline constexpr uintptr_t kRvaOutfitItemCatCount = 0x0AB566BCu;     // u32 count of MetaPed item catalogs
inline constexpr uintptr_t kRvaOutfitItemCatPtr = 0x0AB566C0u;       // MetaPed item catalog array (stride 0x30)
inline constexpr uintptr_t kRvaOutfitItemLookup = 0x00065FB0u;       // (u8 body, u32 item_hash) -> OutfitItem* (+0x18 slot)
inline constexpr uintptr_t kRvaBuildModelOutfitReq = 0x027946F0u;    // (OutfitReq12* out, u64 model, u32 outfit_key) -> out
inline constexpr uintptr_t kRvaRequestOutfit = 0x007A0E80u;          // (OutfitReq12* out, const OutfitReq12* in, u32 owner, ...)

inline constexpr uint32_t kRigTrackNumber = 0x2DEEFADDu;          // crFrame track for RIG0 NUMBER inputs
inline constexpr uint32_t kRigParamFloatType = 0x1856A200u;       // RigParamEntry::track_type for scalar float
inline constexpr uint32_t kLuciaBaseRecord = 0x63C708E9u;         // Lucia's whole-body value record

struct Api {
    uintptr_t base = 0;
    bool ready = false;
};

// Finds the game image and checks every signature. `why` gets a short reason on failure.
// Returns: 1 ok, 0 image not found yet (retry later), -1 incompatible build (give up).
int init(Api& api, char* why, std::size_t why_len) noexcept;

// Reads Lucia's base value record (Array 2: rig parameters) through the game's
// own lookup and checks that its entries carry her 5 known raw control hashes
// and base values. `msg` gets a log line either way. False until loaded and valid.
bool verify_base_record(const Api& api, char* msg, std::size_t msg_len) noexcept;

struct PedRig {
    uintptr_t cped = 0;
    uint32_t ecs = 0;
    uintptr_t creature = 0;
    uintptr_t rig = 0;   // crCreatureComponentRig* (vtable verified)
};

// Resolves a 16-byte script Ped handle to the ped's crCreatureComponentRig.
// False if any step fails or the component is absent; if `why` is non-null,
// writes a short diagnostic reason on failure.
bool resolve_ped_rig(const Api& api, const uint64_t handle[2], PedRig& out,
                     char* why = nullptr, std::size_t why_len = 0) noexcept;

// Re-checks, without natives, that `pr` still describes the same live ped and
// rig component.
bool still_valid(const Api& api, const PedRig& pr) noexcept;

// Reads crCreatureComponentRig state flags (+0xE8 enabled, +0xE9 frame ready)
// and active crFrame DOF count. False only on a memory fault.
bool rig_info(const Api& api, uintptr_t rig, uint8_t& enabled, uint8_t& frame_ready, uint32_t& dof_count) noexcept;

// Reads a RIG0 NUMBER input (raw 32-bit control hash) from rigComp + 0x68
// using crFrame::GetFloat. Returns false only on a fault; sets `present=false`
// if the frame is not ready or no active rig on this ped declares `control`.
bool rig_get(const Api& api, uintptr_t rig, uint32_t control, float& value, bool& present) noexcept;

// Writes a RIG0 NUMBER input on `rig` via crCreatureComponentRig::SetFloat.
// False only on a fault.
bool rig_set(const Api& api, uintptr_t rig, uint32_t control, float value) noexcept;

// The item pairs of outfit collection `coll` (low 32 bits the item hash, high
// 32 the variant), at most `cap`; `count` gets how many there are (it may be
// more than cap). False if the handle is not a live, ready collection or a
// read faults.
bool collection_pairs(const Api& api, uint32_t coll, uint64_t* out, uint32_t cap, uint32_t& count) noexcept;

// Reads the armed 12-byte outfit request from a live outfit collection
// (+0x7B/+0x7C/+0x7D all 1, lo != 0). False if not armed yet or on fault.
bool collection_request(const Api& api, uint32_t coll, uint64_t& req_lo, uint32_t& req_hi) noexcept;

// Looks up an outfit item's MetaPed slot/category hash (+0x18 in COutfitItemCatalog)
// through the game's read-only Swiss table (0x00065FB0). False if unknown or on fault.
bool item_category(const Api& api, uint32_t item_hash, uint32_t& category_out) noexcept;

// Builds and submits a direct kind-4 ped-composition outfit request for
// `model_hash` + composition `outfit_key` (0x027946F0 -> 0x007A0E80, owner=6).
// On success returns the 12-byte request handle (caller must release it with
// MISC::_RELEASE_OUTFIT_REQUEST). False if rejected or on fault.
bool request_model_outfit(const Api& api, uint64_t model_hash, uint32_t outfit_key,
                          uint64_t& req_lo, uint32_t& req_hi) noexcept;

}  // namespace ls::game

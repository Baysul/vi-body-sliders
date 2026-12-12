# How Lucia's body-shape values live at runtime (GTA VI Xbox Series 1.0.2.1)

Static analysis of `game_scarlett_master.exe` (ImageBase `0x140000000`, `TimeDateStamp 0x6AF783D4`,
`SizeOfImage 0x0B06D000`) with `llvm-objdump` and small scanners. Addresses are RVAs.

**VERIFIED** = instructions read directly from the binary. **HYPOTHESIS** = inference not proven
statically. The plugin checks the bytes of every VERIFIED item at startup (`src/game.cpp`, `kSigs`)
and does nothing if any signature or vtable differs.

## 1. Summary

Every Value Record in `[0x07C17EA0]` holds **two separate arrays**:

1. **Array 1 (`+0x14` count, `+0x18` `ValueEntry**`, lookup `0x02BDEC40`):** writes
   `0x833288FB << 32 | runtime_hash` entries into the ped's ECS value store (component `+0xA8`).
   Only gameplay/locomotion threshold watchers listen there — **no `RIG0` deformation rig ever
   reads the `+0xA8` value store**.
2. **Array 2 (`+0x24` count, `+0x28` `RigParamEntry*` of `0x20` bytes each, lookup `0x02BDED10`):**
   writes **raw 32-bit `RIG0` control hashes** directly into the ped's `crCreatureComponentRig` via
   `0x05520220` → `0x04F95310(rigComp, control_hash, value)` (`crCreatureComponentRig::SetFloat`).
   Removing a scalar rig param (`0x01FCAA70`) resets it to `0.0f` via the same `0x04F95310`.

Lucia's body (`deformation`) and fitted-garment (`deformation[2]`) rig groups evaluate **every
frame** in the ped's motion tree (`crmtNodeRig`) and read their `NUMBER` inputs live from
`rigComp + 0x68` (`crFrame`, track `0x2DEEFADD`, id = raw 32-bit control hash).

The plugin does not hook or patch any game code. Each script tick it finds Lucia's ped, resolves
her `crCreatureComponentRig*`, reads each planned control with `crFrame::GetFloat` (`0x00005D30`),
and calls `crCreatureComponentRig::SetFloat` (`0x04F95310`) only for controls whose value differs
from what the active preset/sliders want. Because `0x04F95310` takes the raw 32-bit `RIG0` control
hash directly, all 16 lower-body controls work with no key-mapping table.

## 2. Finding Lucia's `crCreatureComponentRig`

| Step | Evidence | Status |
|---|---|---|
| `0x0526E340(const Ped handle16*)` → `CPed*` | prologue `56 48 83 EC 20 E8 …`, calls `0x004372D0` then `IsA(0x94821659)` | VERIFIED |
| `CPed+0x9C` is the ped's ECS id (used for identity checks) | `0x00FE8964 mov ecx,[rax+9Ch]` | VERIFIED |
| `CPed::GetCreature` (`0x05028560`): `crCreature* = *(void**)(cped + 0xD8)` | `0x05028560 mov rax,[rcx+0D8h]; ret` | VERIFIED |
| `crCreatureComponentRig` type byte at `0x0A95DF30` | `0x047B4000 lea rax,[0x14A95DF30]; ret` (vtable `0x0667AC30` slot 11); initialized to `0x0C` at `0x05935302` | VERIFIED |
| Component lookup on `crCreature*`: `slot = *(u8*)(creature + rigType + 0xC0)`; if `slot != 0xFF`, `rigComp = *(void**)(creature + 8*slot + 0x10)` | `0x04F95115..0x04F9513A`, `0x04632573..0x04632590`, `0x02C6231B..0x02C6233C` | VERIFIED |
| Vtable check: `*(uintptr_t*)rigComp == base + 0x0667AC30` | constructor `0x00885F80` (`0x00885FA2 lea rax,[0x14667AC30]; mov [rsi],rax`), slot 0 = `0x00B0AAE0`, slot 11 = `0x047B4000` (unique in `.rdata`) | VERIFIED |

`0x10 + 8*22 == 0xC0`, so valid `slot` indices are `< 22` (`0xFF` = absent).

## 3. Reading & writing `crCreatureComponentRig`

Layout (all VERIFIED from `0x04F95310`, `0x054F9A40`, `0x04DA6C30`, `0x00005D30`, `0x000F9DF0`):

| Offset | Meaning | Evidence |
|---|---|---|
| `+0x00` ptr | vtable (`base + 0x0667AC30`) | ctor `0x00885FA2`, `vtbl[0] = 0x00B0AAE0`, `vtbl[11] = 0x047B4000` |
| `+0x20` | embedded `crFrameData` (`+0x20` `dofs*`, `+0x50` `u32 count`) | `0x054F9A8D lea r14,[rsi+20h]`; `0x054F9AB2 cmp dword[rsi+50h],0` |
| `+0x68` | `crFrame`: `+0x68` `void* buf`, `+0x70` `crFrameData* frameData` (`&rigComp+0x20`) | `0x04F95347 mov rax,[rdi+70h]; mov rcx,[rdi+68h]`; `0x04F50B70 lea rax,[rdx+68h]` |
| `+0xA8` | staging Swiss table (`+0xA8 cap`, `+0xAC used`, `+0xB0 groups`) | `0x04F953BB lea rbx,[rdi+0A8h]` |
| `+0xB8` | staging table lock (`0x00004B40` / `0x04D9DAB0`) | `0x04F9538C lea rsi,[rdi+0B8h]; call 0x140004B40` |
| `+0xE8` u8 | enabled flag (`1` normal; `0` causes `SetRigFloat` to return immediately) | `0x04F9532C cmp byte[rcx+0E8h],1; jne ret` |
| `+0xE9` u8 | frame ready flag (`1` once `0x054F9A40` built `crFrame`) | `0x04F95335 cmp byte[rcx+0E9h],1; jne slow_path` |

Functions:

| RVA | Signature (Win64) | Behaviour | Status |
|---|---|---|---|
| `0x00005D30` | `bool crFrame::GetFloat(buf, dofs, count, track, id, float* out)` | binary-searches sorted 12-byte `{u32 id; u32 track; u8 type; u8 pad; u16 dword_off}` via `0x001CFE60` for `(track<<32)|id`; reads `buf[dword_off]`; returns false if absent or `0xFFFFFFFF` | VERIFIED |
| `0x04F95310` | `void crCreatureComponentRig::SetFloat(rigComp*, u32 control, float value)` | if `+0xE8 != 1`, returns; if `+0xE9 == 1`, calls `0x000F9DF0` (`crFrame::SetFloat`, track `0x2DEEFADD`) which writes a single aligned 32-bit `vmovss` into `buf[dword_off]` (lock-free); otherwise locks `+0xB8` and stages into `+0xA8` | VERIFIED |
| `0x04DA6C30` | `float RigEvalGetNumber(crFrame* frame, u32 control)` | reads `buf=[frame+0]`, `frameData=[frame+8]`, `dofs=[frameData+0]`, `count=[frameData+0x30]`, calls `0x00005D30` with track `0x2DEEFADD`, returns `0.0f` if absent | VERIFIED |
| `0x02BDED10` | `uintptr_t LookupRecordRigParams(u32 recordHash)` | Swiss-table lookup in `[0x07C17EA0]` returning `&slot+0x20` (`{u32 cap @+0, u32 count @+4, RigParamEntry* data @+8}`) | VERIFIED |
| `0x05520220` | `void ApplyRigParam(RigParamEntry*, rigComp*)` | for `track_type == 0x1856A200`, tail-jumps to `0x04F95310(rigComp, entry->control, entry->value)` | VERIFIED |
| `0x01FCAA70` | `void RemoveRigParam(u32 control, u32 track_type, rigComp*)` | for `track_type == 0x1856A200`, tail-jumps to `0x04F95310(rigComp, control, 0.0f)` | VERIFIED |

### Fast path & unused controls

When `0x02BA9CA0` → `0x054F9A40` builds `crFrame`, it allocates a slot in `rigComp + 0x68` for
every input DOF declared by every rig loaded on the ped and initializes missing `0x2DEEFADD` floats
to `0.0f`. All 16 lower-body controls in `presets/presets.ini` are declared in
`lod0_body_shapes_female`, so all 16 already have allocated slots on Lucia.

The plugin waits until `+0xE8 == 1 && +0xE9 == 1`, and skips any planned control for which
`crFrame::GetFloat` returns `present == false`. As a result, every write hits `0x04F95310`'s
lock-free `vmovss` fast path (`0x000F9DF0`) and never mutates the `+0xA8` staging table.

## 4. Every-frame evaluation & outfit updates

* `RIG0` channel kind `256` (`NUMBER`) is remapped to `0` at load (`0x0152CA60 → 0x05360920 →
  0x05360CF0`). During evaluation (`0x0011B580 → 0x04838B90 → 0x04DA66D0 → 0x04DA6750`), kind `0`
  calls `0x04DA6C30(&rigComp + 0x68, control_hash)` directly. VERIFIED.
* `crmtNodeRig` (`0x04F50910` update, `0x04E29E80 → 0x04E2A030 → 0x0002DEC0 → 0x048B3530` worker
  compose) unconditionally evaluates `deformation` (group `12`, `0xE0E515CF`), `deformation[1]`
  (group `13`, `0x7D75E545`), and `deformation[2]` (group `14`, `0x2865BC8A`) **every frame** with
  no rig-output caching. No dirty flag or refresh native is needed. VERIFIED.
* Outfit/wardrobe apply (`0x01183650 → 0x01184320 → 0x05520220`) and single-record apply
  (`0x02BDE740 → 0x05520220`, including player fitness records such as `0x31167F3D` / `0x6B0CA890`
  driven by strength, calories, and cardio via the fitness table at `[0x09E24FD8]`) write `rigComp`
  through the exact same `0x04F95310` (`SetRigFloat`) path only when outfits/fitness records change,
  not every frame. When an outfit or fitness change writes new base values, `sync_ped` detects the
  mismatch against `o->last`, updates `o->base`, and re-applies the active preset on top. VERIFIED.
* **Simulated cloth caveat (HYPOTHESIS):** group `0` (`identity`, used for cloth rest-pose
  initialization) runs at `0x042A6871` gated by a flag (`test al, 1` at `0x042A6862`). If a
  physics-simulated dress/skirt does not immediately adjust its rest pose after a large preset jump,
  re-equipping the outfit or warping resets cloth.

## 5. Finding Lucia

Each tick, through VISE natives on the script thread (hashes from VISE
`docs/re-deep/player-swap-and-mods-1.0.2.1.md`):

1. `PLAYER::_GET_PLAYER_CHARACTER_HASH(0) == 0xD058819F` (`player_lucia`) → `GET_PLAYER_PED(0)`
   (fallback `PLAYER_PED_ID()`). Verify the model is `player_story000_00` or `player_lucia`.
   Only this path can change the player's outfit. In a live 1.0.2.1 session Lucia's model was
   `0x6B13B6B43F959856` while her persistent character lookup failed.
2. else `PERSCHAR::_IS_PERSISTENT_CHARACTER_ENTITY_READY(0xD058819F)` →
   `_QUERY_PERSCHAR_INDEX_FROM_HASH` → `_GET_PERSCHAR_PED_INDEX` (Lucia as an NPC while playing Jason);
3. else `_GET_PARTNER_PLAYER_CHARACTER_HASH() == 0xD058819F` → `_GET_PARTNER_PED()`;
4. `DOES_ENTITY_EXIST`, then `0x0526E340` → `CPed*` → `crCreature*` → `crCreatureComponentRig*`.

Nothing is cached across frames except the identity `(CPed*, ECS id, crCreature*, rigComp*)` used
to detect respawn/swaps; when it changes, the old memory is never touched again.

## 6. Play as: outfit collections, item slots, and direct composition requests

All RVAs and behaviours below are VERIFIED against `game_scarlett_master.exe` (1.0.2.1) and live
runtime tables; the four function entry points are checked at startup in `kSigs` (`src/game.cpp`).

### Outfit copy natives (`0x01AD8E10(CPed*, u32 coll, u8 mode)`)

All three natives call `0x01AD8E10` with a different `mode`, filtering each worn item through
`IsAppearanceSlot` (`0x011D6060`, sorted `0x28`-byte table at `0x0AB567F8`, count `u16` at
`0x0AB56800`, appearance flag byte at `+0x20`). All 11 identity categories (`heads`, `eyes`,
`eyecaps`, `teeth`, `brows`, `lashes`, `hair`, `fingernails`, `toenails`, hands `0x3817131D`,
feet `0x44925BFD`) have flag `1`; clothing slots (`shirts`, `pants`, `shorts`, `skirts`,
`fullbody`, `bras`, `shoes`, `boots`, `hats`, `eyewear`, jewelry, etc.) have flag `0`. All three
modes copy tints (`+0x2C4/+0x2C8`), overlays (`+0x154/+0x158`), and body float.

| Native | Hash | Mode | What it copies |
|---|---|---|---|
| `MISC::_COPY_APPEARANCE_OF_PED_TO_OUTFIT_COLLECTION` | `0xC4A66B60B1AB2291` | `0` | Appearance items only (`IsAppearanceSlot == 1`; drops clothes) |
| `MISC::_COPY_PED_BASE_OUTFIT_TO_COLLECTION` | `0x01905CE10F8F2159` | `1` | Clothes only (`IsAppearanceSlot == 0`; drops face/hair/skin) |
| `MISC::_COPY_PED_OUTFIT_TO_COLLECTION` | `0xB50C7619AE6B8700` | `2` | All items (appearance + clothes) |

### Collection pool & item catalog

| RVA | Meaning | Status |
|---|---|---|
| `0x078A34D0` | `g_OutfitCollectionPool`: `u32 slots` at `+0x04`, `0x80`-byte slots from `+0x08`; per slot: 12-byte request at `+0x00..+0x0B`, kit hash at `+0x10`, item count at `+0x4C`, 8-byte pairs pointer at `+0x50`, `u16 gen` at `+0x78`, `u8 ready` at `+0x7B`, armed flags at `+0x7C/+0x7D` | VERIFIED |
| `0x02772490` | `OutfitCollectionLookup(u32 coll) -> slot*` (checked in `kSigs` to verify `0x078A34D0`) | VERIFIED |
| `0x0AB566BC` / `0x0AB566C0` | `COutfitItemCatalog` count (`u32`, 2 in 1.0.2.1) and array pointer (stride `0x30`, `is_ready` at `+0x28`) | VERIFIED |
| `0x00065FB0` | `OutfitItemLookup(u8 body, u32 item_hash) -> OutfitItem*` (tail-jumps to read-only Swiss lookup `0x03E24460`); `u32` slot/category hash at `[item + 0x18]`, tags array at `[item + 0x30]` | VERIFIED |

`MISC::_REMOVE_OUTFIT_COLLECTION_ITEMS_WITH_TAG` (`0x027A4A80`) matches `[item + 0x30]` (tags),
not `[item + 0x18]` (slot/category). To repair a car-trunk wardrobe change, the plugin copies
Lucia's current clothes with mode `1` (`COPY_PED_BASE_OUTFIT_TO_COLLECTION`), removes any remaining
identity-slot items via `item_category()` (`0x00065FB0` → `+0x18`) + `MISC::_REMOVE_OUTFIT_COLLECTION_ITEM`
(`0x015459341C6A1F83`), and inserts the active character's saved identity pairs.

### Direct ped-composition outfit requests

| RVA | Signature (Win64) | Behaviour | Status |
|---|---|---|---|
| `0x027946F0` | `void* BuildModelOutfitReq(OutfitReq12* out, u64 model_hash, u32 outfit_key)` | Looks up `CBaseModelInfo` (`0x000BF810`) and composition entry in `g_PedCompositions` (`[0x078A9640]` via `0x00DDDF80`, matching `[entry+0x00] == outfit_key`); builds kind-4 12-byte request or writes `g_DefaultOutfitRequest` (`{lo=0, hi=0xFF030025}`) on failure | VERIFIED |
| `0x007A0E80` | `void RequestOutfit(OutfitReq12* out, const OutfitReq12* in, u32 owner, const void* z16, const void* z32a, const void* z32b)` | Validates and starts streaming `in` (`owner=6`, acquiring `0x07895A98` internally); copies `in` to `out` on success or `g_DefaultOutfitRequest` on failure | VERIFIED |

Each `0x20`-byte entry in `g_PedCompositions` stores `{u32 outfit_key @+0x00, u32 variation_hash @+0x04, ...}`:
- `cs_mandy` (composition `0xD7C0CDFF`, entry 1 — default bikini/swimsuit): `outfit_key = 0x022CF4F6`, `variation = 0x181B1544`.
- `cs_vicki` (composition `0x13EE48C8`, entry 1 — default shorts/crop tank): `outfit_key = 0x31979DC0`, `variation = 0x8999E3BC`.

Each switch requests the composition again. The plugin polls the 12-byte request with
`MISC::_HAS_OUTFIT_REQUEST_LOADED`, applies it with `INVENTORY::_APPLY_INVENTORY_ITEM_TO_PED`,
checks for the character's head, hair, top and bottoms, then releases the request with
`MISC::_RELEASE_OUTFIT_REQUEST`. During an in-game Mandy → Vicki → Mandy test, reapplying a
cached collection reported success with only 31 of Mandy's 36 items present. Requesting her
composition again restored all 36. Collections are still used to restore Lucia's original
look and to handle changes of clothes.

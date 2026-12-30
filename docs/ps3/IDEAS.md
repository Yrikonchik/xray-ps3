# PS3 demo ideas portfolio (not implemented)

A parking lot for small and medium optimisations, mostly RSX memory reclaim and
tree/bind performance. Nothing here is committed to a step; measure on the host
before turning an idea into one. Estimates are for `l01_escape` unless noted.

## Current RSX ledger (after step 69)

| item | approx. RSX |
|---|---:|
| level geometry (VBs, merged + tree index buffers) | 50.5 MiB |
| 304 level textures (diffuse + lightmaps) | 100.2 MiB |
| 28 detail maps | 22.7 MiB |
| sky cube | 0.75 MiB |
| 2 x 1280x720 colour + depth display buffers | 10.5 MiB |
| static tree bake (step 69): 16,348 KiB vertices + 2,086 KiB indices | 18.0 MiB |
| **total / free of 256 MiB** | **~203 / ~53 MiB** |

53 MiB is comfortable for the next demo/subsystem items (audio, A-Life and
game-loop work is mostly system RAM/SPU, not RSX), but not for a full
`xrRender` target suite without streaming or reclaiming memory.

## RSX memory reclaim / budget ideas

| idea | estimated saving / cost | effort / risk | notes |
|---|---:|---|---|
| Rebuild the original tree vertex/index buffers for **unbaked models only** | With the current 16 MiB bake: 10,205 KiB vs 10,908 KiB vertices + 1,007 vs 1,067 KiB indices = **~0.75 MiB**. If more/large models are baked later, up to **11.7 MiB** (the whole original tree buffer) can be freed. | medium / medium | Current selection bakes 79 small models (18,009 of 279,266 source model vertices), so today it barely pays. Needs `TreeModel` dst vertex/index remapping, `TreeDraw` offset fixups and updating the tree-model checks; do it when the bake covers larger models or memory gets tight. |
| Raise `kTreeBakeBudgetBytes` 16 -> 24 MiB | Costs ~9 MiB (8 MiB vertices + ~1 MiB per-instance indices), leaves ~44 MiB free; host model predicts ~20% fewer close-zoom tree draws | low / low (one constant, plus budget check) | Choose only after checking the close-zoom draw loop/GPU balance; 32 MiB was deliberately rejected for headroom. |
| Compact baked vertex 32 -> 24 bytes (pack prelit colour as UBYTE4/8-bit) | Saves ~4 MiB at the 16 MiB budget (~25%), ~16 MiB if all trees were baked | medium / medium | Requires `GCM_VERTEX_DATA_TYPE_U8` colour fetch, normalisation/scaling in `tree_baked.vcg` and a lighting-banding check against the 32-byte float path. The 32-byte layout is simple and already verified. |
| Lazy-load / evict detail maps by material or visibility | Up to most of the 22.7 MiB (27 non-terrain maps ~18.7 MiB) if many are not visible at once | high / medium | Current demo uploads all 28 used maps at load. Needs a small texture residency cache and per-draw detail handles; conservative initial version can keep terrain + tree maps always resident. |
| Stream/evict level diffuse + lightmap textures per sector/portal | Biggest pool: 100.2 MiB of level textures | high / high | The real `CResourceManager`/`CLevel` solution. Needs sector/portal traversal first and load-time/upload-stall measurements; not a small demo patch. |
| Trim/compress level textures (drop unneeded mips, DXT1 where alpha unused, smaller lightmap pages) | Potentially several MiB to tens of MiB | medium / medium | Visual/LOD trade-offs; measure which textures have unused alpha or oversized mips first. Lightmaps use alpha for luminance, so they cannot simply drop alpha. |
| Compact level vertex stride or split layouts by material | Level VBs are ~31.9 MiB (1,165,444 x 28 B) | high / medium | PSL1GHT exposes only F32/U8 vertex fetches; s16 UV/lmap attributes would need a custom RSX layer or per-field packing; low priority. |
| Bake all trees and drop the original 40-byte tree buffers | Up to 11.7 MiB source buffers freed, but all-instance baked cost at 32 B is ~71 MiB + ~3 MiB indices | high / high | Needs a larger/different memory plan and loses the current per-model fallback; only if tree draw cost must be pushed much further. |
| Render-target budget before full `xrRender` | One 720p RGBA8 RT ~3.5 MiB; RGBA16F ~7 MiB; 1024 D32 shadow ~4 MiB; bloom/HDR/post suite ~20-40 MiB | design item | 53 MiB can hold a small pass or two, not a complete shadow/HDR/post stack alongside multiple levels. Decide streaming/eviction before adding targets; keep the RSX ledger current. |

## Tree / draw / bind performance ideas

| idea | expected effect | effort / risk | notes |
|---|---:|---|---|
| Coalesce visible tree runs (step 69, done) | Close-zoom draw loop 12.8-43.0 -> 4.97-14.44 ms; default orbit tree draws 488 -> ~399 prediction (actual total 1,106-1,393, draw loop 4.21-4.69 ms) | done | Per-instance culling and triangle counts are preserved. |
| More bake budget / compact vertex format (above) | More of the remaining 1,488 unbaked instances (large leaf models) join baked runs | low-medium | The remaining unbaked models were skipped by the savings/MiB ranking because their compact vertices/instance are large; measure close-zoom draw loop first. |
| Re-sort/cache tree material state | Fewer diffuse/detail/alpha binds (baked groups already bind once per model group) | low / low | Current default/close binds are dominated by the level pass (~600-700); measure per-pass bind counts before changing. |
| Sector/portal or hierarchical tree culling | Fewer tree instances/triangles in dense views | high / medium | Needs MT1 hierarchy/sector data; the level is open forest, measure host visible-fraction first. |
| Host-visible tree distance/SSA threshold A/B | Fewer far small tree draws/triangles | low / low, but engine-policy change | `r__ssa_discard 3.5` is the shared engine rule; a demo-only cap would need a visual pop check and DEMO.md entry. |
| Per-instance MT11 LOD windows for close zoom | More detail near, more triangles | high / trade-off | Still deferred: the 0.45 orbit picks coarsest 100%; close-zoom visibility needs an upload and budget measurement first. |

## How to use this list

1. Put the budget/estimate in the current month's `docs/ps3/log/YYYY-MM.md`
   (and update `CURRENT.md`) before implementing a candidate.
2. Prefer ideas that reclaim memory without changing visuals (tree buffer
   rebuild, lazy maps, geometry remap) before raising budgets.
3. Keep `docs/ps3/DEMO.md` updated for every shortcut and mark the source with
   `// PS3-DEMO:`.


## Audio / UX / visual-range ideas

| idea | notes |
|---|---|
| Runtime volume controls (slider or pad button combinations, per category) | The current demo balance is hard-coded in `ps3/demo/main.cpp` (`kAmbientVolumeScale = 0.6`, `kStaticFliesVolumeScale = 0.5`) because those values were a personal listening preference after the 2026-12-30 hardware run, not engine behaviour. A future pass could expose category volumes (master / effects / music / ambient / level sounds) through an on-screen or pad-combo control and store them, replacing the demo constants. Parked by the user for later; not scheduled now. |
| Runtime fog / draw / culling distance control (performance vs render-distance option) | The demo hard-codes `kFogDistanceScale = 0.7` (1,692 m, near 144 m, far 1,675 m) and culls bounding spheres wholly beyond `fog_far`; the 2,000 m tree cap is also fixed. A future pass could expose a user-selectable draw/culling distance (quality preset or slider, productivity -> longer render distance) tied to the fog far plane and tree/level cull radii, with the chosen value saved. Also parked by the user for later; not scheduled now. |

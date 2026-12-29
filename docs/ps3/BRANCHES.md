# Branches

Two things are being built here and they have different rules.

- `master` - the port proper. Small verified steps, no shortcuts, upstream
  patches only when they are correct for every platform. This is the branch a
  real OpenXRay-on-PS3 port would eventually live on.
- `ps3-demo` - a deliberate, time-boxed experiment: get something from a real
  copy of the game onto the screen. Shortcuts are allowed *here only*, and each
  one must be marked so it can be found and replaced.

Consolidation finished on `master` (milestone 4 closed, memory numbers real,
init at 2.04 s, LZO in both directions verified). `ps3-demo` starts from that
commit.

## Rules

1. **Shared code lands on `master` first.** Anything that is not a shortcut -
   the level-format reader, RSX helpers, filesystem work, memory budgets - is
   written on `master`, verified, committed there, and only then merged into
   `ps3-demo`.
2. **`ps3-demo` merges `master` into itself, never the other way round.** If a
   fix made on `ps3-demo` is worth keeping, it is rewritten on `master` as a
   normal commit (without the shortcut it was carrying) and then merged down.
   `git merge ps3-demo` on `master` is not allowed.
3. **One deliberate escape hatch.** The single exception is for a dependency
   that cannot be ported in reasonable time (LuaJIT is the obvious candidate:
   its PPC64 JIT does not exist and the interpreter needs the `Externals`
   tree). If that happens, the shortcut is developed on `ps3-demo`, and if the
   result turns out to be the right answer for the port too, it is merged
   `ps3-demo -> master` **once**, with the shortcut documented in
   `docs/ps3/CURRENT.md` and the current month's `docs/ps3/log/YYYY-MM.md`
   first. Anything else stays on the demo branch.
4. **The submodule pointer is the same on both branches**, and it always points
   at a commit of the `ps3` branch inside `openxray/`. A demo-only submodule
   commit would make the two trees impossible to compare.
5. **Mark every shortcut** with `// PS3-DEMO:` next to the `// PS3-STUB:` ones,
   and list it in `docs/ps3/DEMO.md` (what is faked, what it costs, what
   replaces it). A shortcut without an entry is a bug.

## Module boundary for the demo

The demo needs to read `level`, `level.geom`, `level.cform` and friends long
before `xrRender` exists. That reader must not be demo code: it lives in
`ps3/geom/` on `master`, compiles for the PS3, and is unit-checked against a
real level. The demo branch only supplies the *presentation* (RSX buffers,
camera, no lighting).

Same rule for anything else the demo needs: if it is real work, it is master
work.

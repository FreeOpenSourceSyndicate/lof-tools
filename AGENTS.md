# AGENTS.md - project knowledge for future agents

Read this first. It records everything a new agent needs to continue this
project after a workspace reset or a handover.

## What this project is

`lof-tools` is a collection of tools to modify the old DOS game **Legend of
Faerghail** (reLINE Software, 1990). It is C++ (C++17), built with CMake, with a
Qt6 Widgets GUI.

The sibling repo <https://github.com/FreeOpenSourceSyndicate/lof2> recreates the
game and contains a lot of decoded format knowledge. **We do not contribute to
lof2**, but its `docs/` and `port/char.*` are the authoritative reference for
the data formats. Do not re-derive what it already documents; cite it instead.

Deliverable so far:

| Binary              | Source | Purpose |
|---------------------|--------|---------|
| `lof-tools`         | `src/gui`   | Qt6 GUI (menu shell + sanitizer + character editor + save-game editor) |
| `lof-cli`           | `src/cli`   | headless sanitizer + character/save dump |
| `lof-tests`         | `tests`     | unit tests over `testdata/` |
| `lofcore` (static)  | `src/core`  | reusable data model + cheat-protection logic |

## Build

```sh
sudo apt install build-essential cmake qt6-base-dev   # once
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
```

Qt6 is optional; without it only `lof-cli` and `lof-tests` are built.

A fresh workspace may have no toolchain at all: check `which cmake` first, and
if it is missing run the `apt install` line above (needs `sudo`). `pkg-config` is
not installed either, so compile ad-hoc GUI test programs against the Qt
include dir directly (`/usr/include/x86_64-linux-gnu/qt6` plus its
`QtWidgets`/`QtGui`/`QtCore` subdirs, `-lQt6Widgets -lQt6Gui -lQt6Core`), and
link the generated `moc_*.cpp` for the classes you touch. Note that
`python3 -m cmake` does **not** work here -- it fails with "No module named
cmake" while leaving the old binary in place, so a stale `build/lof-tests` can
silently report a passing run. Always confirm the binary timestamp moved.

### GUI shell

`MainWindow` is a tabbed shell: **File > Open** loads one file into every
`ToolPanel` tab (`SanitizerPanel`, `CharacterEditorPanel`, `SaveEditorPanel`);
tools never open files themselves. A tool that writes the file emits
`ToolPanel::file_changed`, and `MainWindow` reloads every *other* tab from it
(the writer refreshes itself). The character editor's field groups live in
`src/gui/flow_layout.h` (`FlowLayout`), which packs them into as many rows as the
width allows so narrowing the window adds rows instead of a horizontal
scrollbar; the scrollbar only appears when one group cannot fit a row alone.

The save-game editor double-clicks a party member to ask `MainWindow` to switch
to the character editor on that slot (`open_character_editor_slot` ->
`CharacterEditorPanel::select_slot`). Keep cross-tool jumps routed through the
window, not through direct panel-to-panel calls.

## Task 1 (done): cheat-protection sanitizer

Checks whether the game's cheat protection would flag the open file (or any
character) and repairs it. Shown as the **Sanitizer** tab; the file is opened
from the main window. Reusable parts live in `src/core` for the editors.

### The cheat protection (fully decoded, verified)

**Checksum algorithm** (the engine's routine at image offset `0x1BF18`, far-
called `0x1BF1:0x0008`; verified on 23/23 ROST records and every save):

```
acc = 1
for i in 0 .. n-1:
    c = data[i]; if c == 0: c = 1
    if i even: acc += c   else: acc ^= c
return acc & 0xFFFFFFFF    # stored little-endian
```

**ROST/ROST**: one count byte, then N records of 414 bytes. Each record is a
410-byte character struct plus a 4-byte little-endian checksum of those 410
bytes. Mismatch -> the engine sets char byte `+0x0C = 0xFC` (asm `0x2A1F6`).

**Save games (GAMES/GAMEn)**, 13134 bytes total:

```
off 0      : 4-byte header {00 'F' 'O' 'L'}
off 4      : 6 party characters, 410 bytes each (ends at off 2464)
...        : further game state (map cache, ...)
off 0x9a2  : byte  ones digit of the party's dungeon id
off 0x9a4  : byte  tens digit of the party's dungeon id
off 0x9a6  : byte  party facing (0=N .. 3=W)
off 11834  : 4-byte little-endian checksum of bytes [0, 11834)
off 11838  : 1296-byte (36x36) map region, NOT covered by the checksum
```

The party's dungeon id is split into two decimal digits; the engine composes the
map name `DNGS\DNG%01d%01d` from tens and ones (asm `0x4bb35`). `SaveGame`
exposes it as a single value `location() == tens*10 + ones` and `set_location()`
re-splits it; `facing` is 0..3. Both live inside the checksummed region, so the
editor changes them through `CharacterDocument`, whose `save()` recomputes the
whole-file checksum (see `serialize_save()`).

The engine validates the whole-file checksum at asm `0x1C823`: it checks the
magic (`0x1C814` `cmp es:[bx],0x4600`; `0x1C81B` `cmp es:[bx+2],0x4C4F`), then
`mov ax,0x2E3A` (11834), `push es`/`push bx`, `lcall 0x1BF1,8` (the *same*
routine as the ROST checksum) and compares the returned `DX:AX` with the stored
`[bp-0x51a]/[bp-0x518]`. A mismatch prints " is not a valid game:" and refuses
the file. Party characters carry the same `0xFC` tamper byte at `+0x0C`, acted
on at asm `0xB0CB`. The engine's own save loader is at asm `0x1C952`.

`testdata/` holds the verified fixtures: `ROST1.cheat`, `ROST2.banked`,
`GAME1` (Temple, loc 5), `GAME4` (Cyldane, loc 0). The known-good ROST trailers
are asserted in `tests/test_core.cpp`.

## Character struct offsets (410 bytes)

Fully decoded and verified: every field below reproduced the maintainer's
hand-made character sheet byte-for-byte for seven characters (Siegurd, Conan,
Tuck, Lara, Laladil, Mirakulix, Morgana) and cross-checks against the shipped
saves. The authoritative, complete map is
[`docs/character-format.md`](docs/character-format.md); the code of record is
`src/core/character.h` (`char_off`). Key fields:

| off | size | meaning |
|----:|-----:|---------|
| 0x00 | byte | present (non-zero = slot in use) |
| 0x01 | 14 | NUL-terminated name |
| 0x0C | byte | tamper flag (`0xFC` = engine thinks this char is edited) |
| 0x17 | byte | level / rank |
| 0x18 | byte | sex (0 female, 1 male) — lof2 calls this "class flag"; see the note below |
| 0x19 | byte | alignment (0 lawful, 1 chaotic) |
| 0x1a | byte | race (0 Human .. 5 Half-Orc) |
| 0x1b | byte | profession 0..11; **12 = NPC** (recruited from a template) |
| 0x1e | byte | total defence / armour class (engine-recomputed; read-only) |
| 0x20/0x22 | word | max / current HP |
| 0x25/0x27/0x28/0x2b/0x2d/0x30/0x32/0x34/0x36 | bytes | the nine skills, in the sheet builder's read order (Negotiating, Attack, Defence, Concentration, Pick-pocketing, Stalking, Trap detecting, Trap disarming, Lock picking) |
| 0x44..0x48 | bytes | Con, Str, Dex, Int, Wis |
| 0x64/0x66 | word | max / current carried weight (shown /10) |
| 0x68/0x69 | byte | max / current MP |
| 0x6a | byte | learned-spell count (**stored**, see below — never recompute) |
| 0x6b | byte | used inventory-slot count |
| 0x6c | dword | experience (signed) |
| 0x70 | byte | rations |
| 0x72 | dword | gold (purse) |
| 0x76 | dword | gold (deposit / bank) — not in lof2 |
| 0x7a | 8 bytes | language flags (one per language) — **non-zero means known**, the stored value is not always 1 |
| 0x82 | 192 | 48 inventory slots x 4 bytes (item, equipped, charges, condition) |
| 0x142 | 68 | **34** spell slots x 2 bytes (spell index, casts), 0x142..0x185 |

### The spell array is 34 slots, and `0x6a` is not derived

Two independent proofs for the width:

* the engine's scan loop bounds itself with `cmp word ptr [bp-0x34], 0x22`
  (0x22 = 34) while indexing `es:[bx+si+0x142]` with `bx = slot*2`
  (asm `0x1387D` / `0x1389E`);
* `0x142 + 34*2 = 0x186`, exactly where the next field starts — the engine
  reads `es:[bx+si+0x186]` (asm `0x29195`), so 34 slots fill the gap exactly.

`0x6a` is a **stored** byte, not a count of the array. The engine raises it when
a spell is learned and never lowers it when a spell is spent: on the last cast
it only zeroes that slot's spell index (asm `0x12A5E`) and leaves `0x6a` alone.
The spell-list screen iterates `0x6a` entries (asm `0x2673F`), so a character
can show a learned spell whose slot id is 0 and whose casts are 0. Consequences
for the editors:

* never recompute `0x6a` from the array — doing so silently drops spells the
  game still lists (this was a real bug, fixed in `CharacterForm::apply`);
* the editor exposes `0x6a` as its own field and marks counted-but-blank slots
  as "(spent)" so they are not mistaken for free slots.

Real example: `GAME1` slot 3 (Laladil) has `0x6a = 1` with the whole spell
region zeroed — one learned spell, fully spent.

### Profession byte 12 marks an NPC (a template-filled member)

The profession name table has exactly **12** entries, 0..11 (`LOF.EXE` 0x41e98;
`kProfessionCount == 12` here). The routine that fills a party slot from a
class template writes the constant **12** into the profession byte:

```
1DAA2: mov es, [0xb036]                       ; party image being filled
1DAA6: les bx, es:[0x30]
1DAAB: mov byte ptr es:[bx+si+0x1b], 0xc      ; profession := 12
```

`si` is `0x19a * slot` (the `imul word ptr [bp+0xa]` just above), so this is the
party record's profession byte, and 0x19a == 410 is our `kCharSize`. Because 12
is one past the table the party panel runs off the end and draws two `?` glyphs —
lof2 matched that against the oracle screenshot
(`docs/notes-maintainer-town.md`, "Out-of-range profession").

**Why "NPC" and not merely "off-table".** The value is the game's marker for a
recruited NPC, established three ways:

- The engine's NPC/monster data files are `SYST/NSC<dd>` — `NSC` is the 8.3
  spelling of NPC (lof2 `docs/blockers/A.md` calls it the "NPC/monster table").
- Every engine reader that indexes a per-profession table guards the index with
  `cmp ..., 0xb` / `ja` and sends 12+ down a separate path, so the engine treats
  it as a class of its own rather than a bad index (asm `0x26501`, `0x2A660`).
- Real data matches: `testdata/ROST.user` carries Siegurd with `profession=12`
  and an all-zero stat block, the signature of a template-filled recruit.

It is normal game state, never corruption — the sanitiser must not "repair" it.

**Every profession picker must offer 12 as a choice.** Iterate
`kProfessionChoiceCount` (== `kProfessionCount + 1`) and label entries with
`profession_choice_name()`, not the 12-entry `profession_name()`. Offering only
0..11 leaves the combo with no item for an NPC, so a roster that holds one cannot
be given a different NPC — and a future picker that mapped an unknown value back
to index 0 would rewrite the marker on the next save of any unrelated field.
`test_nsc_marker` asserts the range covers 12 and that every entry has a real
label.

The routine is a **whole slot fill**, not just this byte. It writes `+0x18`
(from the template's `+0x4c`), `+0x1c`, `+0x1d`, `+0x1e`, `+0x20`/`+0x22` (HP
from a roll at `0x1DA40..0x1DA89`), `+0x4e`=100, `+0x50`=0, `+0x56`, `+0x64` =
**0x1324**, `+0x70`, `+0x142`, `+0x143`, `+0x10`, and finally **`present = 1`**
at `0x1DCB3` before returning at `0x1DCBB`. The rest of the record stays zero,
which is exactly what the shipped recruit looks like:

```
testdata/GAME1 slot 2 "Siegurd":  present=1  level=0  profession=12  defence=90
  hp=96/96  0x64=0x1324  str/con/dex/int/wis=0 0x11=0 0x60=0 0x76=0 0x7a=0
```

Note that lof2's `docs/GUESSWORK.md` (G-018) still lists "a later finalize step
sets `present`=1 and the NSC class fields (`+0x18`=1, `+0x1b`=12, `+0x1e`=90,
`+0x64`=36) — that finalize is **undecoded**". The writes above are that step:
`0x64` is the word `0x1324` (= 4900, so its low byte is 36), the same routine
sets `present` and the class fields, and the values match the shipped record
byte for byte. (The disassembly has ~17 desync gaps inside this range, so treat
it as "the writes we can read", not a complete transcription.)

**What is safe to say:** 12 is written by the template-fill path, the table ends
at 11, the game draws `??`, and such a member has a zeroed stat block. That is
why `Character::is_nsc()` is a useful test and why the sanitizer must treat the
value as normal, not as corruption (`test_nsc_marker`).

**What is NOT established — do not claim it:** the purpose of the
`0x264BD` test (`cmp byte ptr es:[bx+0x1b], 0xc`). It sits inside a counting
loop — `0x264B6` tests `+0x6a` (spell count), and `0x264C4` bumps a 32-bit
counter that is then compared against 2, 3 and 4 — and what that loop counts is
undecoded. In particular do not write that 12 "skips the numeric sheet fields"
or "selects the NPC combat path"; the `??` glyphs are explained by the table
running off its end, and lof2's own note calls the combat/equip behaviour a
property of the zeroed stat block, not of this branch.

"NSC" in lof2 names the `SYST/NSC<dd>` NPC/monster record table
(`docs/blockers/A.md`) — it is the 8.3 spelling of NPC, so lof2's word and ours
mean the same thing. Our `kNscProfession` / `is_nsc()` name the profession byte
value that marks such a member; keep the identifier for continuity, but write
"NPC" in prose and UI.

**lof2 cites `0x190FF` and `0x195CF` for this flag. Neither address exists in
`analysis/lof.asm`** (it only contains reached code), so those two are
unverifiable and must not be relied on.

### `0x18` is sex, not lof2's "class flag"

lof2 calls `0x18` a class flag (1 = PC, 2 = monster) because the one reachable
write, `0x1DB96`, copies the class record's `rec[0x4c]` there, which is 1 for a
PC template and 2 for a monster. For an actual party member it is the sex:
across every present character in `GAME1`, `GAME4` and the shipped rosters the
byte is only ever 0 or 1 and it tracks the character's sex. Player-chosen names
can contradict it (two different `Conan` saves hold 0 and 1), so names alone
prove nothing — but nothing in the data ever produces a 2. **Left as sex.**
Changing this needs a sex-display asm site, which has not been found.

## Rule: edits must be surgical

Save files and rosters contain bytes whose meaning is unknown, and many bytes
that look free are not (the name field keeps junk after its NUL; language flags
hold values other than 1). A tool must therefore never rewrite a whole record or
a whole file.

* `apply_character_diff(dst, original, edited)` in `character.h` copies only the
  bytes that differ, and is what `CharacterForm::apply()` uses: the form snapshots
  the record at `load()` and applies widget values to a copy, then diffs.
* `serialize_rost` / `serialize_save` already copy from the parsed image rather
  than rebuilding it, so unknown regions survive.
* `Character::set_name()` writes the name plus one NUL and leaves the rest of the
  field alone; `set_language()` only writes when the state actually changes and
  never normalises a non-zero value to 1.

Both setters were real bugs (a no-op save changed 5 bytes of `ROST`), now covered
by `test_setter_preserves_unknown_bytes`. Verify any editor change the same way:
load a file, save without touching anything, and diff — the result must be
byte-identical.

Fields we are **not** yet sure about (deliberately left out of the editor) are
listed at the end of `docs/character-format.md`.

## Task 2 (done): save-game editor

`SaveEditorPanel` (`src/gui/save_editor_panel.*`) is a tab that edits the
non-character state of a save game and shows its party. It is built entirely on
the reusable core so a later editor can share the same pieces:

- `SaveGame` (`src/core/savegame.h`) parses the file and exposes the mutable
  state: `location()` / `set_location()` (the dungeon id, `tens*10 + ones`),
  `facing` / `set_facing()`, and the party as `Character` records.
  `serialize_save()` copies the party and the digit bytes back into the raw image
  and refreshes the whole-file checksum.
- `CharacterDocument` (`src/core/document.h`) is the single editable model for
  both rosters and saves. The panel edits through it, so `save()` always writes a
  checksum-valid file: `is_save_game()`, `save_location()`/`set_save_location()`,
  `save_facing()`/`set_save_facing()` (no-ops for a roster).
- Name tables (`src/core/tables.h`, `src/core/names.cpp`): `facing_name()`,
  `scenario_name()` (the 8 scenario names), and `dungeon_map_name()` for the
  `DNGS\DNGnn` label.

Verified end-to-end: an offscreen probe drove the panel's widgets, clicked
**Save**, and the written file parsed back with the new location/facing and a
valid checksum (`sv.intact()`). `tests/test_core.cpp::test_save_editor_roundtrip`
covers the same path plus clamping of out-of-range input.

## Dead / unrevivable detection (character editor, not sanitizer)

`src/core/character_revive.{h,cpp}` answers "which values mark a character as
dead, and which mark it as beyond revival". It is Qt-free and shared by the
editors.

Two ordinary game states, both written by the engine itself (so **neither is
corruption**, and **neither is a cheat-protection problem**):

| state | condition | who writes it |
|-------|-----------|---------------|
| dead | `+0x1f` (status) == 7 | normal death: `258D8` zeroes `hp_cur`, `258EF` sets 7 |
| unrevivable | status 7 **and** `+0x20` (max HP) == 0 | failed temple revive: `0xA8FE` |

**This lives in the character editor, not the sanitizer.** The sanitizer reports
only what the game's cheat protection would flag; a legitimately dead character
is a valid game state, so `lof-cli check ROST3` correctly says "clean". The
character editor shows the condition and offers *Restore revivability*.

- The revive routine refuses any corpse with `hp_max == 0` (`0xA7AA`:
  `cmp word es:[bx+si+0x20],0` / `je 0xa7b4`). The refusal branch is the `je`
  because the *success* path never writes `+0x20`, so an `hp_max == 0` corpse
  could otherwise be revived into an alive-but-max-0 character. `0xA8FE` is the
  only `hp_max = 0` write in the image and it is on the failure path.
- `0xAA06` clamps **current** HP (`+0x22`) to >= 1, *not* max HP. The `>= 1`
  floor for max HP comes from creation (`1DA84`). Do not attribute it to `0xAA06`.
- Success path (`0xA92A`..): `dec` Con if > 1, `status = 0`, add exp, clamp
  `hp_cur >= 1`. It never touches `hp_max`.
- `max HP` is **not** recoverable from the file: the failed revive overwrote it
  and the 410-byte struct keeps no shadow copy.

`restore_revivability()` writes **only** max HP, which returns the character to
the ordinary dead state (status 7, `hp_cur` 0, `hp_max > 0`) so the temple
accepts it again. It does not resurrect anyone.

`estimate_hp_max()` supplies the value, derived from the engine's own HP model:

- creation (`1DA40`..`1DA8E`): `rand(1..n/2) + n/2`, `n` = class `rec[0x2c]`,
  then clamp to >= 1 (`1DA84`);
- each level-up (`9164`..`91A6`): `rand(1..10)` added to **both** `+0x22` and
  `+0x20`.

So max HP is a random walk from a random start. The shipped characters roll
5..18 at level 1 (mean 11.5) and gain a mean 5.5 per level, so the estimator
returns `11.5 + 5.5 * (level - 1)` -- the middle of what the game could have
rolled. Checked against the roster (excluding the unfinished slot and the two
inflated cheat characters) it is within 1.5 HP on average, 7 HP worst case. It
is an estimate, not the original.

Verified against the maintainer's `ROST` / `ROST3` pair (same 18-record roster,
slot 17 `Elzndra`): `ROST` is the post-successful-revive state (status 0,
`hp_max` 5, `hp_cur` 1, Con 13, exp 2195); `ROST3` is post-failed-revive (status
7, both HP 0, Con 14, exp 106). Fixtures: `testdata/ROST3.dead`,
`testdata/ROST.revived`. Tests: `test_revive_state`, `test_estimate_hp_max`,
`test_revive_roundtrip` in `tests/test_core.cpp`.

Full write-up: `docs/character-status-and-revive.md`.

## Conventions / hygiene

- **Commit and push regularly.** The workspace can reset; unpushed work is lost.
- Work on a branch and open a PR; CI (`.github/workflows/build.yml`) builds and
  runs `ctest` on every PR and on `main`. Merge only when CI is green and the PR
  is `MERGEABLE`/`CLEAN`. The repo has no other maintainers, so the agent owns
  reviewing and merging its own PRs.
- `testdata/` is committed on purpose (small fixtures needed by the tests).
  Real game data (`game/`, `GAME*` archives, `*.EXE`) must **not** be committed.
- Keep `src/core` free of Qt and of any GUI dependency so the planned editors
  and the CLI can both use it.
- The GUI shell (`MainWindow`) owns the menu bar and a **tab per tool**
  (`ToolPanel` subclasses: `SanitizerPanel`, `CharacterEditorPanel`). Opening a
  file loads it into every tool at once; a tool that writes the file emits
  `ToolPanel::file_changed` so the others refresh. **Add a new tool as a tab**,
  not a new window. Keep the default window size within the screen and put large
  forms in a `QScrollArea`.

## Rule: `dist/lof-tools` is the current build of `main`

`dist/lof-tools` is a **committed, compiled** Release build of the GUI, so a user
can download and run the tool without installing a toolchain. It is generated
output that happens to live in git, and the maintainer's rule is that it must
**always match the tip of `main`**.

How that is kept true:

- `.github/workflows/publish-binary.yml` runs on every push to `main`. It builds
  `lof-tools` in Release, runs the tests, smoke-starts the GUI on the offscreen
  platform (a binary that does not start is never published), then commits
  `dist/lof-tools` **only if the bytes changed**, with `[skip ci]` in the message
  so the job does not retrigger itself.
- So: **never edit, patch or `git add` `dist/lof-tools` by hand.** Do not commit
  your own local build of it either — CI owns that file. If it ever drifts, use
  the workflow's `workflow_dispatch` trigger (Actions → publish-binary → Run
  workflow) rather than a manual commit, so the committed bytes are the ones the
  pipeline produced.
- A merge that does not change the binary (docs, tests, comments) produces no
  commit at all, because the job compares bytes first. That is expected, not a
  failure.

Practical consequences:

- It is an **x86_64 Linux** binary linked against **glibc 2.41 / Qt 6.8**, built
  on the `ubuntu-24.04` runner. It will not run on older glibc, on Windows, or on
  macOS. Do not describe it as portable in the README.
- Because a stale binary is worse than none, treat "CI green but `dist/lof-tools`
  not updated" as a bug in the workflow, not as an acceptable state.
- Keep the binary small: it is linked dynamically against Qt6 (so the download
  stays ~300 KB). Do not switch it to a static Qt build; that would bloat the
  repo by tens of megabytes.

Two traps that bit this workflow when it was written — worth knowing before you
edit it:

- **The literal text `[skip ci]` anywhere in a commit message suppresses *all*
  CI for that commit**, not just the workflow that reads it. A commit message
  that merely *described* the `[skip ci]` mechanism silenced the whole pipeline
  and the PR showed no checks at all. Refer to it as "the CI-skip marker" in
  prose instead.
- **Actions runs `run:` steps with `bash -e`.** A smoke test that expects
  `timeout` to return 124 must wrap the call in `set +e` … `set -e`, or `-e`
  aborts the step before the exit status can be checked, and the step fails on
  the success path.

Also: a job that builds with `--target lof-tools` produces no `lof-tests`, so
`ctest` fails with "Unable to find executable". Build the default target.

## Working with the lof2 sibling repo

`lof2` (`https://github.com/FreeOpenSourceSyndicate/lof2`) is a separate project
that reimplements the game. We do **not** contribute to it, but it is the best
secondary source and it is worth reading before claiming engine behaviour.
Practical points learned the hard way:

- Its disassembly is `analysis/lof.asm`. **Only reached code is present**, so a
  missing address means "never executed", not "I misread it". `grep '^1DAAB:'`
  is the way to check whether an address really exists; two addresses lof2 cites
  for the profession flag (`0x190FF`, `0x195CF`) are absent.
- The file has **desync gaps** ("data / unreached bytes skipped"). A routine you
  read may be missing instructions, so describe what you can read, not a full
  transcription.
- `docs/GUESSWORK.md` and `docs/blockers/*.md` distinguish proven findings from
  open items (the `G-0NN` ids). Its `notes-*.md` files carry the dated evidence.
- lof2's vocabulary is mostly ours. "NSC" there names the `SYST/NSC<dd>`
  NPC/monster record table (8.3 spelling of NPC), which is the same thing our
  `kNscProfession` / `is_nsc()` mark: a member filled from a class template.
- Its open items can be *closed* from here: G-018 listed a "finalize step" that
  sets `present=1` as undecoded, and the writes are readable at
  `0x1DA40..0x1DCBB` (see the profession section above). Conversely, some of its
  older prose is stale — check the newest dated note in the file.

## Next tasks

- **Profession 12 / NPC is settled** (commit `26edb49`). It is the marker the
  slot-fill routine writes for a recruited NPC; every profession picker now
  offers it (`kProfessionChoiceCount`, `profession_choice_name()`), so an NPC in
  a roster or save party can be loaded, kept and chosen without being rewritten.
  Nothing further to do here unless new evidence contradicts it.
- **Save-game editor** (done for party position): `SaveEditorPanel` edits the
  party position (dungeon id + facing) and shows the roster; the character editor
  already edits a save's party members. More non-character state (bank/gold,
  game time, map cache) can be added once its layout is confirmed from the
  disassembly - only offer a field once it is verified.
- The character editor, the save editor and `lof-cli` share the same
  `CharacterDocument` model; keep them in sync when new fields are confirmed.
- When new characters (other classes/races) or shop item orders arrive from the
  maintainer, extend `testdata/` and the assertions in `tests/test_core.cpp`.

### Known open question (do not guess)

A counted-but-blank spell slot (see the spell-array section above) shows no name,
because the engine zeroes the slot's id on the last cast and stores the name
nowhere else. `GAME1` slot 3 (Laladil) is such a case: `0x6a = 1` with the whole
array zeroed. The editors label it "(spent)" / "(empty)" and leave the bytes
alone. Do **not** invent a name for it — only change this if a save or
disassembly passage proves the name is recorded somewhere.

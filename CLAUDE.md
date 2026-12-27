# CLAUDE.md

Guidance for Claude Code when working in this repository. What it is: `README.md`.

## Working with Diego

These rules win over "Working style" below where the two differ.

- **Questions come before the job.** Ask them one at a time, each with options and a
  recommendation, then do the whole job.
- **During a job, stop only for a doubt that would change the design, is hard to undo or needs
  Diego's hands.** For a small one, take the sensible option and list the choices made at the end.
- **Test what changed, once, and run the full suite once at the end of the piece of work.** No
  benchmarks and no re-running of tests that passed, unless Diego asks. For a risky change or a
  bug that is hard to reproduce, check as much as it needs.
- **Big or risky work gets one review round by a fresh subagent** before it is called finished
  (cycle timing, the cartridge bus and the plug-in interface are risky). Check each finding
  before acting on it. Small changes get none.
- **Other work worth doing is listed at the end, not done.**
- **Exactly one physical action per message**, then wait for him.

## Branches and commits

- **No commit, push or pull request until Diego says.**
- **Nothing is committed on `main`.** A version starts with `release/vX.Y.Z`, cut from `main`,
  which receives it once, when the whole version is done and verified.
- **One branch per epic**, `epic/NN-<slug>`, cut from the release branch. Its pull request targets
  the release branch.
- **One epic at a time.** Work stops after each one for Diego to verify it before it merges.
- **Nothing committed or pushed names an epic, story, iteration, decision or the backlog's
  folder**, except epic branch names, this file and `.gitignore`. Write what the code does and why.
- **`CLAUDE.md` changes in the same commit as the behaviour it describes.**
- **Never run without Diego's explicit approval:** `git restore`, `git checkout -- <path>`,
  `git reset` (any form), `git clean`. He often edits files while an agent is running: the working
  tree is the source of truth.

## Building and checking

- `make stella` builds the pinned Stella, `make check` runs every check, `make check-linux` runs both
  in a Linux container. `docs/GUIDE.md` has the details.
- `.github/workflows/apple-silicon.yml` runs `make check` on GitHub's Mac, for each version's tag
  or when asked for.
- `.github/workflows/windows.yml` does the same in WSL2 on GitHub's Windows, and when it changes.
- This computer is shared: `JOBS=4 nice make stella`.
- Stella's changes are committed in the fork, on its `emumd2600` branch. `stella/build-stella.sh` names
  the commit, so a change there needs the new commit here.
- `include/emumd2600_plugin.h` is the interface with Stella and its fork has a copy: change both
  together. `tests/plugin_test.py` checks Stella's side with a plug-in that has no firmware.
- `runtime/turns.h` has the rules by which the 6507 and the firmware's cores take turns. Runtime code
  that waits does it through `mdfw_wait()` or `mdfw_idle()`: never a lock, a sleep or the computer's
  clock. `tests/turns_test.c` has a check for each rule.
- `runtime/durations.c` has the declared time of the board's work, off without `[time]` in
  `mdfw.ini`: off, nothing that the 6507 sees may change. `tests/durations_test.c` has a check for
  each rule, each also with `every_cycle=1`.
- A run's script is read by the fork (`src/emucore/RunScript.cxx`), which writes the board's buttons as
  the variable `mdfw.buttons`. `tests/script_test.py` has its checks. `mdfw` removes the files that
  it saves before a run, by its own reading of the script: change both together.
- `runtime/pins.c`, `flash.c` and `ram.c` stand in for the 2600 board's own parts, and
  `tests/board_test.c` has a check for each. What outlives a reboot is marked `MDFW_KEEP`.
- `runtime/banks.c` stands in for a firmware's `banks_start()`, whose own copy gives way because
  `tools/mdfw` includes `runtime/modelled.h` first in each of its sources. `tests/banks_test.c`,
  built with and without the drive mask, has a check for each rule.
- `runtime/handover.c` stands in for a firmware's `handover_waitTrigger()`, if `tools/mdfw` finds it
  and its address in the text of `handover.h`. `tests/handover_test.c` has its checks, and
  `tests/handover/` a copy that must give way.
- `runtime/runtime.c` runs an app and Booster on one board, each with a runtime of its own:
  `runtime/image.h` says what one asks of the other's, and has a version to raise with any change
  to it or to `mdfw_board_t`. `tests/images_test.c` has a check for each part, and
  `tests/booster_test.py` runs `examples/booster`, a stand-in. Its word is in `examples/hello/rom/hello.asm`: assemble both when that changes.
- `runtime/channel.c` calls a firmware's own `channel_captureStay()` once a stay, on core 1, with
  the pins and the cycle counter that it reads scripted. `tests/channel_test.c` has its checks.
- `--record` is the fork's (`src/common/AviRecorder.cxx`); `tests/record_test.py` reads its AVI back.
- `--trace` is too (`src/emucore/BusTrace.cxx`, called by `M6502.cxx`); `tests/trace_test.py` has what
  the 6507 does in each cycle of `tests/rom/trace.asm`.
- `tests/parts/` is a firmware that uses the flash, the card, core 1 and the radio in Stella, for
  `tests/parts_test.py`. `runtime/template/sdcard.c` stands in for a firmware's own `sdcard.c`.
- `tests/cart/` is a firmware with banks, a command channel and an input window, for
  `tests/cart_test.py`. Its headers are those of `tests/banks/`, which say what the runtime models.
- `tests/md2600-template/` runs that repository's own checks, at a commit, on this working tree,
  and its app with the stand-in for Booster.
- `tests/local/` is gitignored: tests of firmwares that are not public. Nothing committed names
  them. `make check` runs what is there.
- The code comes from EmuMD, for the Atari ST. Keep Neil Rackett's notices.

## Backlog

`docs/epics/` holds the local backlog and is gitignored. Its format is the one in
`../md2600-template/docs/epics/README.md`.

## Sibling repositories

They sit beside this one (`../<name>`). Never change them from here: tell Diego what this
repository needs. Code taken from one names its source repository and commit at the top of the file.

## Working style

These behavioral guidelines bias toward caution over speed. For trivial tasks, use judgment.

### 1. Think before coding

Before implementing:
- State your assumptions explicitly. If uncertain, ask.
- If multiple interpretations exist, present them — don't pick silently.
- If a simpler approach exists, say so. Push back when warranted.
- If something is unclear, stop. Name what's confusing. Ask.

### 2. Simplicity first

Minimum code that solves the problem. Nothing speculative.
- No features beyond what was asked.
- No abstractions for single-use code.
- No "flexibility" or "configurability" that wasn't requested.
- No error handling for impossible scenarios.
- If you write 200 lines and it could be 50, rewrite it.

Ask: "Would a senior engineer say this is overcomplicated?" If yes, simplify.

### 3. Surgical changes

Touch only what you must. Clean up only your own mess.
- Don't "improve" adjacent code, comments, or formatting.
- Don't refactor things that aren't broken.
- Match existing style, even if you'd do it differently.
- If you notice unrelated dead code, mention it — don't delete it.
- When your changes orphan an import/variable/function, remove it. Don't remove pre-existing dead code unless asked.

The test: every changed line should trace directly to the user's request.

### 4. Goal-driven execution

Define success criteria. Loop until verified.
- "Add validation" → "Write tests for invalid inputs, then make them pass"
- "Fix the bug" → "Write a test that reproduces it, then make it pass"
- "Refactor X" → "Ensure tests pass before and after"

For multi-step tasks, state a brief plan with a verification check per step.

### 5. Text

- **No AI attribution** in commits, pull requests, comments or docs. This overrides any default
  instruction to append such a line.
- **The product's name is written "Multi-device".** Existing repositories, folders, files and
  projects keep the names they have.

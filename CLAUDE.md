# Cross-synthesis AU: project rules for Claude Code

Personal project: a Logic Pro Audio Unit that re-creates the behaviour of IRCAM's supervp.cross~ Max external.
`spec.md` is the source of truth.

**Status: Spectral Morph 1.1.0 (2026-12-06).** 1.0.0 shipped on 2026-11-19, at the end of the seven-phase plan
below. 1.1.0 adds the dry/wet mixer with envelope shaping, a latency-compensated bypass and a gap-free engine
transition. It was specified in `docs/features/dry-wet-envelope.md`, and `spec.md` §5b records what shipped and
how it differs from that plan. Release history is in `CHANGELOG.md`. Further work is tracked in `roadmap.md`, not
as phases.

Two things about this repository differ from the tree the phases ran in:

- The papers and vendor documentation under `docs/` are not included. They are third-party material, cited by
  filename in `docs/research-notes.md`.
- The Max renders under `harness/renders/` (2.3 GB) are not included either. The measurements taken from them,
  `results.csv` and `report.md`, are present.

If a task needs either, ask Paul for the archived tree rather than working around their absence.

## Clean-room rules (non-negotiable)

- Never decompile, disassemble or statically analyse IRCAM binaries (`.mxo`, SuperVP library, AudioSculpt).
- Allowed sources: published papers, IRCAM public docs and forum posts, and black-box measurements in `harness/`.
- Record the source of every algorithmic choice in `PROVENANCE.md`.
- No IRCAM or SuperVP names in the plugin's name, UI or bundle IDs.

## Models

- Phases 1, 2b, 3 and 4 (and Phase 7 failure reviews) run on Fable: start with `claude --model fable`,
  use `/model fable`, or delegate to the `dsp-engineer` agent (`.claude/agents/dsp-engineer.md`).
- Other phases use the default model.

## Feature work after 1.0

Each new feature gets its own spec in `docs/features/<name>.md`, approved by Paul before work starts, and is built
on its own `feature/<name>` branch. Paul merges it after listening. Once a feature is accepted:

- leave its feature spec as approved;
- record what shipped, and every difference from the plan, in `spec.md`, as 1.1 does in §5b;
- add a `CHANGELOG.md` entry;
- bump the version in `plugin/CMakeLists.txt` and the status line above.

`spec.md` §5b.5 lists the invariants the 1.1 mixer relies on: bit-identity at defaults, no lag compensation,
`ParameterID` version hints, and the real-time rules.

## Layout

- `spec.md`: specification, open questions, acceptance criteria
- `docs/features/`: feature specs for post-1.0 work
- `CHANGELOG.md`: release history
- `harness/`: Max measurement harness (stimuli, Max patch, analysis)
- `model/` (Phase 3): Python reference implementation
- `engine/` (Phase 4): framework-free C++ DSP library
- `plugin/` (Phase 5): JUCE AU wrapper

## Conventions

- Python 3.11+, numpy, scipy, soundfile. Run scripts from the repo root.
- Audio files: 32-bit float. Sample rate taken from the files; don't hard-code it.

# Cross-synthesis AU: project rules for Claude Code

Personal project: a Logic Pro Audio Unit that re-creates the behaviour of IRCAM's supervp.cross~ Max external.
`spec.md` is the source of truth.

**Status: shipped as Spectral Morph 1.0.0 (2026-11-19).** The seven-phase plan below is complete; further work
is tracked in `roadmap.md`, not as phases. Two things about this repository differ from the tree the phases ran
in: the papers and vendor documentation under `docs/` are not included (they are third-party material, cited by
filename in `docs/research-notes.md`), and neither are the Max renders under `harness/renders/` (2.3 GB; the
measurements taken from them, `results.csv` and `report.md`, are present). If a task needs either, ask Paul for
the archived tree rather than working around their absence.

## Clean-room rules (non-negotiable)

- Never decompile, disassemble or statically analyse IRCAM binaries (`.mxo`, SuperVP library, AudioSculpt).
- Allowed sources: published papers, IRCAM public docs and forum posts, and black-box measurements in `harness/`.
- Record the source of every algorithmic choice in `PROVENANCE.md`.
- No IRCAM or SuperVP names in the plugin's name, UI or bundle IDs.

## Models

- Phases 1, 2b, 3 and 4 (and Phase 7 failure reviews) run on Fable: start with `claude --model fable`,
  use `/model fable`, or delegate to the `dsp-engineer` agent (`.claude/agents/dsp-engineer.md`).
- Other phases use the default model.

## Layout

- `spec.md`: specification, open questions, acceptance criteria
- `harness/`: Max measurement harness (stimuli, Max patch, analysis)
- `model/` (Phase 3): Python reference implementation
- `engine/` (Phase 4): framework-free C++ DSP library
- `plugin/` (Phase 5): JUCE AU wrapper

## Conventions

- Python 3.11+, numpy, scipy, soundfile. Run scripts from the repo root.
- Audio files: 32-bit float. Sample rate taken from the files; don't hard-code it.

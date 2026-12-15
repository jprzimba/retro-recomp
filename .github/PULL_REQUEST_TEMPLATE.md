## Summary

<!-- What does this PR change, and why? Link related issues if any. -->

## Changes

<!-- Code, documentation, tests. Call out anything that changes emulation semantics,
     the generated-code ABI, the cache format, or the `M68KState` layout. -->

## Testing

<!-- Link the test run and paste the relevant output. For JIT/emulation changes,
     differential tests against the IR interpreter are preferred. -->

- [ ] Built with `compile.bat` (Release, `/W4` warning-free)
- [ ] `build\Release\retrotests.exe` passes
- [ ] New behavior has a test (name it below)

Test report:

## Verification evidence

<!-- For emulation/compatibility changes, attach or describe the evidence:
     screenshots, `retrotool boot`/`dumpmem` output, reference-emulator comparison,
     audio probes. Do not claim support without implementation and evidence. -->

## Checklist

- [ ] No ROM files added or modified (ROMs are user data and are never committed)
- [ ] `docs/COMPATIBILITY.md` updated if an instruction, hardware feature, or known limitation changed
- [ ] `kRecompilerCacheVersion` bumped if generated code, helper ABI, or state layout changed
- [ ] Documentation, comments, and this description are in English
- [ ] No game-specific behavior keyed on file names (per-game behavior belongs behind the ROM SHA-256 in `common/game_id`)

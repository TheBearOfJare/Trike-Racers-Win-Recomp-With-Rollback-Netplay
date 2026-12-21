# Contributing to Tricycle Racers Recompilation Project

Thank you for your interest in contributing! This document outlines guidelines and areas where help is welcome.

## Do Not Modify (Read-Only)

These files are part of the original game and must never be altered:

- `game_files\` — All contents (assets, tracks, models, sounds, UI)
- `extracted\` — Raw ISO9660 CD contents
- `.bin`, `.cue` — Original CD image files
- `recomp_save\` — Runtime saves are managed automatically by VFS

## Where to Contribute

### 1. Bug Reports & Issues

If you find a bug, please open an issue with:
- Steps to reproduce
- Expected vs actual behavior
- Screenshots or logs (use `--trace` flag for verbose output)
- Your system specs (Windows version, GPU driver, etc.)

### 2. Documentation Improvements

Help improve the project documentation:
- Update `README.md` with new features or usage examples
- Add missing sections to `MASTER_ARCHITECTURE.md`
- Clarify CLI flags in help text or comments
- Document edge cases discovered during testing

### 3. Code Quality & Hygiene

When making code changes:
- Keep all edits warning-free under MSVC `/W4 /WX`
- Follow existing coding style (K&R, consistent indentation)
- Add unit tests for new functionality in `*_test.c` files
- Document complex logic with clear comments

### 4. Feature Requests (Low Priority)

Small, self-contained features are welcome:
- Input binding improvements (see Item #11 in MINOR_FIXES_BACKLOG.md)
- Additional test scripts or utilities
- Build system enhancements (CMakeLists.txt tweaks)
- Documentation for advanced usage

**Do not propose:** Gameplay changes, physics modifications, or anything that affects rollback determinism.

### 5. Testing & Verification

Before submitting changes:
1. Run all test suites: `asset_test.exe`, `world_test.exe`, `platform_test.exe`, `rollback_test.exe`, `gfx_test.exe`
2. Verify `--selftest-rollback` passes with identical hash
3. Ensure no new compiler warnings under `/W4 /WX`
4. Test both headless and windowed modes

## Code Review Process

1. Submit a pull request or share changes in the chat
2. Changes will be reviewed for:
   - Correctness (no regressions)
   - Determinism preservation (critical for rollback netcode)
   - Build compatibility (CMakeLists.txt, CMakeLists.txt)
   - Documentation completeness

## Communication Guidelines

- Be respectful and constructive
- Ask questions if unsure about architecture or constraints
- Reference relevant backlog items when proposing changes
- Remember: this is a preservation project — accuracy matters more than speed

## License & Attribution

This is a fan-made reimplementation. The original game remains under its original license. Credit Idigicon / Jeppe Nielsen for the original work.

---

**Thank you for helping preserve and modernize Tricycle Racers!**

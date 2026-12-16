# Baseline build notes

## Unmodified community firmware (reference build)

- SDK: Renesas SDK_6.0.22.1401.zip, sha256 c8f107037d031dca5557dad0edb314ed12c2e628c0a056810c12fb0a8764be58.
- Toolchain: arm-none-eabi-gcc 13.2.1 (Ubuntu 15:13.2.rel1-2).
- The upstream community firmware at its HEAD and at tag v0.3.0 build to the same DA14531_App.bin (19796 bytes); the
  two differ only in comments. Three builds in three directories gave the same hash (reproducible).
- Not byte-identical to the released v0.3.0 asset: the release was built on the author's runner with a different
  toolchain build. Same sources and flags, different code generation.

## Verified in the SDK source

- LLM_ADV_INTERVAL_MIN_NONCON_DISC = LLM_ADV_INTERVAL_MIN = 32 slots (20 ms) in jump_table.c, so the stack does not clamp
  20 ms non-connectable adverts.
- Non-connectable start, stop and data-update calls exist in app_easy_gap.

## Linker script note

The SDK's own linker script only pulls in the DA14531 ROM symbol table. The ring is a DA14535, so
`tools/fetch-sdk-files.py` patches the copy it makes in `sdk-derived/` to include `da14535_symbols.lds` for the 535.
Without it the link fails with undefined `*_ROM` symbols.

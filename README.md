# unixnu-work-archive

Rescue archive from a WSL Ubuntu disk (before reinstall) of the **UniXNU / HakiOS** work
running XNU (iOS/macOS kernel) on Snapdragon phones (POCO X5 Pro `redwood`, SM-T733).

Contents:

- `rescue-dirty/` — uncommitted work from the two HakiOS clones (`uncommitted.patch` + the changed files):
  backlight/battery driver with auto-brightness curve, display handoff (MiniIOMobileFramebuffer),
  xnuloader dual-boot changes, Metal CA fixes, WiFi. **The most valuable part — push these back upstream.**
- `rescue-uefi/` — redwood-boot, XBL outputs, UEFIReader (non-submodule pieces of uefi-work).
- `kfix/` — UniXNU local patches and kernel fix notes.
- Top level — ~250 build/bisect/diagnostic shell & Python scripts and build logs from the porting work.
- `UniXNU-redwood/` etc. — board configs (board.toml + 22 backups) and source pieces.

Excluded on purpose (reproducible): IPSW firmware, build outputs (out/, sysimage/, *-builds/),
kernel macho binaries, toolchains (theos, llvm, rustup), Apple xnu source comparison checkouts,
decompiled Java, screenshots.
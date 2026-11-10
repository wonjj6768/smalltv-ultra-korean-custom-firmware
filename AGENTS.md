# Working layout

- Keep all work, temporary files and local dependencies inside this repository.
- `src/` and `include/`: firmware implementation and headers.
- `data/`: LittleFS assets; do not put personal credentials in the image.
- `tests/`: deterministic host regression tests for firmware behavior.
- `tools/`: repeatable build, test and packaging commands.
- `docs/`: development, installation and device validation notes.
- `.tools/`, `.work/`, `.pio/`: ignored local tools, scratch files and build intermediates.
- `outputs/`: ignored, current installable binaries and verification report.
- Check this structure after changes. Remove obsolete outputs and transient caches after verification; keep required local build tools for reproducibility.

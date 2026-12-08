## Summary

Describe the change, its architectural scope (`core` vs `adapters/` vs `docs/`), and why it is needed.

## Clean-Room & Safety Checklist

- [ ] `python3 scripts/check_clean_room.py` passes with 0 violations.
- [ ] Every modified/added file is `<= 500` lines and uses LF (`\n`) endings only.
- [ ] All source/header/build/workflow files carry `SPDX-License-Identifier: Apache-2.0` on line 1.
- [ ] Core (`include/ordatrix/`, `src/`) introduces zero OS/MCU headers, zero `malloc`/`free`, and zero mutable static state.
- [ ] Full CTest suite (`dev` preset) and relevant sanitizer/coverage gates pass (`>= 98%` lines, `>= 95%` branches).
- [ ] Documentation (`docs/wire_spec.md`, `docs/integration_guide.md`, `README*.md`) updated if protocol or public API changed.

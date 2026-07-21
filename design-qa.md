# SerialLab 方案 3 Design QA

- Source visual truth: `/var/folders/3n/7m8gfzfs4m376nx8bnrbmyzh0000gn/T/codex-clipboard-9c4d2301-c2f3-4927-8cc9-a6a3518de4c5.png`
- Implementation screenshots:
  - `artifacts/design-qa/implementation-main.png`
  - `artifacts/design-qa/implementation-multi.png`
- Full-view comparison: `artifacts/design-qa/comparison-full.png`
- Focused comparison: `artifacts/design-qa/comparison-bottom-panel.png`
- Source viewport: 1487 × 1058
- Captured implementation viewport: 1235 × 768 (macOS capture surface limit)
- State: dark theme, disconnected serial session, multi-command drawer expanded

## Findings

No actionable P0/P1/P2 issues remain.

- Fonts and typography: compact system UI stacks and monospaced data stacks follow the reference hierarchy. The implementation uses 10 px base text to preserve the user's previously requested compact density. Chinese fallback fonts are defined for macOS, Windows, and Linux.
- Spacing and layout rhythm: the monitor remains the dominant region, the left rail stays narrow, the send composer is a single compact row, and the multi-command drawer is height-constrained. No persistent control is clipped at the captured viewport.
- Colors and visual tokens: the implementation consistently uses deep navy/graphite surfaces, 1 px blue-gray dividers, cyan primary actions, green RX/connected state, blue TX state, and red error state.
- Image and icon fidelity: no raster imagery is required by this tool UI. Sidebar actions use GTK's bundled symbolic icon library; no text glyph, handcrafted SVG, or placeholder icon remains.
- Copy and content: serial controls, display settings, logging, send settings, virtual pairs, multi-command order/delay fields, and saved button labels retain their existing product behavior and Chinese terminology.

## Intentional Adaptations

- The reference shows connection settings in a right inspector. The implementation keeps the established product requirement that connection controls live in a top drawer and automatically collapse after connection; the compact persistent header still shows connection status and configuration summary.
- The source contains live RX/TX traffic while the implementation screenshot is an offline/disconnected state. This changes sample content, not structure, spacing, or behavior; RX/TX byte and line counters are now live and update from actual traffic.
- Multi-command rows continue to use `顺序 = 0` as the disabled state, matching the existing saved configuration model, instead of adding the reference's redundant enable checkbox.

## Comparison History

1. Initial implementation:
   - P2: several sidebar icon names were unavailable in the packaged GTK runtime and rendered as missing-image symbols.
   - P2: the expanded multi-command panel consumed too much monitor height.
2. Fixes:
   - Replaced sidebar icons with verified GTK-bundled symbolic assets.
   - Constrained the drawer to a 184 px panel with a 128 px scroll viewport.
3. Post-fix evidence:
   - `artifacts/design-qa/implementation-multi.png` shows distinct icons, a compact four-row drawer viewport, and an unclipped monitor/composer/status layout.
   - `artifacts/design-qa/comparison-full.png` confirms the overall information hierarchy and dark instrument-console visual language.
   - `artifacts/design-qa/comparison-bottom-panel.png` confirms row alignment, control density, compact input sizing, and action placement.

## Primary Interactions Tested

- Main window launches from the packaged macOS app.
- Multi-command drawer expands from the left navigation and remains within the viewport.
- macOS build and four native tests pass.
- Windows x64 cross-build completes successfully.

## Follow-up Polish

- P3: capture a connected session with real RX/TX traffic for a content-level comparison against the populated reference state.
- P3: tune platform-specific font antialiasing after visual review on a physical Windows display.

final result: passed

# SerialLab 多串口标签页 · 方案 2 Design QA

- Source visual truth: `/Users/devil/.codex/generated_images/019f5a33-fd54-7982-80c3-c7596a7eb0b3/call_oV0aM6sQS9CxGIg15UN8TpRN.png`
- Saved source copy: `artifacts/design-qa/multitab-option2-reference.png`
- Implementation screenshot: `artifacts/design-qa/multitab-v4-final.jpg`
- Full-view comparison: `artifacts/design-qa/multitab-v4-comparison.jpg`
- Source viewport: 1487 × 1058
- Captured implementation viewport: 1249 × 768
- Density normalization: the source was proportionally resized to the implementation height for the combined comparison; neither side was stretched.
- State mismatch: the reference contains connected, populated serial sessions; the implementation capture intentionally uses three disconnected, empty sessions so no physical device is required.

## Findings

No actionable P0/P1/P2 issues remain.

- The main window owns one notebook and each tab owns an independent serial session, monitor buffer, send state, automation state, quick-command rows, log output, and settings path.
- The two-line tabs match the selected direction: status dot, editable friendly name, port and baud summary, unread badge, and close action are visible without opening the session.
- Tabs use content-sized packing rather than stretching across the full header. This preserves room for additional serial sessions and keeps the current session clear.
- The existing dark modern-instrument-console tokens, compact typography, navigation rail, connection drawer, monitor, composer, and multi-command panel remain visually consistent.
- Dynamic controls use GTK widgets and bundled symbolic icons; no placeholder graphics or text-glyph icons were introduced.

## Interaction and Safety Checks

- The plus button creates a new independent serial session and activates its tab.
- Switching tabs clears that tab's unread counter; background RX increments the inactive tab badge, capped visually at `99+`.
- Double-clicking a tab name opens the rename popover; Enter or “保存名称” applies the name.
- Closing a disconnected tab removes it immediately.
- Closing a connected tab requires a second click within three seconds, preventing an accidental disconnect.
- Closing the last tab automatically creates a fresh session so the main window never becomes unusable.
- Tabs are reorderable and the header becomes scrollable as the session count grows.

## Comparison History

1. V2 exposed a P2 layout issue: GTK propagated horizontal expansion from the tab's text container, causing three tabs to divide the whole header equally.
2. V4 removed that expansion request while retaining the tab's minimum readable width.
3. `artifacts/design-qa/multitab-v4-final.jpg` confirms compact three-tab packing with unused capacity for more sessions.
4. `artifacts/design-qa/multitab-v4-comparison.jpg` confirms the selected two-line, status-rich hierarchy and the established dark visual language.

## Build and Test Evidence

- Native macOS GUI build completed successfully.
- Windows x64 cross-build completed successfully.
- Four native tests passed: port discovery, dropdown model, virtual port pair, and ring buffer.
- `git diff --check` completed without whitespace errors.

## Follow-up Polish

- P3: verify simultaneous RX/TX using two physical ports or a trusted virtual pair on each target operating system.
- P3: capture a populated Windows session to fine-tune platform-specific font rendering.
- P3: optionally persist open tab count and friendly tab names across restarts if session restoration is desired later.

final result: passed

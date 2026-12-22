---
title: Typed action framework
description: Why actions moved to typed operations and where to trace authoring, validation, and execution.
---

## Why actions changed

The old editor mixed action families, commands, targets, and values in
purpose-built forms. Those forms made fixed choices easy but often left no way
to pass a widget value or List item into the same action. The redesign keeps
labeled choices and resource pickers for fixed values and adds a **Dynamic**
textbox per eligible argument. The selected operation itself stays fixed.

The shared foundation and built-in migration landed in `7eb47e78`. The commit
that adds this reference completes the specialized and board-specific
migration and removes the legacy execution and editor paths.

## The shared contract

Actions persist a stable operation ID and typed arguments, for example
`{"op":"screen.open","args":{"target":{"$template":"[item:id]"}}}`.
Fixed arguments are native JSON values; only explicit `$template` arguments
are evaluated. One [firmware descriptor](../../src/app/action_registry.h)
defines argument types, limits, examples, optional semantic descriptions, and
execution policy. The
[catalog projection](../../src/app/action_catalog.cpp) exposes those
descriptors to the [portal editor](../../src/app/web/portal_action_editor.js)
and MCP discovery. Operation handlers stay with their subsystem owners.

Arguments are required unless their descriptor explicitly marks them
`optional` and supplies a valid typed default. Validation still rejects
explicit nulls and invalid values; parsing materializes defaults only for
omitted optional arguments. The catalog exposes `optional` and `default` so
portal imports and existing saved actions remain compatible with additive
arguments, such as the Sticky shutdown message and delay.

The `ha.service.call` service argument uses a bare name such as
`media_play_pause`, not `media_player.media_play_pause`; its domain comes from
`entity_id` (for example, `media_player.living_room`). The owning action module
supplies these examples and descriptions to the shared catalog and retains
runtime validation of the same syntax.

The [parser](../../src/app/action_parse.cpp) and
[validator](../../src/app/action_validate.cpp) check the saved contract.
[Dispatch](../../src/app/action_dispatch.cpp) resolves and validates dynamic
results before calling the handler. Legacy action documents are rejected, not
silently translated. See [action authoring instructions](../../.github/instructions/action-types.instructions.md)
and the [user action guide](../user/pads/actions.md) for examples.

For current-format saved pads, an operation missing from the installed
firmware disables its entire containing list in memory, not the whole pad.
Supported operations in that list do not run either; independent lists and
other pad settings remain intact. A standalone widget action is a one-item
list. `pad_reset_unavailable_content()` checks envelopes and supported arguments,
and disables whole lists whose literal navigation target is a removed List.
It recovers saved pads and templates without rewriting storage. Portal
open/import warns and marks the draft dirty; Save Pad applies its cleanup.
Malformed actions, newer formats, and storage/allocation failures remain errors;
authoring and write validation stay strict.

String descriptors may allow up to 2,048 UTF-8 bytes, but existing operations
keep their individual limits. Dynamic template syntax remains limited to
191 bytes; resolved text is checked against the descriptor's limit.
Dispatch resolves into its bounded heap argument storage. Checked binding
resolution uses a larger temporary buffer only when the caller requests long
output, including a sentinel byte to detect saturated resolver output.
Individual binding sources retain their own storage limits.

## Execution and troubleshooting

The [sequence runner](../../src/app/action_list.cpp) captures the widget
event, the activated List row, and originating pad bindings in an
[owned run context](../../src/app/action_run_context.cpp). Those inputs survive
navigation and a pause; variable and device bindings are read when each
operation runs. Argument and run storage use bounded allocations in PSRAM
on supported boards.

Only pausable operations reserve a
[continuation](../../src/app/action_continuation.cpp). Failure, cancellation,
or timeout stops the remaining operations; it does not undo an effect already
accepted. Check each handler's completion contract when diagnosing timing:
for example, acceptance of a Wi-Fi station request is not proof of a connection.

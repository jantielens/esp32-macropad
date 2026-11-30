---
title: Bind fields to live values
description: Write binding tokens, choose formatting and fallbacks, preview values, and reuse named pad bindings.
---

Bindings replace fixed text or values with data when the device uses them.
A binding can show a temperature in a label, supply a widget's reading, or
choose a color from current state. Tokens identify the source, while optional
formatting and fallbacks control its presentation.

## Insert and verify a token

A binding is `[scheme:parameters]`. Open a field's **Binding tools** menu and
choose **Edit binding...** to use the combined Binding editor, or **Binding
Reference** for the schemes reported by the running device. Color fields keep
their binding controls inside the color dialog. Mix tokens and ordinary text
in labels:

```text
Solar [mqtt:home/solar;power;%.0f] W
[time:%H:%M]
```

In **Binding Reference**, **Collections** has one entry per List source available
on your device. Select a collection to copy its source token and inspect its item
fields, types, descriptions, and whether each field is optional. Search also finds
collections and their fields. Use the source token in a List widget; use the
listed `[item:field]` tokens only in List row content or item actions.

Semicolons separate scheme parameters at their own bracket depth.
Nested tokens keep their parameters together. Schemes have different
parameters; do not copy one scheme's formatting position to another.

Syntax checks catch unbalanced brackets, unknown schemes/keys, parameter counts,
formats, and malformed expressions. They do not prove a topic exists or a path
returns the expected value. Metadata comes from the device; if loading it fails,
generic structural checks are not a substitute for device save validation.

## Build a token from a source

Open **Edit binding...**. Empty fields open directly in source selection.
For an existing simple binding, choose **Change source** instead.
Sources include **On-device bindings**,
**Home Assistant**, **MQTT**, and configured **External Data**.
Select a source using the options above the search or topic
input. Unconfigured integrations are muted and marked **Setup needed**;
select one to see its configuration link. Integrations unsupported by the
firmware are hidden. Local device values do not need an integration configured.

* **Home Assistant** searches entities or loads an exact entity ID, then offers
  state, attributes, or a custom path. Follow the
  [HA lookup workflow](../integrations/home-assistant.md#build-an-ha-binding)
  for token permissions and unavailable states.
* **MQTT** inspects one exact topic after you configure a broker. Choose
  **Read topic**, wait for a received message, then click the raw payload
  or a suggested scalar field. A scalar payload is selected automatically.
  There is no wildcard or broker-wide discovery.
  No message is different from an empty payload or zero. Failure or timeout
  leaves you in source selection; retry or edit the topic. Cached received
  messages are identified. See [MQTT data](../integrations/mqtt.md#feed-labels-and-widgets).
* In **On-device bindings**, type at least three characters of a key or description
  and click a result. Complete any required parameters. Static local values,
  including device-class values and listed format presets, supply declared
  examples without reading the device. Complete catalog values go straight to
  customization; only missing required parameters need **Continue**.
  Search also finds collection item fields by collection name, source token,
  field name, or description. Results identify their collection and insert
  `[item:field]`, for use only in List row content or item actions, not the
  collection's source token.

After selection, choose **Display as**, decimal places, a display-only unit,
and **When unavailable** where supported. New numeric values default to one decimal
place and their known unit; other values start **As received**.
Automatic defaults follow the selected value until you edit the formatting.
Changing source keeps compatible edited formatting, decimal places, and fallback text.
Units are retained for the same value or matching known source units; otherwise
they are cleared with an explanation. Unsupported display formats return to
**As received**.
Raw-value widget fields omit display formatting and units. Source browsing may
read entity details or inspect an MQTT message; it does not test the draft.
Reopening an HA binding restores its friendly name and attribute suggestions
through a details lookup, without evaluating it. Details are cached for the open
dialog. A failed lookup offers **Retry details** and does not prevent editing.

**Attribute or path** opens automatically with a compact list of values and samples.
Expand **Custom path** to enter a dotted path in **Value / attribute path**.
Selecting an HA attribute updates the available display formats for that value.
An existing custom path opens its input automatically.
Expand **Add logic...** and choose a calculation, condition, or threshold
to extend a simple value into an [expression](expressions.md).
These templates are also available before choosing a source.
**Insert value** browses another source within
the same dialog and inserts it at the current selection.
Once there is a draft, **Field value** shows its exact text and byte budget.
Use **Edit syntax** for mixed text, multiple tokens, custom formats, or fallbacks
that the guided controls cannot represent. Such existing values open directly
in syntax editing and remain unchanged until you edit them.
**Back to guided editing** returns to the simple or expression controls when they
can represent the current syntax. Otherwise it remains disabled; no text is
discarded or reformatted by switching modes.
Validation errors appear beside the relevant input. Correct them before
applying; device-test failures remain separate from local syntax errors.

MQTT units start empty and are display text, not conversion. Inspection can
expose up to 2,047 payload bytes, but a selected MQTT value must fit the
resolver's 127-byte output. Truncated payloads do not supply JSON suggestions
or numeric evidence; the builder explains output limits rather than promising
a complete sample. Topic input is limited to 127 UTF-8 bytes, scalar paths to
47, and generated tokens and labels to 191. Use shorter values when needed.
Closing or changing the source releases temporary inspection; abandoned handles
expire after 30 seconds. A subscribe request being accepted is not proof the
broker acknowledged it.

**Cancel**, the close button, and Escape leave the field unchanged.
**Start over** clears the dialog's draft, formatting, fallback, and test result
and returns to source selection without changing the originating field.
**Apply** updates the originating field, but you still need to save through
the editor. A successful device test is not required to apply valid syntax.
To create labels and a widget
together instead, use the
[Button Builder](editing.md#create-a-button-from-a-source). It creates only an
unsaved draft. Catalog entries without explicit numeric authoring metadata
offer value labels only, even if a preview looks numeric. Numeric scenarios
also need suitable samples and runtime widgets.
Local labels and live history work on display firmware without HA or MQTT;
history starts collecting while the device runs, not from an invented backfill.

## Preview and save

The Binding editor shows an HA **Lookup sample** from the entity details already
retrieved. Selecting an HA value or changing its formatting updates this sample
without another device request. Use **Test on device** for a live result.

Device testing is available only in the Binding editor. Other source selections
and listed attributes test the complete draft automatically. Formatting and fallback
changes also test once committed, such as when you leave a text field.
Use the refresh icon (**Test on device**) to test again or test handwritten syntax.
Typing, opening the dialog, and **Apply** do not request evaluation.
The button inspector and pad binding definitions have no automatic live previews.

After an edit, the previous result stays visible but is marked **Draft changed**.
Handwritten expressions and custom paths need the refresh icon to test the new
value. Unavailable data and failed requests are separate
from syntax errors. A first test can establish an HA or MQTT subscription before
data arrives; wait for the source, then test again. There are no automatic retries.
Rapid committed changes are combined, and only one test runs at a time.
Testing returns values, not final rendered pixels.

Pad-local named bindings use device pad context for previews; save changes to
those definitions first. Then Save Pad and inspect the actual display.
Missing data normally shows `---`; resolver errors can show `ERR:...`.
The label's format and the widget's numeric input are separate.
Loaded Voice Notes fields use cached snapshots, not a read triggered by a
binding. See [loaded note details](../media/voice-notes.md#show-a-loaded-voice-note-on-a-pad)
for their lifetime and preview limits.

## Set a fallback

Use `[scheme:params|fallback]` to replace an unavailable result.
The pipe belongs at the token's outermost bracket depth:

```text
[mqtt:home/solar;power|0]
[pad:power|N/A]
[expr:[mqtt:room;temp]>30?"#FF4444":"#4CAF50"|#333333]
```

Choose fallbacks intentionally. Zero is convenient for presentation but is not
proof a sensor measured zero. Do not mask missing data in controls that rely on
an actual measurement. Invalid scheme syntax still needs correction.

## Format values

For schemes that support printf-style formatting, typical formats are `%.0f`,
`%.1f`, `%.2f`, `%d`, and `%s`. Escape a literal percent as `%%`.
For raw MQTT payload with formatting, leave the path empty:

```text
[mqtt:home/solar/power;;%.0f W]
[mqtt:room;humidity;%.0f%%]
```

Time and timer formats have their own language; see
[data sources](data-sources.md) and [timers](../device/timers.md).
Structured Table input must be one exact token, without a text prefix/suffix
or format parameter.

## Read a runtime variable

Use `[var:name]` to read a device-global string set by the
[Set variable action](actions.md#set-a-runtime-variable). Names are literal,
case-sensitive, and use 1-32 ASCII letters, digits, underscores, hyphens, or
periods. The device holds up to 32 names. Stored values are limited to 127 UTF-8
bytes; an action's Value template can be up to 191 bytes before resolution.

Values are shared across pads and action hosts. They survive pad changes and
configuration reloads without a reboot, but are cleared on reboot. An assigned
empty string is different from an unset name. An unset name is unavailable and
shows `---` unless the token supplies a fallback, for example
`[var:counter|0]`. Stored text is returned literally; it is not evaluated again.
There is no formatting parameter. Use an [expression](expressions.md) when a
value needs calculation or presentation logic. Runtime variables need no MQTT
or Home Assistant configuration.

Unlike `[pad:name]`, a runtime variable is mutable device-wide state, not a
saved name-to-binding definition in one pad.

## Name a source on the pad

Open Pad **Bindings**, select Add, and enter a Name and Binding.
For example, name `power` with `[mqtt:home/solar;power]`.
Reference it as `[pad:power]`, `[pad:power;%.0f W]`, or inside an expression.

Names start with an ASCII letter and contain only ASCII letters, digits, or
underscores, up to 31 characters. A pad supports up to 16 names. Each saved
Binding value is limited to **191 UTF-8 bytes**, not 191 characters.

A named binding's value may reference other names in the same pad. To calculate
`hot` from `power`, define it as:

```text
[expr:[pad:power]>3000?1:0]
```

Use `[pad:hot]` from a button field, or map it to text or a color in another
expression. Definitions can appear in any order, and multiple definitions can
share the same source.
The name must exist in the same pad's effective bindings; references cannot
look up a different pad.
Template bindings merge with local bindings; the local name wins.
Use globals, not `[pad:name]`, in shared device defaults or context-free hosts.
For previews, select that pad's context and save its definitions first.

For example, define `grid` as `[mqtt:energy;grid_kw]` and `month_peak` as
`[mqtt:energy;month_peak_kw]`, with both readings in **kW**. Define
`energy_state` once:

```text
[expr:[pad:grid]>[pad:month_peak]?4:[pad:grid]<0?0:[pad:grid]<0.5?1:[pad:grid]<=2.5?2:3]
```

Different fields can then map the same decision to their own presentation:

```text
[expr:[pad:energy_state]==4?"Piek":"Normaal"]
[expr:[pad:energy_state]==4?"#FF0000":"#FFFFFF"]
```

Runtime resolution allows up to **two named bindings per dependency chain**.
For example, `energy_state` may reference `grid`; a field's surrounding
expression does not count as a name. Put label and color mappings directly in
their button fields, as above, rather than adding a third named level.
Each lookup also allows up to 64 named evaluations, including
repeated references, to bound work for heavily reused definitions.
Up to five expression bindings can be active at once. Arithmetic parsing starts
with the existing ceiling of twelve nested parentheses, unary operators or function calls.
These are ceilings, not guaranteed capacity: evaluation stops earlier if the
calling task lacks stack space. All schemes also share a limit of ten active
resolver calls and 256 evaluations per root lookup, including schemes that
resolve additional templates internally.

Composition is not MQTT-specific: a source such as `[ha:sensor.grid_power]`,
`[health:cpu]` or `[var:v_target]` can be reused in the same way. MQTT topic
discovery and Home Assistant entity discovery follow the same bounded chains.

Saving still checks syntax and input limits, but does not check the dependency
graph. Circular references stop at the first repeated active name; they do not
increment a previous value. Missing names, cycles, and exhausted runtime safety budgets become
unavailable, showing `---` unless you provide an explicit fallback such as
`[pad:energy_state|N/A]`. Fix the definitions rather than treating a fallback
as a sensor measurement.

Named bindings let a short reference fit a smaller field, such as a widget
caption. They do not allow a definition longer than 191 bytes. The saved
template limit is separate from resolved-output and destination-field limits:
ordinary token resolution can return up to 127 bytes, and the receiving field
or widget can impose a smaller limit. A short reference does not guarantee
that a long resolved value fits.

Live history can follow raw `[pad:name]` references through a composed chain
when the fully expanded template fits 191 bytes. Per-use pad formatting and
fallbacks such as `[pad:name;%.1f]` or `[pad:name|0]` remain runtime-only, not
history stream keys. Unexpandable references do not register a stream.

For calculations and conditional colors, continue to [expressions](expressions.md).

[Pad tasks](README.md) | [User guides](../README.md)

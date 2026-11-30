---
title: Coffee Scale device class
description: Coffee Scale action ownership and operation registration.
---

## Coffee Scale device class

The Coffee Scale device class owns scale and brew operations, the brew engine,
and the portal UI for NAU7802 and HX711 boards. Operations are registered in
`scale_actions.cpp` and `brew_actions.cpp` and use the shared typed action
framework.

The Arduino main loop owns brew mutations, sensor sampling, and calibration
persistence through the scale HAL. Other tasks submit bounded commands and read snapshots. A finished
brew transfers its samples, template, markers, and captures to a retained
report until the log is saved, retried, or discarded. Storage admission delays
pending saves during OTA. Reports reserve their ID before the verified
temporary file is renamed into place. A failed commit can leave an unused ID;
retention cleanup never rolls back a published report.

Tare and calibration sample incrementally with operation IDs and terminal
status. Persistence failure and a newer update to the measured field are
reported as failures; unrelated queued configuration changes remain intact.
Template writes use the shared atomic-write helper; deletes remove the
canonical file and any preserved backup under the same storage guard.
Both publish a staged registry through its synchronized swap, without waiting
for the brew owner or resetting a running brew. Active brews retain their
own template snapshots. Coffee Scale implementation files are included by
`coffee_scale_device_class.cpp` for Arduino sketch-root compilation.

When display and PSRAM are available, `[brew:templates]` and
`[brew:recent_brews]` publish retained List snapshots. The latter exposes at
most the newest 20 records; the portal remains the full-history browser.

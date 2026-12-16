#pragma once

// Register the "brew" binding scheme with the binding template engine.
// Provides [brew:key] and [brew:key;format] tokens for brew state machine data.
//
// Live readings use [scale:weight] and [scale:flow_rate].
// Template selection uses the [brew:templates] List source and [item:id].
//
// Call once during setup(), after binding_template_init() and brew_manager_init().
void brew_binding_init();

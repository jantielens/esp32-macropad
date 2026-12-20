#pragma once

#include "board_config.h"

#define EXPR_BINDING_MAX_DEPTH 5

// ============================================================================
// Expression Binding — [expr:...] scheme for the binding template engine
// ============================================================================
// Evaluates arithmetic/conditional expressions with embedded binding tokens.
// Inner bindings like [ha:...] and [health:...] are resolved first, then
// the resulting expression is evaluated.
//
// Syntax:
//   [expr: [ha:sensor.memory_usage] / 1024 ]
//   [expr: [ha:sensor.temperature] > 30 ? "Hot" : "OK" ]
//   [expr: [ha:sensor.solar_power] - [ha:sensor.grid_power] ]
//   [expr: [health:heap_free] / 1024 ]
//
// Optional format suffix via ';' (last top-level ';' splits expression from format):
//   [expr: [ha:sensor.memory_usage] / 1024 ; %.1f ]
//
// Compile-time gated by HAS_DISPLAY (expressions only make sense on screen).

#ifdef __cplusplus
extern "C" {
#endif

// Register the "expr" scheme with the binding template engine.
// Call once during init, after built-in binding schemes are registered.
void expr_binding_init(void);

// Strip formatting and traverse children with the shared expression depth guard.
void expr_binding_visit_dependencies(const char* params,
                                      void (*visitor)(const char*, void*), void* context);

#ifdef __cplusplus
}
#endif

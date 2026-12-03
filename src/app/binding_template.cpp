#include "binding_template.h"
#include "log_manager.h"

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#if defined(ESP_PLATFORM)
#include <esp_cpu.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

#define TAG "BindTpl"

// ============================================================================
// Scheme registry
// ============================================================================

struct SchemeEntry {
    char name[16];
    binding_resolver_fn resolver;
    binding_topic_collector_fn collector;
    BindingSchemeSpec spec;
};

static SchemeEntry g_schemes[BINDING_MAX_SCHEMES];
static int g_scheme_count = 0;

bool binding_template_register(const char* scheme, binding_resolver_fn resolver,
                               binding_topic_collector_fn collector,
                               const BindingSchemeSpec& spec) {
    if (!scheme || !scheme[0] || !resolver || g_scheme_count >= BINDING_MAX_SCHEMES ||
        (!spec.free_form && (!spec.key_count || !spec.key_at))) return false;
    SchemeEntry& e = g_schemes[g_scheme_count];
    strlcpy(e.name, scheme, sizeof(e.name));
    e.resolver = resolver;
    e.collector = collector;
    e.spec = spec;
    g_scheme_count++;
    return true;
}

uint8_t binding_template_scheme_count() { return (uint8_t)g_scheme_count; }

bool binding_key_doc_matches(const char* pattern, const char* key) {
    if (!pattern || !key) return false;
    if (strcmp(pattern, "*") == 0) return key[0] && !strchr(key, ';');
    if (!*pattern) return !*key;
    if (*pattern == '#' || *pattern == '*') {
        for (size_t n = 0; key[n]; ++n) {
            const char c = key[n];
            if (*pattern == '#' ? (c < '0' || c > '9') : (c == '.' || c == ';')) break;
            if (binding_key_doc_matches(pattern + 1, key + n + 1)) return true;
        }
        return false;
    }
    return *pattern == *key && binding_key_doc_matches(pattern + 1, key + 1);
}

const char* binding_template_scheme_name(uint8_t index) {
    return (index < g_scheme_count) ? g_schemes[index].name : nullptr;
}

const BindingSchemeSpec* binding_template_scheme_spec(uint8_t index) {
    return index < g_scheme_count ? &g_schemes[index].spec : nullptr;
}

bool binding_template_scheme_known(const char* scheme, size_t name_len) {
    for (int i = 0; i < g_scheme_count; i++) {
        if (strlen(g_schemes[i].name) == name_len &&
            strncmp(g_schemes[i].name, scheme, name_len) == 0) return true;
    }
    return false;
}

const char* binding_template_validate_params(const char* scheme, size_t name_len, const char* params) {
    static const char* const kEmptyParameter = "binding parameter is required";
    static const char* const kTooFewParameters = "too few binding parameters";
    static const char* const kTooManyParameters = "too many binding parameters";
    static const char* const kUnknownKey = "unknown binding key";
    for (int i = 0; i < g_scheme_count; i++) {
        if (strlen(g_schemes[i].name) == name_len &&
            strncmp(g_schemes[i].name, scheme, name_len) == 0) {
            const BindingSchemeSpec& spec = g_schemes[i].spec;
            if (!params || !params[0]) return spec.min_params ? kEmptyParameter : nullptr;
            uint8_t count = 1;
            bool in_quotes = false;
            int bracket_depth = 0;
            for (const char* p = params; *p; ++p) {
                if (in_quotes && *p == '\\' && p[1]) ++p;
                else if (*p == '"') in_quotes = !in_quotes;
                else if (!in_quotes) {
                    if (*p == '[') ++bracket_depth;
                    else if (*p == ']' && bracket_depth > 0) --bracket_depth;
                    else if (*p == '|' && bracket_depth == 0) break;
                    else if (*p == ';' && bracket_depth == 0) ++count;
                }
            }
            if (count < spec.min_params) return kTooFewParameters;
            if (count > spec.max_params) return kTooManyParameters;
            size_t key_len = 0;
            while (params[key_len] && params[key_len] != ';' && params[key_len] != '|') ++key_len;
            if (spec.validate_first_param && !spec.validate_first_param(params, key_len))
                return "invalid binding parameter";
            if (spec.validation_mode == BINDING_VALIDATION_STRUCTURAL_ONLY || spec.free_form) return nullptr;
            for (uint8_t key_index = 0; key_index < spec.key_count(); ++key_index) {
                const char* key = spec.key_at(key_index);
                if (key && strlen(key) == key_len && strncmp(key, params, key_len) == 0) return nullptr;
            }
            return kUnknownKey;
        }
    }
    return nullptr;
}

// Find a scheme entry by name. Returns nullptr if not found.
static const SchemeEntry* find_scheme(const char* name, size_t name_len) {
    for (int i = 0; i < g_scheme_count; i++) {
        if (strlen(g_schemes[i].name) == name_len &&
            strncmp(g_schemes[i].name, name, name_len) == 0) {
            return &g_schemes[i];
        }
    }
    return nullptr;
}

static char* split_pipe_fallback(char* buf);

static thread_local unsigned s_resolver_depth = 0;
static thread_local unsigned s_resolver_remaining = 0;

bool binding_template_has_stack_headroom(size_t bytes) {
#if defined(ESP_PLATFORM)
    const uintptr_t base = reinterpret_cast<uintptr_t>(pxTaskGetStackStart(nullptr));
    const uintptr_t sp = reinterpret_cast<uintptr_t>(esp_cpu_get_sp());
    return base && sp >= base && sp - base >= bytes;
#else
    (void)bytes;
    return true;
#endif
}

BindingResolvedValueKind binding_template_value_kind(const char* templ) {
    BindingTokenView token;
    if (!binding_template_single_token(templ, &token) ||
        token.params_len >= BINDING_TEMPLATE_MAX_LEN) return BINDING_VALUE_KIND_UNKNOWN;
    const SchemeEntry* entry = find_scheme(token.scheme, token.scheme_len);
    if (!entry || !entry->spec.value_kind) return BINDING_VALUE_KIND_UNKNOWN;
    char params[BINDING_TEMPLATE_MAX_LEN];
    memcpy(params, token.params, token.params_len);
    params[token.params_len] = '\0';
    split_pipe_fallback(params);
    return entry->spec.value_kind(params);
}

BindingResolverStatus binding_template_resolve_registered(const char* scheme, size_t name_len,
                                                          const char* params, char* out,
                                                          size_t out_len) {
    const SchemeEntry* entry = find_scheme(scheme, name_len);
    if (!entry || !entry->resolver) {
        return BINDING_RESOLVER_UNKNOWN;
    }
    if (!s_resolver_depth) s_resolver_remaining = BINDING_MAX_RESOLVER_EVALUATIONS;
    if (s_resolver_depth >= BINDING_MAX_RESOLVER_DEPTH || !s_resolver_remaining ||
        !binding_template_has_stack_headroom(BINDING_RESOLVER_STACK_RESERVE)) {
        if (out && out_len) strlcpy(out, "ERR:binding_limit", out_len);
        return BINDING_RESOLVER_UNAVAILABLE;
    }
    --s_resolver_remaining;
    ++s_resolver_depth;
    const auto status = entry->resolver(params, out, out_len);
    --s_resolver_depth;
    return status;
}

// ============================================================================
// Token parsing helper
// ============================================================================

// Find the next binding token starting at *pos in the template.
// A token is [scheme:params] where scheme is alphanumeric.
// On success, sets scheme_start, scheme_len, params_start, params_len,
// and token_end (points past ']'). Returns true if found.
static bool find_next_token(const char* templ, const char** out_token_start,
                            const char** out_scheme, size_t* out_scheme_len,
                            const char** out_params, size_t* out_params_len,
                            const char** out_token_end, bool* malformed = nullptr) {
    const char* p = templ;
    while (*p) {
        if (*p != '[') { p++; continue; }

        const char* token_start = p;
        p++; // skip '['

        // Parse scheme name (alphanumeric + underscore)
        const char* scheme_start = p;
        while (*p && ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                      (*p >= '0' && *p <= '9') || *p == '_')) {
            p++;
        }
        size_t scheme_len = (size_t)(p - scheme_start);
        if (scheme_len == 0 || *p != ':') {
            // Not a binding token — skip this '['
            p = token_start + 1;
            continue;
        }
        p++; // skip ':'

        // Find closing ']' — params is everything between ':' and ']'
        const char* params_start = p;
        int depth = 1;
        while (*p && depth > 0) {
            if (*p == '[') depth++;
            else if (*p == ']') depth--;
            p++;
        }
        if (depth != 0) {
            if (malformed) {
                *malformed = true;
                return false;
            }
            // Unclosed bracket — skip
            p = token_start + 1;
            continue;
        }
        // p now points past ']'
        size_t params_len = (size_t)(p - 1 - params_start);

        *out_token_start = token_start;
        *out_scheme = scheme_start;
        *out_scheme_len = scheme_len;
        *out_params = params_start;
        *out_params_len = params_len;
        *out_token_end = p;
        return true;
    }
    return false;
}

// Split pipe fallback from params: "actual_params|fallback"
// Finds the LAST '|' at bracket-depth 0, not inside quotes or nested tokens.
// If found, null-terminates at '|' and returns pointer to fallback string.
static char* split_pipe_fallback(char* buf) {
    char* last_pipe = NULL;
    bool in_quotes = false;
    int bracket_depth = 0;
    for (char* p = buf; *p; p++) {
        if (in_quotes && *p == '\\' && p[1]) p++;
        else if (*p == '"') in_quotes = !in_quotes;
        else if (!in_quotes) {
            if (*p == '[') bracket_depth++;
            else if (*p == ']') { if (bracket_depth > 0) bracket_depth--; }
            else if (*p == '|' && bracket_depth == 0) last_pipe = p;
        }
    }
    if (!last_pipe) return NULL;
    *last_pipe = '\0';
    return last_pipe + 1;
}

// ============================================================================
// Public API
// ============================================================================

bool binding_template_has_bindings(const char* label) {
    if (!label) return false;
    const char *ts, *sc, *pm, *te;
    size_t sl, pl;
    return find_next_token(label, &ts, &sc, &sl, &pm, &pl, &te);
}

bool binding_template_well_formed(const char* templ) {
    if (!templ) return false;
    const char* p = templ;
    const char *start, *scheme, *params, *end;
    size_t scheme_len, params_len;
    bool malformed = false;
    while (find_next_token(p, &start, &scheme, &scheme_len, &params, &params_len, &end, &malformed))
        p = end;
    return !malformed;
}

static bool checked_resolution_active = false;
static bool checked_resolution_complete = true;
static bool display_resolution_active = false;
static bool display_resolution_error = false;

bool binding_template_display_resolution_active() {
    return display_resolution_active;
}

bool binding_template_checked_resolution_active() {
    return checked_resolution_active;
}

static size_t utf8_copy_length(const char* text, size_t length, size_t space) {
    if (length <= space) return length;
    while (space && (static_cast<unsigned char>(text[space]) & 0xc0) == 0x80) --space;
    return space;
}

static bool resolve_template(const char* templ, char* out, size_t out_len,
                             BindingResolverStatus* status, bool* complete = nullptr) {
    if (complete) *complete = false;
    if (!templ || !out || out_len == 0) {
        if (out && out_len > 0) out[0] = '\0';
        if (status) *status = BINDING_RESOLVER_UNAVAILABLE;
        if (checked_resolution_active) checked_resolution_complete = false;
        if (display_resolution_active) display_resolution_error = true;
        return false;
    }

    bool any_resolved = false;
    bool fits = true;
    BindingResolverStatus outcome = BINDING_RESOLVER_RESOLVED;
    size_t written = 0;
    const char* p = templ;

    // Null-terminated params buffer for resolver callbacks
    char params_buf[BINDING_TEMPLATE_MAX_LEN];
    const size_t resolved_capacity = checked_resolution_active && out_len > BINDING_TEMPLATE_MAX_LEN + 1
        ? out_len + 1 : BINDING_TEMPLATE_MAX_LEN + 1;
    char* large_resolved = resolved_capacity > BINDING_TEMPLATE_MAX_LEN + 1
        ? static_cast<char*>(malloc(resolved_capacity)) : nullptr;
    if (resolved_capacity > BINDING_TEMPLATE_MAX_LEN + 1 && !large_resolved) {
        LOGW(TAG, "Cannot allocate long binding output");
        out[0] = '\0';
        checked_resolution_complete = false;
        if (display_resolution_active) display_resolution_error = true;
        if (status) *status = BINDING_RESOLVER_UNAVAILABLE;
        return false;
    }

    while (*p && written < out_len - 1) {
        const char *token_start, *scheme, *params, *token_end;
        size_t scheme_len, params_len;

        if (!find_next_token(p, &token_start, &scheme, &scheme_len,
                             &params, &params_len, &token_end)) {
            // No more tokens — copy remaining static text
            size_t remain = strlen(p);
            size_t space = out_len - 1 - written;
            size_t copy = utf8_copy_length(p, remain, space);
            if (copy != remain) fits = false;
            memcpy(out + written, p, copy);
            written += copy;
            p += remain;
            break;
        }

        // Copy static text before token
        size_t prefix_len = (size_t)(token_start - p);
        if (prefix_len > 0) {
            size_t space = out_len - 1 - written;
            size_t copy = utf8_copy_length(p, prefix_len, space);
            memcpy(out + written, p, copy);
            written += copy;
            if (copy != prefix_len) {
                fits = false;
                break;
            }
        }

        // Resolve the token
        const SchemeEntry* entry = find_scheme(scheme, scheme_len);
        if (!entry || !entry->resolver) {
            // Unknown scheme — emit error
            const char* err = "ERR:unknown";
            size_t elen = strlen(err);
            size_t space = out_len - 1 - written;
            size_t copy = elen < space ? elen : space;
            memcpy(out + written, err, copy);
            written += copy;
            outcome = BINDING_RESOLVER_UNKNOWN;
            if (display_resolution_active) display_resolution_error = true;
        } else {
            // Make null-terminated copy of params
            size_t plen = params_len < sizeof(params_buf) - 1 ? params_len : sizeof(params_buf) - 1;
            if (plen != params_len) fits = false;
            memcpy(params_buf, params, plen);
            params_buf[plen] = '\0';

            // Extract pipe fallback before resolving
            char* fallback = split_pipe_fallback(params_buf);

            char small_resolved[BINDING_TEMPLATE_MAX_LEN + 1];
            char* resolved = large_resolved ? large_resolved : small_resolved;
            const bool previous_complete = checked_resolution_complete;
            BindingResolverStatus resolved_status = binding_template_resolve_registered(
                scheme, scheme_len, params_buf, resolved, checked_resolution_active ? resolved_capacity : 128);
            if (display_resolution_active &&
                (resolved_status == BINDING_RESOLVER_UNKNOWN ||
                 resolved_status == BINDING_RESOLVER_OVERFLOW))
                display_resolution_error = true;
            if (resolved_status == BINDING_RESOLVER_RESOLVED) {
                any_resolved = true;
                size_t rlen = strlen(resolved);
                size_t space = out_len - 1 - written;
                size_t copy = utf8_copy_length(resolved, rlen, space);
                if (copy != rlen || (checked_resolution_active && rlen == resolved_capacity - 1)) fits = false;
                memcpy(out + written, resolved, copy);
                written += copy;
            } else {
                if (fallback) {
                    // A supplied fallback fulfills the token even when its source
                    // is unavailable; checked callers may safely use that value.
                    checked_resolution_complete = previous_complete;
                } else if (resolved_status == BINDING_RESOLVER_UNKNOWN) {
                    outcome = BINDING_RESOLVER_UNKNOWN;
                } else if (outcome == BINDING_RESOLVER_RESOLVED) {
                    outcome = BINDING_RESOLVER_UNAVAILABLE;
                }
                // Resolver failed — use pipe fallback or placeholder
                const char* ph = fallback ? fallback : "---";
                size_t phlen = strlen(ph);
                size_t space = out_len - 1 - written;
                size_t copy = utf8_copy_length(ph, phlen, space);
                if (copy != phlen) fits = false;
                memcpy(out + written, ph, copy);
                written += copy;
            }
        }

        p = token_end;
    }

    free(large_resolved);
    out[written] = '\0';
    if (checked_resolution_active && (!fits || *p || outcome != BINDING_RESOLVER_RESOLVED)) {
        checked_resolution_complete = false;
    }
    if (display_resolution_active && (!fits || *p)) display_resolution_error = true;
    if (complete) *complete = fits && !*p && outcome == BINDING_RESOLVER_RESOLVED;
    if (status) *status = outcome;
    return any_resolved;
}

bool binding_template_resolve_checked(const char* templ, char* out, size_t out_len) {
    const bool previous_active = checked_resolution_active;
    const bool previous_complete = checked_resolution_complete;
    checked_resolution_active = true;
    checked_resolution_complete = true;
    bool complete = false;
    resolve_template(templ, out, out_len, nullptr, &complete);
    complete = complete && checked_resolution_complete;
    checked_resolution_active = previous_active;
    checked_resolution_complete = previous_complete && complete;
    return complete;
}

bool binding_template_resolve_display(const char* templ, char* out, size_t out_len) {
    const bool previous_display = display_resolution_active;
    const bool previous_error = display_resolution_error;
    display_resolution_active = true;
    display_resolution_error = false;
    binding_template_resolve_checked(templ, out, out_len);
    const bool valid = !display_resolution_error;
    display_resolution_active = previous_display;
    display_resolution_error = previous_display ? previous_error || !valid : previous_error;
    return valid;
}

bool binding_template_resolve(const char* templ, char* out, size_t out_len) {
    return resolve_template(templ, out, out_len, nullptr);
}

BindingResolverStatus binding_template_resolve_status(const char* templ, char* out,
                                                      size_t out_len) {
    BindingResolverStatus status = BINDING_RESOLVER_UNAVAILABLE;
    resolve_template(templ, out, out_len, &status);
    return status;
}

bool binding_template_single_token(const char* templ, BindingTokenView* token) {
    if (!templ || !token) return false;
    const char *token_start, *token_end;
    BindingTokenView result;
    if (!find_next_token(templ, &token_start, &result.scheme, &result.scheme_len,
                         &result.params, &result.params_len, &token_end) ||
        token_start != templ || *token_end != '\0') return false;
    *token = result;
    return true;
}

bool binding_template_resolve_single_token(const char* templ, char* out, size_t out_len) {
    if (!out || out_len == 0) return false;
    BindingTokenView token;
    if (!binding_template_single_token(templ, &token)) {
        out[0] = '\0';
        return false;
    }

    const SchemeEntry* entry = find_scheme(token.scheme, token.scheme_len);
    if (!entry || !entry->resolver) {
        strlcpy(out, "ERR:unknown", out_len);
        return true;
    }

    char params_buf[BINDING_TEMPLATE_MAX_LEN];
    size_t plen = token.params_len < sizeof(params_buf) - 1 ? token.params_len : sizeof(params_buf) - 1;
    memcpy(params_buf, token.params, plen);
    params_buf[plen] = '\0';

    char* fallback = split_pipe_fallback(params_buf);
    if (binding_template_resolve_registered(token.scheme, token.scheme_len, params_buf, out, out_len) ==
        BINDING_RESOLVER_RESOLVED) {
        return true;
    }

    strlcpy(out, fallback ? fallback : "---", out_len);
    return true;
}

BindingResolverStatus binding_template_acquire_text(const char* templ, BindingTextView* out) {
    if (!out) return BINDING_RESOLVER_UNKNOWN;
    *out = {};
    BindingTokenView token;
    if (!binding_template_single_token(templ, &token) ||
        token.params_len >= BINDING_TEMPLATE_MAX_LEN) return BINDING_RESOLVER_UNKNOWN;
    const SchemeEntry* entry = find_scheme(token.scheme, token.scheme_len);
    if (!entry || !entry->spec.acquire_text) return BINDING_RESOLVER_UNKNOWN;
    char params[BINDING_TEMPLATE_MAX_LEN];
    memcpy(params, token.params, token.params_len);
    params[token.params_len] = '\0';
    split_pipe_fallback(params);
    return entry->spec.acquire_text(params, out);
}

void binding_template_collect_topics(const char* templ, void* user_data) {
    if (!templ) return;

    const char* p = templ;
    char params_buf[BINDING_TEMPLATE_MAX_LEN];

    while (*p) {
        const char *token_start, *scheme, *params, *token_end;
        size_t scheme_len, params_len;

        if (!find_next_token(p, &token_start, &scheme, &scheme_len,
                             &params, &params_len, &token_end)) {
            break;
        }

        const SchemeEntry* entry = find_scheme(scheme, scheme_len);
        if (entry && entry->collector) {
            size_t plen = params_len < sizeof(params_buf) - 1 ? params_len : sizeof(params_buf) - 1;
            memcpy(params_buf, params, plen);
            params_buf[plen] = '\0';
            split_pipe_fallback(params_buf);  // strip fallback before collecting
            entry->collector(params_buf, user_data);
        }

        p = token_end;
    }
}

static bool visit_tokens(const char* templ, binding_token_visitor_fn visitor,
                         void* context, unsigned depth, bool recursive) {
    if (!templ || !visitor) return false;
    const char* p = templ;
    bool complete = true;
    while (*p) {
        const char *start, *scheme, *params, *end;
        size_t scheme_len, params_len;
        if (!find_next_token(p, &start, &scheme, &scheme_len, &params, &params_len, &end)) break;
        if (depth >= 8) return false;
        char buffer[BINDING_TEMPLATE_MAX_LEN];
        if (params_len < sizeof(buffer)) {
            memcpy(buffer, params, params_len);
            buffer[params_len] = '\0';
            split_pipe_fallback(buffer);
            visitor(scheme, scheme_len, buffer, context);
            if (recursive && !visit_tokens(buffer, visitor, context, depth + 1, true)) complete = false;
        } else {
            complete = false;
        }
        p = end;
    }
    return complete;
}

void binding_template_visit_tokens(const char* templ, binding_token_visitor_fn visitor,
                                   void* context) {
    visit_tokens(templ, visitor, context, 0, true);
}

bool binding_template_visit_tokens_checked(const char* templ, binding_token_visitor_fn visitor,
                                           void* context) {
    return visit_tokens(templ, visitor, context, 0, true);
}

bool binding_template_visit_top_level_tokens(const char* templ, binding_token_visitor_fn visitor,
                                             void* context) {
    return visit_tokens(templ, visitor, context, 0, false);
}

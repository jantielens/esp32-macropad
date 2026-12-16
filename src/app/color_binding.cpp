#include "board_config.h"
#include "color_binding.h"

#if HAS_DISPLAY
#include "binding_template.h"
#include "named_colors.h"
#include <string.h>

namespace {
BindingResolverStatus resolve_color_name(const char* name, char* out, size_t size) {
    if (!name || !named_color_name_valid(name, strlen(name)) || size < 8)
        return BINDING_RESOLVER_UNKNOWN;
    if (named_color_get(name, out, size)) return BINDING_RESOLVER_RESOLVED;
    memcpy(out, NAMED_COLOR_MISSING, 8);
    return BINDING_RESOLVER_RESOLVED;
}
const BindingParamDoc kColorParams[] = {
    {"name", "Immutable named color name: 1-24 lowercase letters, digits, _ or -.",
     nullptr, "^[a-z0-9_-]{1,24}$"},
};
const BindingKeyDoc kColorKeys[] = {{"*", "A device-wide named color.", nullptr}};
const BindingExampleDoc kColorExamples[] = {
    {"[color:media-bg]", "Use a reusable background color."},
    {"[color:warning]", "Reuse the warning color in a button or supported widget."},
};
const BindingSchemeDoc kColorDoc = {
    "Appearance", "Resolve a persistent, device-wide named color to #RRGGBB.",
    BINDING_DOC_LIST(kColorParams), BINDING_DOC_LIST(kColorKeys), BINDING_DOC_LIST(kColorExamples),
    nullptr, false, BINDING_DOC_NONE,
    "Manage definitions in Named colors. Missing names resolve to bright magenta (#FF00FF). "
    "Definitions are literal colors only; changing a definition updates its references.",
    nullptr,
};
const BindingAuthoringKey kColorAuthoringKeys[] = {
    binding_authoring_text("*", "#263238"),
};
const BindingAuthoringSpec kColorAuthoring = {kColorAuthoringKeys, 1};
}

void color_binding_init() {
    named_colors_init();
    binding_template_register("color", resolve_color_name, nullptr,
        {1, 1, 1, -1, BINDING_VALIDATION_STANDARD, true, nullptr, nullptr,
         &kColorDoc, &kColorAuthoring, named_color_name_valid});
}
#endif

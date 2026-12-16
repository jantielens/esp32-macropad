#include "template_catalog.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "binding_template.h"
#include "expr_binding.h"
#include "font_store.h"
#include "item_binding.h"
#include "list_source.h"
#include "pad_binding.h"
#include "pad_composition.h"
#if HAS_EXTERNAL_DATA
#include "external_data_config.h"
#endif

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <new>
#include <cmath>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct TemplateCatalog {
    TemplateDefinition definitions[TEMPLATE_CATALOG_MAX_TEMPLATES];
    TemplateNode nodes[TEMPLATE_CATALOG_MAX_NODES];
    ListSourceDescriptor nested_sources[TEMPLATE_CATALOG_MAX_NODES];
    ItemBindingScopeSpec item_scope_specs[TEMPLATE_CATALOG_MAX_NODES];
    size_t count = 0;
    size_t node_count = 0;
    size_t item_scope_count = 0;
    size_t text_length = 0;
    size_t pool_used = 0;
    size_t pool_capacity = 0;
    char* text = nullptr;
    char* pool = nullptr;
};

bool template_geometry_decode(const char* text, bool position, float* output, bool* is_percent) {
    if (!text || !*text || !output || !is_percent) return false;
    const char* p = text;
    if (*p == '-' || *p == '+') ++p;
    bool digit = false, dot = false;
    for (; *p && *p != '%'; ++p) {
        if (*p >= '0' && *p <= '9') digit = true;
        else if (*p == '.' && !dot) dot = true;
        else return false;
    }
    if (!digit || (*p == '%' && p[1])) return false;
    char* end = nullptr;
    const double value = strtod(text, &end);
    if (end != p || !std::isfinite(value)) return false;
    const bool percent = *p == '%';
    const double limit = percent ? 1000.0 : 4096.0;
    if (value < (position ? -limit : 0.0) || value > limit) return false;
    *output = static_cast<float>(value);
    *is_percent = percent;
    return true;
}

bool template_geometry_pixels(float value, bool percent, int32_t axis, bool position, int32_t* output) {
    if (!output || axis < 0) return false;
    const double pixels = percent ? value * axis / 100.0 : value;
    if (pixels < (position ? -4096.0 : 0.0) || pixels > 4096.0) return false;
    *output = static_cast<int32_t>(std::round(pixels));
    return true;
}

namespace {

bool valid_utf8(const char* data, size_t length) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(data);
    for (size_t i = 0; i < length;) {
        const unsigned char first = bytes[i++];
        if (first < 0x80) {
            if (!first) return false;
            continue;
        }
        unsigned remaining;
        uint32_t value;
        uint32_t minimum;
        if (first >= 0xc2 && first <= 0xdf) {
            remaining = 1; value = first & 0x1f; minimum = 0x80;
        } else if (first >= 0xe0 && first <= 0xef) {
            remaining = 2; value = first & 0x0f; minimum = 0x800;
        } else if (first >= 0xf0 && first <= 0xf4) {
            remaining = 3; value = first & 0x07; minimum = 0x10000;
        } else {
            return false;
        }
        if (remaining > length - i) return false;
        while (remaining--) {
            const unsigned char next = bytes[i++];
            if ((next & 0xc0) != 0x80) return false;
            value = (value << 6) | (next & 0x3f);
        }
        if (value < minimum || value > 0x10ffff ||
            (value >= 0xd800 && value <= 0xdfff)) return false;
    }
    return true;
}

class JsonSyntax {
public:
    JsonSyntax(const char* data, size_t length) : data_(data), length_(length) {}

    bool document() {
        whitespace();
        if (!value(0)) return false;
        whitespace();
        return pos_ == length_;
    }

    bool invalid_unicode() const { return invalid_unicode_; }
    bool too_deep() const { return too_deep_; }

private:
    bool take(char c) {
        if (pos_ >= length_ || data_[pos_] != c) return false;
        ++pos_;
        return true;
    }

    void whitespace() {
        while (pos_ < length_ &&
               (data_[pos_] == ' ' || data_[pos_] == '\t' ||
                data_[pos_] == '\r' || data_[pos_] == '\n')) ++pos_;
    }

    static int hex(char c) {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    }

    bool unicode_escape(uint16_t& value) {
        value = 0;
        for (unsigned i = 0; i < 4; ++i) {
            if (pos_ >= length_) return false;
            const int digit = hex(data_[pos_++]);
            if (digit < 0) return false;
            value = static_cast<uint16_t>((value << 4) | digit);
        }
        return true;
    }

    bool string() {
        if (!take('"')) return false;
        while (pos_ < length_) {
            const unsigned char c = static_cast<unsigned char>(data_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return false;
            if (c != '\\') continue;
            if (pos_ >= length_) return false;
            const char escaped = data_[pos_++];
            if (escaped == '"' || escaped == '\\' || escaped == '/' ||
                escaped == 'b' || escaped == 'f' || escaped == 'n' ||
                escaped == 'r' || escaped == 't') continue;
            if (escaped != 'u') return false;
            uint16_t code;
            if (!unicode_escape(code)) return false;
            if (!code || (code >= 0xdc00 && code <= 0xdfff)) {
                invalid_unicode_ = true;
                return false;
            }
            if (code >= 0xd800 && code <= 0xdbff) {
                uint16_t low;
                if (!take('\\') || !take('u') || !unicode_escape(low) ||
                    low < 0xdc00 || low > 0xdfff) {
                    invalid_unicode_ = true;
                    return false;
                }
            }
        }
        return false;
    }

    bool number() {
        take('-');
        if (take('0')) {
            if (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9') return false;
        } else {
            if (pos_ >= length_ || data_[pos_] < '1' || data_[pos_] > '9') return false;
            do { ++pos_; } while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9');
        }
        if (take('.')) {
            const size_t start = pos_;
            while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9') ++pos_;
            if (start == pos_) return false;
        }
        if (take('e') || take('E')) {
            if (!take('+')) take('-');
            const size_t start = pos_;
            while (pos_ < length_ && data_[pos_] >= '0' && data_[pos_] <= '9') ++pos_;
            if (start == pos_) return false;
        }
        return true;
    }

    bool literal(const char* word) {
        const size_t size = strlen(word);
        if (size > length_ - pos_ || memcmp(data_ + pos_, word, size)) return false;
        pos_ += size;
        return true;
    }

    bool container(unsigned depth, char open, char close) {
        if (depth >= TEMPLATE_CATALOG_JSON_NESTING) {
            too_deep_ = true;
            return false;
        }
        ++pos_;
        whitespace();
        if (take(close)) return true;
        do {
            whitespace();
            if (open == '{') {
                if (!string()) return false;
                whitespace();
                if (!take(':')) return false;
                whitespace();
            }
            if (!value(depth + 1)) return false;
            whitespace();
            if (take(close)) return true;
            if (!take(',')) return false;
        } while (true);
    }

    bool value(unsigned depth) {
        if (pos_ >= length_) return false;
        switch (data_[pos_]) {
            case '{': return container(depth, '{', '}');
            case '[': return container(depth, '[', ']');
            case '"': return string();
            case 't': return literal("true");
            case 'f': return literal("false");
            case 'n': return literal("null");
            default: return number();
        }
    }

    const char* data_;
    size_t length_;
    size_t pos_ = 0;
    bool invalid_unicode_ = false;
    bool too_deep_ = false;
};

bool fail(TemplateCatalogError* error, const char* code, const char* message) {
    if (error) {
        snprintf(error->code, sizeof(error->code), "%s", code);
        snprintf(error->message, sizeof(error->message), "%s", message);
    }
    return false;
}

}

bool template_catalog_validate_json(const char* data, size_t length, TemplateCatalogError* error) {
    if (error) *error = {};
    if (length > TEMPLATE_CATALOG_MAX_BYTES)
        return fail(error, "input_limit", "Catalog exceeds 128 KiB");
    if (!data || !length) return fail(error, "invalid_json", "Catalog is empty");
    if (!valid_utf8(data, length)) return fail(error, "invalid_utf8", "Invalid UTF-8 or NUL");
    JsonSyntax syntax(data, length);
    if (!syntax.document()) {
        if (syntax.invalid_unicode()) return fail(error, "invalid_utf8", "Invalid Unicode escape");
        if (syntax.too_deep()) return fail(error, "input_limit", "JSON nesting exceeds 24");
        return fail(error, "invalid_json", "Invalid JSON");
    }
    return true;
}

namespace {

class CatalogJsonAllocator : public ArduinoJson::Allocator {
    struct alignas(max_align_t) Header { size_t capacity; };
public:
    void* allocate(size_t size) override {
        if (size > SIZE_MAX - sizeof(Header)) return nullptr;
        auto* header = static_cast<Header*>(
            heap_caps_malloc(sizeof(Header) + size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!header) return nullptr;
        header->capacity = size;
        return header + 1;
    }
    void deallocate(void* pointer) override {
        if (pointer) heap_caps_free(static_cast<Header*>(pointer) - 1);
    }
    void* reallocate(void* pointer, size_t size) override {
        if (!pointer) return allocate(size);
        if (!size) {
            deallocate(pointer);
            return nullptr;
        }
        auto* header = static_cast<Header*>(pointer) - 1;
        // ArduinoJson assumes shrinking a string cannot fail.
        if (size <= header->capacity) return pointer;
        if (size > SIZE_MAX - sizeof(Header)) return nullptr;
        auto* next = static_cast<Header*>(
            heap_caps_realloc(header, sizeof(Header) + size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!next) return nullptr;
        next->capacity = size;
        return next + 1;
    }
};

struct BindingCheck {
    const ListSourceDescriptor* source;
    const char* item_scope;
    const ItemBindingScopeSpec* item_scopes;
    const char* code = nullptr;
    const char* message = nullptr;
};

struct ExpressionDepthCheck {
    unsigned depth = 0;
    bool invalid = false;
};

void check_expression_depth(const char* scheme, size_t scheme_len, const char* params, void* context) {
    auto& check = *static_cast<ExpressionDepthCheck*>(context);
    if (check.invalid) return;
    const bool expression = scheme_len == 4 && !strncmp(scheme, "expr", 4);
    if (expression && ++check.depth > EXPR_BINDING_MAX_DEPTH) {
        check.invalid = true;
    } else if (!binding_template_visit_top_level_tokens(params, check_expression_depth, &check)) {
        check.invalid = true;
    }
    if (expression) --check.depth;
}

void check_binding_token(const char* scheme, size_t scheme_len, const char* params, void* context) {
    auto& check = *static_cast<BindingCheck*>(context);
    if (check.code) return;
    if (!binding_template_scheme_known(scheme, scheme_len)) {
        check.code = "invalid_binding";
        check.message = "Unknown binding scheme";
        return;
    }
    if (binding_template_validate_params(scheme, scheme_len, params)) {
        check.code = "invalid_binding";
        check.message = "Invalid binding parameters";
        return;
    }
    if (scheme_len == 4 && !strncmp(scheme, "item", 4)) {
        const size_t length = strcspn(params, ";");
        const char* dot = static_cast<const char*>(memchr(params, '.', length));
        if (!check.source) {
            check.code = "invalid_binding";
            check.message = "Item binding is unavailable outside a repeat";
        } else if (!dot) {
            check.code = "invalid_binding";
            check.message = "Item binding must use its named repeat scope";
        } else {
            const size_t scope_length = static_cast<size_t>(dot - params);
            const size_t field_length = length - scope_length - 1;
            if (field_length > LIST_SOURCE_MAX_FIELD_BYTES) {
                check.code = "invalid_item_field";
                check.message = "Unknown item field";
                return;
            }
            char scope_name[33];
            char field[LIST_SOURCE_MAX_FIELD_BYTES + 1];
            if (scope_length >= sizeof(scope_name)) {
                check.code = "invalid_binding";
                check.message = "Item binding must use its named repeat scope";
                return;
            }
            memcpy(scope_name, params, scope_length);
            scope_name[scope_length] = '\0';
            memcpy(field, dot + 1, field_length);
            field[field_length] = '\0';
            const ItemBindingScopeSpec* scope = check.item_scopes;
            while (scope && strcmp(scope->name, scope_name)) scope = scope->previous;
            if (scope && list_source_field(scope->source, field)) return;
            if (!check.item_scopes && check.item_scope &&
                !strcmp(check.item_scope, scope_name) && list_source_field(check.source, field)) return;
            check.code = scope ? "invalid_item_field" : "invalid_binding";
            check.message = scope ? "Unknown item field" : "Item binding must use its named repeat scope";
        }
    }
}

void visit_node_properties(const TemplateNode& node, char* path, size_t capacity,
                           TemplateCatalogBindingVisitor visitor, void* context);

class CatalogParser {
public:
    CatalogParser(TemplateCatalog& catalog, TemplateCatalogError* error)
        : catalog_(catalog), error_(error) {
        path_[0] = '$';
        path_[1] = '\0';
    }

    bool parse(JsonVariantConst input) {
        if (!input.is<JsonObjectConst>()) return reject("invalid_schema", "Catalog must be an object");
        JsonObjectConst object = input.as<JsonObjectConst>();
        if (!keys(object, "schema", "templates")) return false;
        if (!object["schema"].is<unsigned>() || object["schema"].as<unsigned>() != 2) {
            Path path(*this, ".schema");
            return reject("unsupported_schema", "Unsupported catalog schema");
        }
        if (!object["templates"].is<JsonArrayConst>()) {
            Path path(*this, ".templates");
            return reject("invalid_type", "Templates must be an array");
        }
        JsonArrayConst templates = object["templates"].as<JsonArrayConst>();
        if (templates.size() > TEMPLATE_CATALOG_MAX_TEMPLATES) {
            Path path(*this, ".templates");
            return reject("input_limit", "Too many templates");
        }
        Path templates_path(*this, ".templates");
        size_t index = 0;
        for (JsonVariantConst entry : templates) {
            char segment[16];
            snprintf(segment, sizeof(segment), "[%u]", static_cast<unsigned>(index++));
            Path entry_path(*this, segment);
            if (!definition(entry)) return false;
        }
        return true;
    }

private:
    class Path {
    public:
        Path(CatalogParser& parser, const char* segment)
            : parser_(parser), length_(strlen(parser.path_)), complete_(parser.path_complete_) {
            const size_t added = strlen(segment);
            if (added < sizeof(parser.path_) - length_)
                memcpy(parser.path_ + length_, segment, added + 1);
            else parser.path_complete_ = false;
        }
        ~Path() { parser_.path_[length_] = '\0'; parser_.path_complete_ = complete_; }
    private:
        CatalogParser& parser_;
        size_t length_;
        bool complete_;
    };

    class ItemScopeContext {
    public:
        ItemScopeContext(CatalogParser& parser, const ItemBindingScopeSpec* scopes)
            : parser_(parser), previous_(parser.active_item_scopes_) {
            parser_.active_item_scopes_ = scopes;
        }
        ~ItemScopeContext() { parser_.active_item_scopes_ = previous_; }
    private:
        CatalogParser& parser_;
        const ItemBindingScopeSpec* previous_;
    };

    bool reject(const char* code, const char* message) {
        if (error_) {
            snprintf(error_->code, sizeof(error_->code), "%s", code);
            snprintf(error_->message, sizeof(error_->message), "%s", message);
            snprintf(error_->template_id, sizeof(error_->template_id), "%s", current_id_ ? current_id_ : "");
            if (path_complete_) snprintf(error_->path, sizeof(error_->path), "%s", path_);
        }
        return false;
    }

    bool keys(JsonObjectConst object, const char* a, const char* b = nullptr,
              const char* c = nullptr, const char* d = nullptr, const char* e = nullptr,
              const char* f = nullptr, const char* g = nullptr, const char* h = nullptr,
              const char* i = nullptr, const char* j = nullptr, const char* k = nullptr,
              const char* l = nullptr, const char* m = nullptr, const char* n = nullptr,
              const char* o = nullptr, const char* p = nullptr,
              const char* q = nullptr, const char* r = nullptr, const char* s = nullptr,
              const char* t = nullptr) {
        const char* allowed[] = {a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t};
        for (JsonPairConst pair : object) {
            JsonString key = pair.key();
            if (!key.c_str() || strlen(key.c_str()) != key.size() ||
                !valid_utf8(key.c_str(), key.size()))
                return reject("invalid_utf8", "Invalid property name");
            bool found = false;
            for (const char* name : allowed) if (name && !strcmp(name, key.c_str())) found = true;
            if (!found) {
                char segment[192];
                size_t used = 0;
                bool simple = key.size() > 0;
                if (simple && key.c_str()[0] >= '0' && key.c_str()[0] <= '9') simple = false;
                for (size_t n = 0; n < key.size(); ++n) {
                    const char ch = key.c_str()[n];
                    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                          (ch >= '0' && ch <= '9') || ch == '_')) simple = false;
                }
                if (simple && key.size() + 2 <= sizeof(segment)) {
                    segment[used++] = '.';
                    memcpy(segment + used, key.c_str(), key.size());
                    used += key.size();
                    segment[used] = '\0';
                } else {
                    segment[used++] = '[';
                    segment[used++] = '"';
                    static const char digits[] = "0123456789abcdef";
                    bool fits = true;
                    for (size_t n = 0; n < key.size(); ++n) {
                        const unsigned char ch = static_cast<unsigned char>(key.c_str()[n]);
                        const size_t needed = ch < 0x20 ? 6 : (ch == '"' || ch == '\\' ? 2 : 1);
                        if (used + needed + 3 > sizeof(segment)) { fits = false; break; }
                        if (ch == '"' || ch == '\\') segment[used++] = '\\';
                        if (ch < 0x20) {
                            segment[used++] = '\\'; segment[used++] = 'u';
                            segment[used++] = '0'; segment[used++] = '0';
                            segment[used++] = digits[ch >> 4]; segment[used++] = digits[ch & 15];
                        } else segment[used++] = static_cast<char>(ch);
                    }
                    if (!fits) {
                        path_complete_ = false;
                        segment[0] = '\0';
                    } else {
                        segment[used++] = '"';
                        segment[used++] = ']';
                        segment[used] = '\0';
                    }
                }
                Path path(*this, segment);
                return reject("invalid_property", "Unknown property");
            }
        }
        return true;
    }

    const char* copy_text(const char* text, size_t length, size_t maximum, bool nonempty) {
        if (!text || !valid_utf8(text, length) || strlen(text) != length) {
            reject("invalid_utf8", "Invalid UTF-8 or NUL in string");
            return nullptr;
        }
        if ((nonempty && !length) || length > maximum) {
            reject("input_limit", "String length is outside the allowed range");
            return nullptr;
        }
        if (length + 1 > catalog_.pool_capacity - catalog_.pool_used) {
            reject("out_of_memory", "Catalog string storage is exhausted");
            return nullptr;
        }
        char* result = catalog_.pool + catalog_.pool_used;
        memcpy(result, text, length);
        result[length] = '\0';
        catalog_.pool_used += length + 1;
        return result;
    }

    const char* copy_string(JsonVariantConst value, size_t maximum, bool nonempty) {
        if (!value.is<const char*>()) {
            reject("invalid_type", "Expected a string");
            return nullptr;
        }
        JsonString string = value.as<JsonString>();
        return copy_text(string.c_str(), string.size(), maximum, nonempty);
    }

    const char* copy_current_path() {
        const size_t length = strlen(path_);
        if (length + 1 > catalog_.pool_capacity - catalog_.pool_used) {
            reject("out_of_memory", "Catalog string storage is exhausted");
            return nullptr;
        }
        char* result = catalog_.pool + catalog_.pool_used;
        memcpy(result, path_, length + 1);
        catalog_.pool_used += length + 1;
        return result;
    }

    bool definition(JsonVariantConst input) {
        current_id_ = nullptr;
        if (!input.is<JsonObjectConst>()) return reject("invalid_type", "Template must be an object");
        JsonObjectConst object = input.as<JsonObjectConst>();
        if (!keys(object, "id", "name", "view", "variants")) return false;
        TemplateDefinition& def = catalog_.definitions[catalog_.count];
        {
            Path path(*this, ".id");
            def.id = copy_string(object["id"], 32, false);
            if (!def.id) return false;
            if (!def.id[0]) return reject("invalid_id", "Invalid template ID");
            for (const char* p = def.id; *p; ++p) {
                const char ch = *p;
                if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_' || ch == '-'))
                    return reject("invalid_id", "Invalid template ID");
            }
            current_id_ = def.id;
            for (size_t i = 0; i < catalog_.count; ++i)
                if (!strcmp(catalog_.definitions[i].id, def.id))
                    return reject("duplicate_id", "Duplicate template ID");
        }
        {
            Path path(*this, ".name");
            def.name = copy_string(object["name"], 64, true);
            if (!def.name) return false;
        }
        const size_t first_node = catalog_.node_count;
        template_nodes_ = 0;
        repeat_count_ = 0;
        scroll_count_ = 0;
        {
            Path path(*this, ".view");
            if (!node(object["view"], def.root)) return false;
        }
        if (object.containsKey("variants")) {
            Path variants_path(*this, ".variants");
            if (!object["variants"].is<JsonArrayConst>())
                return reject("invalid_type", "Variants must be an array");
            JsonArrayConst variants = object["variants"].as<JsonArrayConst>();
            if (variants.size() > TEMPLATE_CATALOG_MAX_VARIANTS)
                return reject("input_limit", "Too many responsive variants");
            size_t variant_index = 0;
            for (JsonVariantConst value : variants) {
                char segment[16];
                snprintf(segment, sizeof(segment), "[%u]", static_cast<unsigned>(variant_index));
                Path variant_path(*this, segment);
                if (!value.is<JsonObjectConst>())
                    return reject("invalid_type", "Variant must be an object");
                JsonObjectConst variant = value.as<JsonObjectConst>();
                if (!keys(variant, "min_width", "min_height", "view")) return false;
                TemplateResponsiveVariant& output = def.variants[variant_index];
                {
                    Path path(*this, ".min_width");
                    if (!number(variant, "min_width", 4096, output.min_width)) return false;
                }
                {
                    Path path(*this, ".min_height");
                    if (!number(variant, "min_height", 4096, output.min_height)) return false;
                }
                if (!output.min_width && !output.min_height) {
                    Path path(*this, ".min_width");
                    return reject("invalid_property", "Variant requires a nonzero minimum dimension");
                }
                for (size_t i = 0; i < variant_index; ++i)
                    if (def.variants[i].min_width == output.min_width &&
                        def.variants[i].min_height == output.min_height) {
                        Path path(*this, ".min_width");
                        return reject("invalid_property", "Duplicate responsive breakpoint");
                    }
                template_nodes_ = 0;
                repeat_count_ = 0;
                scroll_count_ = 0;
                {
                    Path path(*this, ".view");
                    if (!node(variant["view"], output.root)) return false;
                }
                ++variant_index;
                def.variant_count = static_cast<uint8_t>(variant_index);
            }
        }
        if (!validate_bindings(first_node)) return false;
        ++catalog_.count;
        current_id_ = nullptr;
        return true;
    }

    bool number(JsonObjectConst object, const char* name, unsigned maximum, uint16_t& output) {
        if (!object.containsKey(name)) return true;
        Path path(*this, ".");
        Path property(*this, name);
        JsonVariantConst value = object[name];
        if (!value.is<unsigned>() || value.as<unsigned>() > maximum)
            return reject("invalid_type", "Expected a whole number in range");
        output = static_cast<uint16_t>(value.as<unsigned>());
        return true;
    }

    bool geometry_string(JsonVariantConst value, const ListSourceDescriptor* source,
                         const char* item_scope, bool position, const char*& output) {
        output = copy_string(value, 191, true);
        if (!output || !binding(output, source, item_scope)) return false;
        float parsed = 0;
        bool percent = false;
        if (!binding_template_has_bindings(output) &&
            !template_geometry_decode(output, position, &parsed, &percent))
            return reject("invalid_property", "Invalid overlay geometry");
        return true;
    }

    bool draw_value(JsonVariantConst input, TemplateDrawValue& out, bool percent_allowed,
                    float minimum, float maximum) {
        out = {};
        if (input.is<const char*>()) {
            out.binding = copy_string(input, 191, true);
            if (!out.binding) return false;
            if (binding_template_has_bindings(out.binding)) return true;
            if (!template_geometry_decode(out.binding, true, &out.value, &out.percent) ||
                (!percent_allowed && out.percent) || out.value < minimum || out.value > maximum)
                return reject("invalid_property", "Invalid drawing value");
            out.binding = nullptr;
            return true;
        }
        if (!input.is<double>()) return reject("invalid_type", "Drawing value must be numeric or a binding");
        const double value = input.as<double>();
        if (!std::isfinite(value) || value < minimum || value > maximum)
            return reject("invalid_property", "Drawing value outside range");
        out.value = static_cast<float>(value);
        return true;
    }

    bool draw_pair(JsonVariantConst input, TemplateDrawValue* out) {
        if (!input.is<JsonArrayConst>() || input.as<JsonArrayConst>().size() != 2)
            return reject("invalid_type", "Drawing point must contain two coordinates");
        for (unsigned i = 0; i < 2; ++i) {
            char segment[8];
            snprintf(segment, sizeof(segment), "[%u]", i);
            Path path(*this, segment);
            if (!draw_value(input[i], out[i], true, -4096, 4096)) return false;
        }
        return true;
    }

    bool drawing(JsonObjectConst object, TemplateNode& node,
                 const ListSourceDescriptor* source, const char* scope) {
        const bool arc = node.type == TemplateNodeType::Arc;
        const bool polygon = node.type == TemplateNodeType::Polygon;
        if (!keys(object, "type", "color", "visible_if", "visibility",
                  arc ? "center" : "points", arc ? "radius" : "pivot",
                  arc ? "start" : "angle", arc ? "sweep" : "repeat",
                  arc ? nullptr : "step", polygon ? nullptr : "stroke",
                  polygon ? nullptr : "rounded")) return false;
        void* memory = heap_caps_malloc(sizeof(TemplateDrawing), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) return reject("out_of_memory", "Cannot allocate drawing");
        node.drawing = new(memory) TemplateDrawing;
        auto& draw = *node.drawing;
        node.height.mode = TemplateSizeMode::Fill;
        draw.pivot[0].value = draw.pivot[1].value = 50;
        draw.pivot[0].percent = draw.pivot[1].percent = true;
        draw.stroke.value = 1;
        if (object.containsKey("rounded")) {
            Path path(*this, ".rounded");
            if (!object["rounded"].is<bool>())
                return reject("invalid_type", "Rounded must be a boolean");
            draw.rounded = object["rounded"].as<bool>();
        }
        if (!color(object, "color", false, source, scope, draw.color)) return false;
        if (object.containsKey("visible_if")) {
            Path path(*this, ".visible_if");
            node.visible_if = copy_string(object["visible_if"], 191, true);
            if (!node.visible_if) return false;
        }
        if (object.containsKey("visibility")) {
            Path path(*this, ".visibility");
            const char* value = copy_string(object["visibility"], 16, true);
            if (!value) return false;
            if (!node.visible_if) return reject("invalid_property", "Visibility requires visible_if");
            if (!strcmp(value, "collapsed")) node.visibility = TemplateVisibility::Collapsed;
            else if (strcmp(value, "hidden")) return reject("invalid_property", "Invalid visibility mode");
        }
        if (arc) {
            { Path path(*this, ".center"); if (!draw_pair(object["center"], draw.center)) return false; }
        } else {
            Path path(*this, ".points");
            if (!object["points"].is<JsonArrayConst>()) return reject("invalid_type", "Points must be an array");
            auto points = object["points"].as<JsonArrayConst>();
            const size_t count = points.size();
            if (count > TEMPLATE_DRAW_MAX_POINTS || count < (polygon ? 3u : 2u) ||
                (node.type == TemplateNodeType::Line && count != 2))
                return reject("input_limit", "Invalid drawing point count");
            draw.point_count = static_cast<uint8_t>(count);
            for (unsigned i = 0; i < count; ++i) {
                char segment[8]; snprintf(segment, sizeof(segment), "[%u]", i);
                Path index(*this, segment);
                if (!draw_pair(points[i], draw.points[i])) return false;
            }
        }
        if (!arc && object.containsKey("pivot")) {
            Path path(*this, ".pivot");
            if (!draw_pair(object["pivot"], draw.pivot)) return false;
        }
        struct Field { const char* name; TemplateDrawValue* value; bool percent; float min, max; bool required; };
        const Field fields[] = {
            {"radius", &draw.radius, true, 0, 4096, arc},
            {"start", &draw.start, false, -3600, 3600, arc},
            {"sweep", &draw.sweep, false, 0, 360, arc},
            {"angle", &draw.angle, false, -3600, 3600, false},
            {"step", &draw.step, false, -3600, 3600, false},
            {"stroke", &draw.stroke, true, 0.01f, 64, false},
        };
        for (const auto& field : fields) {
            if (!object.containsKey(field.name) && !field.required) continue;
            Path dot(*this, "."); Path path(*this, field.name);
            if (!object.containsKey(field.name))
                return reject("invalid_property", "Missing drawing property");
            if (!draw_value(object[field.name], *field.value, field.percent, field.min, field.max)) return false;
            if (!field.value->binding && !strcmp(field.name, "radius") && field.value->value <= 0)
                return reject("invalid_property", "Radius must be positive");
            if (!field.value->binding && !strcmp(field.name, "stroke") &&
                !field.value->percent && field.value->value < 1)
                return reject("invalid_property", "Pixel stroke must be at least one");
        }
        uint16_t repeat = 1;
        if (!number(object, "repeat", 60, repeat) || !repeat)
            return reject("invalid_property", "Repeat must be between 1 and 60");
        draw.repeat = static_cast<uint8_t>(repeat);
        return true;
    }

    bool position(JsonObjectConst object, const char* name, const ListSourceDescriptor* source,
                  const char* item_scope,
                  TemplatePosition& output) {
        if (!object.containsKey(name)) return true;
        Path dot(*this, ".");
        Path property(*this, name);
        JsonVariantConst value = object[name];
        if (value.is<int>() && value.as<int>() >= -4096 && value.as<int>() <= 4096) {
            output.value = static_cast<int16_t>(value.as<int>());
            return true;
        }
        return geometry_string(value, source, item_scope, true, output.geometry);
    }

    bool dimension(JsonObjectConst object, const char* name, bool root, bool width,
                   bool overlay_child, const ListSourceDescriptor* source,
                   const char* item_scope, TemplateSize& output) {
        if (!object.containsKey(name)) return true;
        Path dot(*this, ".");
        Path property(*this, name);
        JsonVariantConst value = object[name];
        if (value.is<const char*>()) {
            JsonString string = value.as<JsonString>();
            if (!string.c_str() || strlen(string.c_str()) != string.size())
                return reject("invalid_utf8", "Invalid size string");
            if (!strcmp(string.c_str(), "fill")) output.mode = TemplateSizeMode::Fill;
            else if (!width && !strcmp(string.c_str(), "auto")) output.mode = TemplateSizeMode::Auto;
            else if (overlay_child) {
                output.mode = TemplateSizeMode::Fixed;
                if (!geometry_string(value, source, item_scope, false, output.geometry)) return false;
            } else return reject("invalid_property", "Unsupported size");
        } else if (value.is<unsigned>() && (overlay_child || value.as<unsigned>() >= 1) &&
                   value.as<unsigned>() <= 4096) {
            output.mode = TemplateSizeMode::Fixed;
            output.value = static_cast<uint16_t>(value.as<unsigned>());
        } else return reject("invalid_type", "Invalid size");
        if (root && output.mode != TemplateSizeMode::Fill)
            return reject("invalid_layout", "Root size must fill its bounds");
        return true;
    }

#if HAS_EXTERNAL_DATA
    bool external_path(const char* value, bool allow_root) {
        if (!value || !*value) return false;
        if (allow_root && !strcmp(value, ".")) return true;
        if (strlen(value) > 47 || value[0] == '.' || value[strlen(value) - 1] == '.') return false;
        for (const char* p = value; *p; ++p) {
            if (*p == '.') {
                if (p[1] == '.') return false;
            } else if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
                         (*p >= '0' && *p <= '9') || *p == '_')) {
                return false;
            }
        }
        return true;
    }

    bool parse_external_collection(JsonObjectConst definition, uint16_t index,
                                   TemplateNode& result) {
        if (!keys(definition, "source", "path", "layout", "window", "fields")) return false;
        if (!definition["source"].is<const char*>()) {
            Path path(*this, ".source");
            return reject("invalid_type", "External source name must be a string");
        }
        {
            Path path(*this, ".source");
            const char* name = copy_string(definition["source"], EXTERNAL_DATA_NAME_BYTES - 1, true);
            if (!name || !external_data_valid_name(name, strlen(name)))
                return reject("invalid_source", "Invalid external source name");
            result.external_name = name;
        }
        {
            Path path(*this, ".path");
            const char* value = copy_string(definition["path"], 47, true);
            if (!value || !external_path(value, true))
                return reject("invalid_source", "Invalid external collection path");
            result.external_path = value;
        }
        {
            Path path(*this, ".layout");
            const char* layout = copy_string(definition["layout"], 16, true);
            if (!layout) return false;
            if (!strcmp(layout, "objects")) result.external_objects = true;
            else if (strcmp(layout, "parallel"))
                return reject("invalid_source", "Layout must be objects or parallel");
        }
        {
            Path path(*this, ".window");
            JsonObjectConst window = definition["window"].as<JsonObjectConst>();
            if (window.isNull() || !keys(window, "offset", "from", "count", "order_by")) return false;
            if (window.containsKey("offset") == window.containsKey("from"))
                return reject("invalid_source", "Window requires exactly one of offset or from");
            if (window.containsKey("order_by") && !window.containsKey("from"))
                return reject("invalid_source", "Window order_by requires from");
            if (!window["count"].is<unsigned>() || !window["count"].as<unsigned>() ||
                window["count"].as<unsigned>() > LIST_SOURCE_MAX_ITEMS) {
                Path count_path(*this, ".count");
                return reject("input_limit", "Window count must be between 1 and 20");
            }
            result.external_limit = static_cast<uint8_t>(window["count"].as<unsigned>());
            if (window.containsKey("offset")) {
                if (!window["offset"].is<unsigned>()) {
                    Path offset_path(*this, ".offset");
                    return reject("invalid_type", "Window offset must be a whole number");
                }
                result.external_offset = window["offset"].as<size_t>();
                if (result.external_offset > 16384) {
                    Path offset_path(*this, ".offset");
                    return reject("input_limit", "Window offset exceeds the bounded source range");
                }
            } else {
                Path from_path(*this, ".from");
                result.external_window_path = copy_string(window["from"], 47, true);
                if (!result.external_window_path ||
                    !external_path(result.external_window_path, true))
                    return reject("invalid_source", "Invalid rolling window path");
                result.external_window_from = true;
            }
        }
        JsonObjectConst fields = definition["fields"].as<JsonObjectConst>();
        if (fields.isNull() || !fields.size() || fields.size() > LIST_SOURCE_MAX_FIELDS) {
            Path fields_path(*this, ".fields");
            return reject("input_limit", "External collection requires 1 to 8 mapped fields");
        }
        void* memory = heap_caps_malloc(sizeof(ListSourceField) * fields.size(),
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) return reject("out_of_memory", "Cannot allocate external collection schema");
        result.external_fields = static_cast<ListSourceField*>(memory);
        for (size_t i = 0; i < fields.size(); ++i)
            new (&result.external_fields[i]) ListSourceField{};
        uint8_t field_count = 0;
        bool have_id = false;
        for (JsonPairConst pair : fields) {
            const JsonString key = pair.key();
            if (!key.c_str() || !key.size() || key.size() > LIST_SOURCE_MAX_FIELD_BYTES) {
                Path fields_path(*this, ".fields");
                return reject("invalid_property", "Invalid external item field name");
            }
            for (size_t i = 0; i < key.size(); ++i) {
                const char ch = key.c_str()[i];
                if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                      (ch >= '0' && ch <= '9') || ch == '_')) {
                    Path fields_path(*this, ".fields");
                    return reject("invalid_property", "Invalid external item field name");
                }
            }
            char field_path[LIST_SOURCE_MAX_FIELD_BYTES + 16];
            snprintf(field_path, sizeof(field_path), ".fields.%s", key.c_str());
            Path field_scope(*this, field_path);
            if (!pair.value().is<JsonObjectConst>()) return reject("invalid_type", "Field mapping must be an object");
            JsonObjectConst mapping = pair.value().as<JsonObjectConst>();
            if (!keys(mapping, "path", "type", "optional")) return false;
            const char* mapping_path = copy_string(mapping["path"], 47, true);
            const char* type_name = copy_string(mapping["type"], 16, true);
            if (!mapping_path || !external_path(mapping_path, false) || !type_name)
                return reject("invalid_source", "Invalid external field mapping");
            ListSourceFieldType type;
            bool integer = false;
            if (!strcmp(type_name, "string")) type = ListSourceFieldType::String;
            else if (!strcmp(type_name, "number")) type = ListSourceFieldType::Number;
            else if (!strcmp(type_name, "integer")) {
                type = ListSourceFieldType::Number;
                integer = true;
            }
            else if (!strcmp(type_name, "boolean")) type = ListSourceFieldType::Boolean;
            else if (!strcmp(type_name, "scalar")) type = ListSourceFieldType::Scalar;
            else return reject("invalid_source", "External fields must be scalar");
            bool optional = false;
            if (mapping.containsKey("optional")) {
                if (!mapping["optional"].is<bool>())
                    return reject("invalid_type", "Field optional must be boolean");
                optional = mapping["optional"].as<bool>();
            }
            const char* field_name = copy_text(key.c_str(), key.size(),
                                               LIST_SOURCE_MAX_FIELD_BYTES, true);
            if (!field_name) return false;
            if (!strcmp(field_name, "id")) {
                if ((!integer && type != ListSourceFieldType::String) || optional)
                    return reject("invalid_source", "External item id must be a required string or integer");
                type = ListSourceFieldType::String;
                have_id = true;
            }
            result.external_fields[field_count++] = {
                field_name, "External JSON field", type, optional, nullptr, 0, mapping_path, integer
            };
        }
        if (!have_id) {
            Path fields_path(*this, ".fields");
            return reject("invalid_source", "External collection schema requires an id field");
        }
        result.external_field_count = field_count;
        if (result.external_window_from) {
            JsonObjectConst window = definition["window"].as<JsonObjectConst>();
            const char* order_name = "id";
            if (window.containsKey("order_by")) {
                Path path(*this, ".window.order_by");
                order_name = copy_string(window["order_by"], LIST_SOURCE_MAX_FIELD_BYTES, true);
                if (!order_name) return false;
            }
            for (uint8_t i = 0; i < field_count; ++i) {
                if (!strcmp(result.external_fields[i].name, order_name))
                    result.external_order_field = &result.external_fields[i];
            }
            if (!result.external_order_field || result.external_order_field->optional ||
                (!result.external_order_field->external_integer &&
                 result.external_order_field->type != ListSourceFieldType::String))
                return reject("invalid_source", "Window order_by must name a required string or integer field");
            if (!window.containsKey("order_by") && result.external_order_field->external_integer)
                return reject("invalid_source", "Integer rolling windows require order_by");
        }
        char token[192];
        const int length = snprintf(token, sizeof(token), "[ext:%s;%s]",
                                    result.external_name, result.external_path);
        if (length < 0 || static_cast<size_t>(length) >= sizeof(token))
            return reject("input_limit", "External collection identity is too long");
        const char* identity = copy_text(token, static_cast<size_t>(length), sizeof(token) - 1, true);
        if (!identity) return false;
        catalog_.nested_sources[index] = {
            identity, "External JSON", result.external_fields, result.external_field_count
        };
        result.source = &catalog_.nested_sources[index];
        result.external_collection = true;
        return true;
    }
#endif

    bool binding(const char* value, const ListSourceDescriptor* source, const char* item_scope,
                 bool syntax_only = true) {
        if (!binding_template_well_formed(value))
            return reject("invalid_binding", "Malformed binding");
        if (syntax_only) return true;
        BindingCheck check{source, item_scope, active_item_scopes_};
        if (!binding_template_visit_tokens_checked(value, check_binding_token, &check))
            return reject("invalid_binding", "Binding exceeds scan limits");
        if (check.code) return reject(check.code, check.message);
        ExpressionDepthCheck depth;
        if (!binding_template_visit_top_level_tokens(value, check_expression_depth, &depth) || depth.invalid)
            return reject("invalid_binding", "Expression nesting exceeds limits");
        if (item_binding_validate(value, source, nullptr, 0, item_scope, active_item_scopes_))
            return reject("invalid_binding", "Invalid item binding context");
        return true;
    }

    // Do not multiply binding-validation stack usage by authored node depth.
    [[gnu::noinline]] bool validate_bindings(size_t first_node) {
        struct Check {
            CatalogParser& parser;
            bool valid = true;
        } check{*this};
        for (size_t index = first_node; index < catalog_.node_count; ++index) {
            const TemplateNode& node = catalog_.nodes[index];
            snprintf(path_, sizeof(path_), "%s", node.path);
            visit_node_properties(node, path_, sizeof(path_),
                [](const char* value, const ListSourceDescriptor* source,
                   const ItemBindingScopeSpec* scopes, const char*, void* context) {
                    auto& check = *static_cast<Check*>(context);
                    if (!check.valid) return;
                    ItemScopeContext scope_context(check.parser, scopes);
                    check.valid = check.parser.binding(value, source, scopes ? scopes->name : nullptr, false);
                }, &check);
            if (!check.valid) return false;
        }
        return true;
    }

    bool color(JsonObjectConst style, const char* name, bool transparent,
               const ListSourceDescriptor* source, const char* item_scope, const char*& result) {
        if (!style.containsKey(name)) return true;
        Path dot(*this, ".");
        Path property(*this, name);
        result = copy_string(style[name], 191, true);
        if (!result || !binding(result, source, item_scope)) return false;
        if (binding_template_has_bindings(result)) return true;
        if (transparent && !strcmp(result, "transparent")) return true;
        if (strlen(result) == 7 && result[0] == '#') {
            for (unsigned i = 1; i < 7; ++i) {
                const char ch = result[i];
                if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') ||
                      (ch >= 'A' && ch <= 'F'))) return reject("invalid_property", "Invalid color");
            }
            return true;
        }
        return reject("invalid_property", "Invalid color");
    }

    bool style(JsonVariantConst value, TemplateNode& result, const ListSourceDescriptor* source,
               const char* item_scope, bool scroll_viewport) {
        if (!value.is<JsonObjectConst>()) return reject("invalid_type", "Style must be an object");
        JsonObjectConst object = value.as<JsonObjectConst>();
        if (!keys(object, "padding", "gap", "align", "justify", "background", "border_color",
                  "border_width", "radius", "text_color", "text_align", "font_size", "font",
                  result.type == TemplateNodeType::Button ? "pressed_background" : nullptr,
                  result.type == TemplateNodeType::Button ? "pressed_text_color" : nullptr,
                  scroll_viewport ? "scrollbar_color" : nullptr,
                  scroll_viewport ? "scrollbar_width" : nullptr,
                  scroll_viewport ? "scrollbar_opacity" : nullptr)) return false;
        const bool container = result.type == TemplateNodeType::Row || result.type == TemplateNodeType::Column;
        const char* disallowed = nullptr;
        if (!container && object.containsKey("gap")) disallowed = "gap";
        else if (!container && object.containsKey("align")) disallowed = "align";
        else if (!container && object.containsKey("justify")) disallowed = "justify";
        else if (result.type == TemplateNodeType::Box && object.containsKey("text_color")) disallowed = "text_color";
        else if (result.type == TemplateNodeType::Box && object.containsKey("font_size")) disallowed = "font_size";
        else if (result.type == TemplateNodeType::Box && object.containsKey("font")) disallowed = "font";
        else if (result.type != TemplateNodeType::Label && result.type != TemplateNodeType::Button &&
                 object.containsKey("text_align")) disallowed = "text_align";
        if (disallowed) {
            Path dot(*this, ".");
            Path property(*this, disallowed);
            return reject("invalid_property", "Style property is not supported on this node");
        }
        uint16_t padding = 0, gap = 0, border = 0, radius = 0, font = 0;
        uint16_t scrollbar_width = 3, scrollbar_opacity = 70;
        if (!number(object, "padding", 32, padding) || !number(object, "gap", 32, gap) ||
            !number(object, "border_width", 8, border) || !number(object, "radius", 64, radius) ||
            !number(object, "scrollbar_width", 16, scrollbar_width) ||
            !number(object, "scrollbar_opacity", 100, scrollbar_opacity)) return false;
        if (!scrollbar_width) {
            Path path(*this, ".scrollbar_width");
            return reject("invalid_property", "Scrollbar width must be positive");
        }
        if (object["font_size"].is<JsonObjectConst>()) {
            Path path(*this, ".font_size");
            JsonObjectConst relative = object["font_size"].as<JsonObjectConst>();
            if (!keys(relative, "relative_to", "scale", "min", "max")) return false;
            if (!relative["relative_to"].is<const char*>() ||
                !relative["scale"].is<double>() || !relative.containsKey("min") || !relative.containsKey("max"))
                return reject("invalid_type", "Relative font size requires relative_to, scale, min and max");
            JsonString reference_string = relative["relative_to"].as<JsonString>();
            const char* reference = reference_string.c_str();
            if (!reference || strlen(reference) != reference_string.size())
                return reject("invalid_property", "Invalid font reference");
            if (!strcmp(reference, "width")) result.style.font_reference = TemplateFontReference::Width;
            else if (!strcmp(reference, "height")) result.style.font_reference = TemplateFontReference::Height;
            else if (!strcmp(reference, "overlay")) result.style.font_reference = TemplateFontReference::Overlay;
            else return reject("invalid_property", "Invalid font reference");
            const double scale = relative["scale"].as<double>();
            if (!std::isfinite(scale) || scale <= 0 || scale > 4)
                return reject("invalid_property", "Font scale must be greater than zero and at most 4");
            if (!number(relative, "min", 4096, result.style.font_min) ||
                !number(relative, "max", 4096, result.style.font_max)) return false;
            if (!result.style.font_min || result.style.font_min > result.style.font_max)
                return reject("invalid_property", "Font bounds must be positive and ordered");
            result.style.font_scale = static_cast<float>(scale);
        } else {
            if (!number(object, "font_size", UINT16_MAX, font)) return false;
            if (object.containsKey("font_size") && !font) {
                Path path(*this, ".font_size");
                return reject("invalid_property", "Font size must be positive");
            }
        }
        if (object.containsKey("font")) {
            Path path(*this, ".font");
            result.style.font = copy_string(object["font"], FONT_NAME_MAX_LEN - 1, true);
            if (!result.style.font) return false;
            if (strcmp(result.style.font, "@builtin") && !font_store_validate_name(result.style.font))
                return reject("invalid_property", "Invalid font ID");
        }
        result.style.padding = static_cast<uint8_t>(padding);
        result.style.gap = static_cast<uint8_t>(gap);
        result.style.border_width = static_cast<uint8_t>(border);
        result.style.radius = static_cast<uint8_t>(radius);
        result.style.scrollbar_width = static_cast<uint8_t>(scrollbar_width);
        result.style.scrollbar_opacity = static_cast<uint8_t>(scrollbar_opacity);
        result.style.font_size = font;
        if (!color(object, "background", true, source, item_scope, result.style.background) ||
            !color(object, "border_color", false, source, item_scope, result.style.border_color) ||
            !color(object, "text_color", false, source, item_scope, result.style.text_color) ||
            !color(object, "scrollbar_color", false, source, item_scope, result.style.scrollbar_color) ||
            !color(object, "pressed_background", true, source, item_scope, result.style.pressed_background) ||
            !color(object, "pressed_text_color", false, source, item_scope, result.style.pressed_text_color)) return false;
        for (const char* name : {"align", "justify", "text_align"}) {
            if (!object.containsKey(name)) continue;
            Path dot(*this, ".");
            Path property(*this, name);
            const char* text = copy_string(object[name], 16, true);
            if (!text) return false;
            if (!strcmp(name, "align")) {
                if (!strcmp(text, "start")) result.style.align = TemplateAlign::Start;
                else if (!strcmp(text, "center")) result.style.align = TemplateAlign::Center;
                else if (!strcmp(text, "end")) result.style.align = TemplateAlign::End;
                else return reject("invalid_property", "Invalid alignment");
            } else if (!strcmp(name, "justify")) {
                if (!strcmp(text, "start")) result.style.justify = TemplateJustify::Start;
                else if (!strcmp(text, "center")) result.style.justify = TemplateJustify::Center;
                else if (!strcmp(text, "end")) result.style.justify = TemplateJustify::End;
                else if (!strcmp(text, "space-between")) result.style.justify = TemplateJustify::SpaceBetween;
                else return reject("invalid_property", "Invalid main-axis alignment");
            } else {
                if (!strcmp(text, "left")) result.style.text_align = TemplateTextAlign::Left;
                else if (!strcmp(text, "center")) result.style.text_align = TemplateTextAlign::Center;
                else if (!strcmp(text, "right")) result.style.text_align = TemplateTextAlign::Right;
                else return reject("invalid_property", "Invalid text alignment");
            }
        }
        return true;
    }

    bool node(JsonVariantConst input, uint16_t& index) {
        struct Frame {
            JsonVariantConst input;
            uint16_t* index = nullptr;
            const ListSourceDescriptor* source = nullptr;
            const char* item_scope = nullptr;
            const ItemBindingScopeSpec* item_scopes = nullptr;
            size_t path_length = 0;
            unsigned repeat_depth = 0;
            unsigned next_child = 0;
            TemplateNodeType parent_type = TemplateNodeType::Column;
            bool parent_definite = true;
            bool in_item = false;
            bool in_scroll = false;
            bool in_overlay = false;
            bool in_button = false;
            bool path_complete = true;
            bool entered = false;
        };
        // Include one extra frame so depth nine retains its normal validation error.
        struct Workspace {
            Frame frames[9];
        };
        struct Owner {
            Workspace* workspace;
            ~Owner() {
                workspace->~Workspace();
                heap_caps_free(workspace);
            }
        };
        void* memory = heap_caps_malloc(sizeof(Workspace), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!memory) return reject("out_of_memory", "Cannot allocate node traversal workspace");
        Owner owner{new (memory) Workspace{}};
        Path restore_path(*this, "");
        auto* frames = owner.workspace->frames;
        frames[0].input = input;
        frames[0].index = &index;
        frames[0].path_length = strlen(path_);
        frames[0].path_complete = path_complete_;
        unsigned count = 1;
        while (count) {
            Frame& frame = frames[count - 1];
            path_[frame.path_length] = '\0';
            path_complete_ = frame.path_complete;
            const bool root = count == 1;
            if (!frame.entered) {
                if (!node_properties(frame.input, *frame.index, count, root, frame.parent_definite,
                                     frame.parent_type == TemplateNodeType::Column, frame.in_item,
                                     frame.source, frame.item_scope, frame.item_scopes, frame.in_scroll,
                                     frame.parent_type, frame.in_overlay, frame.repeat_depth,
                                     frame.in_button)) return false;
                frame.entered = true;
            }
            TemplateNode& result = catalog_.nodes[*frame.index];
            const bool repeat = result.type == TemplateNodeType::Repeat;
            const bool leaf = result.type == TemplateNodeType::Label || result.type == TemplateNodeType::Box ||
                              (result.type == TemplateNodeType::Button && result.text);
            const auto children = frame.input["children"].as<JsonArrayConst>();
            if (leaf || frame.next_child >= (repeat ? 1u : children.size())) {
                --count;
                continue;
            }
            const unsigned child_index = frame.next_child++;
            result.child_count = static_cast<uint8_t>(frame.next_child);
            Frame& child = frames[count];
            child = Frame{};
            child.input = repeat ? frame.input["item"] : children[child_index];
            child.index = &result.children[child_index];
            child.source = repeat ? result.source : frame.source;
            child.item_scope = repeat ? result.item_scope : frame.item_scope;
            child.item_scopes = repeat ?
                &catalog_.item_scope_specs[catalog_.item_scope_count - 1] : frame.item_scopes;
            child.repeat_depth = frame.repeat_depth + (repeat ? 1 : 0);
            child.parent_type = repeat ? frame.parent_type : result.type;
            child.parent_definite = repeat ? frame.parent_definite :
                root || result.height.mode != TemplateSizeMode::Auto;
            child.in_item = frame.in_item || repeat;
            child.in_scroll = frame.in_scroll || result.scroll;
            child.in_overlay = frame.in_overlay || result.type == TemplateNodeType::Overlay;
            child.in_button = frame.in_button || result.type == TemplateNodeType::Button;
            char segment[24];
            if (repeat) strlcpy(segment, ".item", sizeof(segment));
            else snprintf(segment, sizeof(segment), ".children[%u]", child_index);
            const size_t added = strlen(segment);
            if (added < sizeof(path_) - frame.path_length)
                memcpy(path_ + frame.path_length, segment, added + 1);
            else path_complete_ = false;
            child.path_length = strlen(path_);
            child.path_complete = path_complete_;
            ++count;
        }
        return true;
    }

    // Keep validation's larger frame separate from traversal workspace management.
    [[gnu::noinline]] bool node_properties(
              JsonVariantConst input, uint16_t& index, unsigned depth, bool root,
              bool parent_definite, bool parent_column, bool in_item,
              const ListSourceDescriptor* source, const char* item_scope,
              const ItemBindingScopeSpec* item_scopes, bool in_scroll,
              TemplateNodeType parent_type, bool in_overlay, unsigned repeat_depth,
              bool in_button) {
        ItemScopeContext scope_context(*this, item_scopes);
        if (depth > 8 || template_nodes_ >= 64 || catalog_.node_count >= TEMPLATE_CATALOG_MAX_NODES)
            return reject("input_limit", "Node limit exceeded");
        if (!input.is<JsonObjectConst>()) return reject("invalid_type", "Node must be an object");
        JsonObjectConst object = input.as<JsonObjectConst>();
        if (!object["type"].is<const char*>()) {
            Path path(*this, ".type");
            return reject("invalid_type", "Node type is required");
        }
        JsonString type = object["type"].as<JsonString>();
        if (!type.c_str() || strlen(type.c_str()) != type.size())
            return reject("invalid_utf8", "Invalid node type");
        index = static_cast<uint16_t>(catalog_.node_count++);
        ++template_nodes_;
        TemplateNode& result = catalog_.nodes[index];
        result.item_scopes = item_scopes;
        result.binding_source = source;
        if (!strcmp(type.c_str(), "row")) result.type = TemplateNodeType::Row;
        else if (!strcmp(type.c_str(), "column")) result.type = TemplateNodeType::Column;
        else if (!strcmp(type.c_str(), "label")) result.type = TemplateNodeType::Label;
        else if (!strcmp(type.c_str(), "box")) result.type = TemplateNodeType::Box;
        else if (!strcmp(type.c_str(), "repeat")) result.type = TemplateNodeType::Repeat;
        else if (!strcmp(type.c_str(), "overlay")) result.type = TemplateNodeType::Overlay;
        else if (!strcmp(type.c_str(), "button")) result.type = TemplateNodeType::Button;
        else if (!strcmp(type.c_str(), "line")) result.type = TemplateNodeType::Line;
        else if (!strcmp(type.c_str(), "arc")) result.type = TemplateNodeType::Arc;
        else if (!strcmp(type.c_str(), "polygon")) result.type = TemplateNodeType::Polygon;
        else if (!strcmp(type.c_str(), "polyline")) result.type = TemplateNodeType::Polyline;
        else return reject("invalid_property", "Unknown node type");
        if (in_button && (result.type == TemplateNodeType::Button || object.containsKey("scroll")))
            return reject("invalid_layout", "Buttons cannot contain buttons or scroll viewports");
        result.path = copy_current_path();
        if (!result.path) return false;
        if (root && result.type != TemplateNodeType::Row && result.type != TemplateNodeType::Column)
            return reject("invalid_layout", "Root must be a row or column");
        if (result.type >= TemplateNodeType::Line) {
            if (parent_type != TemplateNodeType::Overlay)
                return reject("invalid_layout", "Drawing must be an overlay child");
            return drawing(object, result, source, item_scope);
        }
        if (result.type == TemplateNodeType::Repeat) {
            if (!keys(object, "type", "source", "item", "empty_text", "as")) return false;
            if (parent_type != TemplateNodeType::Row && parent_type != TemplateNodeType::Column &&
                parent_type != TemplateNodeType::Overlay)
                return reject("invalid_layout", "Invalid repeat placement");
            if (repeat_depth >= LIST_SOURCE_MAX_NESTING)
                return reject("input_limit", "Repeat nesting limit exceeded");
            if (!item_scopes && ++repeat_count_ > 4)
                return reject("input_limit", "Too many repeats");
            {
                Path path(*this, ".as");
                result.item_scope = copy_string(object["as"], 32, true);
                if (!result.item_scope) return false;
                for (const char* p = result.item_scope; *p; ++p) {
                    const char ch = *p;
                    if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                          (ch >= '0' && ch <= '9') || ch == '_'))
                        return reject("invalid_property", "Invalid repeat scope name");
                }
                for (const ItemBindingScopeSpec* scope = item_scopes; scope; scope = scope->previous)
                    if (!strcmp(scope->name, result.item_scope))
                        return reject("invalid_property", "Repeat scope names must be unique in a nested chain");
            }
            {
                Path path(*this, ".source");
                if (object["source"].is<JsonObjectConst>()) {
#if HAS_EXTERNAL_DATA
                    if (!parse_external_collection(object["source"].as<JsonObjectConst>(),
                                                   index, result)) return false;
#else
                    return reject("invalid_source", "External collection sources are unavailable");
#endif
                } else {
                    const char* token = copy_string(object["source"], 191, true);
                    if (!token) return false;
                    result.source = list_source_find(token);
                    if (!result.source) {
                        if (!binding(token, source, item_scope)) return false;
                        BindingTokenView parsed{};
                        if (!binding_template_single_token(token, &parsed) ||
                            parsed.scheme_len != 4 || strncmp(parsed.scheme, "item", 4))
                            return reject("invalid_source", "Unknown collection source");
                        const size_t params_length = parsed.params_len;
                        const char* dot = static_cast<const char*>(memchr(parsed.params, '.', params_length));
                        if (!dot || dot == parsed.params || dot[1] == '\0')
                            return reject("invalid_source", "Invalid nested collection source");
                        const size_t scope_length = static_cast<size_t>(dot - parsed.params);
                        char scope_name[33];
                        if (scope_length >= sizeof(scope_name))
                            return reject("invalid_source", "Invalid nested collection scope");
                        memcpy(scope_name, parsed.params, scope_length);
                        scope_name[scope_length] = '\0';
                        const ItemBindingScopeSpec* owner = item_scopes;
                        while (owner && strcmp(owner->name, scope_name)) owner = owner->previous;
                        if (!owner || owner != item_scopes)
                            return reject("invalid_source", "Nested collection must belong to the current item");
                        const size_t field_length = params_length - scope_length - 1;
                        if (field_length > LIST_SOURCE_MAX_FIELD_BYTES)
                            return reject("invalid_source", "Invalid nested collection field");
                        char field_name[LIST_SOURCE_MAX_FIELD_BYTES + 1];
                        memcpy(field_name, dot + 1, field_length);
                        field_name[field_length] = '\0';
                        const ListSourceField* field = list_source_field(owner->source, field_name);
                        if (!field || field->type != ListSourceFieldType::Collection)
                            return reject("invalid_source", "Nested source must name a collection field");
                        result.nested_field = copy_text(field_name, field_length,
                                                        LIST_SOURCE_MAX_FIELD_BYTES, true);
                        result.nested_parent_scope = owner->name;
                        result.nested_field_optional = field->optional;
                        if (!result.nested_field) return false;
                        catalog_.nested_sources[index] = {token, field->description,
                                                           field->item_fields, field->item_field_count};
                        result.source = &catalog_.nested_sources[index];
                    }
                }
            }
            if (catalog_.item_scope_count >= TEMPLATE_CATALOG_MAX_NODES)
                return reject("input_limit", "Item scope limit exceeded");
            ItemBindingScopeSpec* child_scopes =
                &catalog_.item_scope_specs[catalog_.item_scope_count++];
            *child_scopes = {result.item_scope, result.source, item_scopes};
            result.empty_text = "No items";
            if (object.containsKey("empty_text")) {
                Path path(*this, ".empty_text");
                result.empty_text = copy_string(object["empty_text"], 191, false);
                if (!result.empty_text) return false;
                if (!binding_template_well_formed(result.empty_text) ||
                    binding_template_has_bindings(result.empty_text))
                    return reject("invalid_binding", "Empty text must be static");
            }
            return true;
        }
        const bool overlay_child = parent_type == TemplateNodeType::Overlay && !root;
        if (result.type == TemplateNodeType::Overlay && in_overlay)
            return reject("invalid_layout", "Nested overlays are not supported");
        if (!keys(object, "type", "width", "height", "min_width", "min_height", "max_width", "aspect_ratio", "style",
                  result.type == TemplateNodeType::Row || result.type == TemplateNodeType::Column ||
                  result.type == TemplateNodeType::Overlay ||
                  result.type == TemplateNodeType::Button ? "children" :
                  result.type == TemplateNodeType::Label ? "text" : nullptr,
                  result.type == TemplateNodeType::Row ? "wrap" :
                  result.type == TemplateNodeType::Column ? "scroll" : nullptr,
                  overlay_child ? "x" : nullptr, overlay_child ? "y" : nullptr,
                  !root && (parent_type == TemplateNodeType::Row ||
                            parent_type == TemplateNodeType::Column) ? "weight" : nullptr,
                  "visible_if", "visibility",
                  result.type == TemplateNodeType::Label || result.type == TemplateNodeType::Button ? "overflow" : nullptr,
                  result.type == TemplateNodeType::Button ? "tap" : nullptr,
                  result.type == TemplateNodeType::Button ? "long_tap" : nullptr,
                  result.type == TemplateNodeType::Button ? "value" : nullptr,
                  result.type == TemplateNodeType::Button ? "text" : nullptr)) return false;
        if (result.type == TemplateNodeType::Button &&
            object.containsKey("text") == object.containsKey("children"))
            return reject("invalid_property", "Button requires either text or children");
        if (root) result.height.mode = TemplateSizeMode::Fill;
        if (!dimension(object, "width", root, true, overlay_child, source, item_scope, result.width) ||
            !dimension(object, "height", root, false, overlay_child, source, item_scope, result.height) ||
            !number(object, "min_width", 4096, result.min_width) ||
            !number(object, "min_height", 4096, result.min_height) ||
            !number(object, "max_width", 4096, result.max_width)) return false;
        if (object.containsKey("max_width") &&
            (root || overlay_child || result.width.mode != TemplateSizeMode::Fill ||
             !result.max_width || result.max_width < result.min_width))
            return reject("invalid_layout", "Maximum width requires a fill width and must be at least its minimum");
        if (object.containsKey("aspect_ratio")) {
            Path path(*this, ".aspect_ratio");
            if (!object["aspect_ratio"].is<double>())
                return reject("invalid_type", "Aspect ratio must be numeric");
            const double ratio = object["aspect_ratio"].as<double>();
            if (!std::isfinite(ratio) || ratio < 0.01 || ratio > 100)
                return reject("invalid_property", "Aspect ratio must be between 0.01 and 100");
            if (root || overlay_child || parent_type != TemplateNodeType::Column ||
                result.width.mode != TemplateSizeMode::Fill ||
                result.height.mode != TemplateSizeMode::Fill)
                return reject("invalid_layout", "Aspect ratio requires a fill-sized column child");
            result.aspect_ratio = static_cast<float>(ratio);
        }
        if (overlay_child && (!position(object, "x", source, item_scope, result.x) ||
                              !position(object, "y", source, item_scope, result.y))) return false;
        if (object.containsKey("visible_if")) {
            Path path(*this, ".visible_if");
            result.visible_if = copy_string(object["visible_if"], 191, true);
            if (!result.visible_if || !binding(result.visible_if, source, item_scope)) return false;
        }
        if (object.containsKey("visibility")) {
            Path path(*this, ".visibility");
            const char* visibility = copy_string(object["visibility"], 16, true);
            if (!visibility) return false;
            if (!result.visible_if)
                return reject("invalid_property", "Visibility requires visible_if");
            if (!strcmp(visibility, "hidden")) result.visibility = TemplateVisibility::Hidden;
            else if (!strcmp(visibility, "collapsed")) result.visibility = TemplateVisibility::Collapsed;
            else return reject("invalid_property", "Invalid visibility mode");
        }
        if (object.containsKey("overflow")) {
            Path path(*this, ".overflow");
            const char* overflow = copy_string(object["overflow"], 16, true);
            if (!overflow) return false;
            if (!strcmp(overflow, "wrap")) result.style.text_overflow = TemplateTextOverflow::Wrap;
            else if (!strcmp(overflow, "clip")) result.style.text_overflow = TemplateTextOverflow::Clip;
            else if (!strcmp(overflow, "ellipsis")) result.style.text_overflow = TemplateTextOverflow::Ellipsis;
            else return reject("invalid_property", "Invalid label overflow policy");
        }
        if (object.containsKey("weight")) {
            uint16_t weight = 0;
            if (!number(object, "weight", 255, weight) || !weight ||
                (parent_type == TemplateNodeType::Row && result.width.mode != TemplateSizeMode::Fill) ||
                (parent_type == TemplateNodeType::Column && result.height.mode != TemplateSizeMode::Fill))
                return reject("invalid_layout", "Weight requires a fill sibling");
            result.weight = static_cast<uint8_t>(weight);
        }
        if ((result.width.mode == TemplateSizeMode::Fixed && !result.width.geometry && result.width.value < result.min_width) ||
            (result.height.mode == TemplateSizeMode::Fixed && !result.height.geometry && result.height.value < result.min_height))
            return reject("invalid_layout", "Fixed size is smaller than its minimum");
        if (result.type == TemplateNodeType::Box && result.height.mode != TemplateSizeMode::Fixed)
            return reject("invalid_layout", "Box requires a fixed height");
        if (!root && !overlay_child && result.height.mode == TemplateSizeMode::Fill &&
            (!parent_column || !parent_definite || in_item || in_scroll))
            return reject("invalid_layout", "Fill height requires a definite column");
        const bool definite = root || result.height.mode != TemplateSizeMode::Auto;
        if (result.type == TemplateNodeType::Overlay && !definite)
            return reject("invalid_layout", "Overlay requires a definite height");
        if (object.containsKey("style")) {
            Path path(*this, ".style");
            if (!style(object["style"], result, source, item_scope,
                       result.type == TemplateNodeType::Column && object.containsKey("scroll"))) return false;
        }
        if (result.style.font_reference == TemplateFontReference::Overlay &&
            (!overlay_child || result.type != TemplateNodeType::Label))
            return reject("invalid_layout", "Overlay-relative font requires a direct overlay label");
        if (result.type == TemplateNodeType::Button) {
            if (object.containsKey("children") &&
                (object.containsKey("overflow") ||
                 object["style"].as<JsonObjectConst>().containsKey("text_align")))
                return reject("invalid_property", "Set text alignment and overflow on child labels");
            for (const char* name : {"tap", "long_tap"}) {
                if (!object.containsKey(name)) continue;
                Path dot(*this, ".");
                Path path(*this, name);
                const char* route = copy_string(object[name], 4, true);
                if (!route) return false;
                TemplateActionGroup group;
                if (!strcmp(route, "tap")) group = TemplateActionGroup::Tap;
                else if (!strcmp(route, "hold")) group = TemplateActionGroup::Hold;
                else if (!strcmp(route, "none")) group = TemplateActionGroup::None;
                else return reject("invalid_property", "Action group must be tap, hold or none");
                (name[0] == 't' ? result.tap : result.long_tap) = group;
            }
            if (object.containsKey("value")) {
                Path path(*this, ".value");
                result.value = copy_string(object["value"], 191, false);
                if (!result.value || !binding(result.value, source, item_scope)) return false;
            }
        }
        if (result.type == TemplateNodeType::Label ||
            (result.type == TemplateNodeType::Button && object.containsKey("text"))) {
            Path path(*this, ".text");
            result.text = copy_string(object["text"], 191, false);
            return result.text && binding(result.text, source, item_scope);
        }
        if (object.containsKey("wrap")) {
            Path path(*this, ".wrap");
            if (!object["wrap"].is<bool>()) return reject("invalid_type", "Wrap must be boolean");
            result.wrap = object["wrap"].as<bool>();
        }
        if (object.containsKey("scroll")) {
            Path path(*this, ".scroll");
            const char* scroll = copy_string(object["scroll"], 16, true);
            if (!scroll) return false;
            if (strcmp(scroll, "vertical") || !definite || in_item || in_overlay || ++scroll_count_ > 1)
                return reject("invalid_layout", "Invalid scroll viewport");
            result.scroll = true;
        }
        if (result.type == TemplateNodeType::Box) return true;
        Path path(*this, ".children");
        if (!object["children"].is<JsonArrayConst>())
            return reject("invalid_type", "Children must be an array");
        JsonArrayConst children = object["children"].as<JsonArrayConst>();
        if (!children.size() || children.size() > TEMPLATE_CATALOG_MAX_CHILDREN)
            return reject("input_limit", "Invalid child count");
        if (result.type == TemplateNodeType::Button) {
            const char* child_type = children[0]["type"];
            if (children.size() != 1 || !child_type ||
                (strcmp(child_type, "row") && strcmp(child_type, "column")))
                return reject("invalid_layout", "Button requires one row or column child");
        }
        return true;
    }

    TemplateCatalog& catalog_;
    TemplateCatalogError* error_;
    const char* current_id_ = nullptr;
    char path_[192] = {};
    bool path_complete_ = true;
    unsigned template_nodes_ = 0;
    unsigned repeat_count_ = 0;
    unsigned scroll_count_ = 0;
    const ItemBindingScopeSpec* active_item_scopes_ = nullptr;
};

}

TemplateCatalog* template_catalog_prepare(const char* data, size_t length, TemplateCatalogError* error) {
    if (!template_catalog_validate_json(data, length, error)) return nullptr;
    void* memory = heap_caps_malloc(sizeof(TemplateCatalog), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!memory) {
        fail(error, "out_of_memory", "Cannot allocate catalog");
        return nullptr;
    }
    auto* catalog = new (memory) TemplateCatalog;
    catalog->text = static_cast<char*>(heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    catalog->pool_capacity = length + 1 + TEMPLATE_CATALOG_MAX_NODES * 192;
    catalog->pool = static_cast<char*>(heap_caps_malloc(catalog->pool_capacity,
                                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!catalog->text || !catalog->pool) {
        fail(error, "out_of_memory", "Cannot allocate catalog strings");
        template_catalog_destroy(catalog);
        return nullptr;
    }
    memcpy(catalog->text, data, length);
    catalog->text[length] = '\0';
    catalog->text_length = length;
    CatalogJsonAllocator allocator;
    JsonDocument document(&allocator);
    const DeserializationError result = deserializeJson(document, data, length,
        DeserializationOption::NestingLimit(TEMPLATE_CATALOG_JSON_NESTING));
    if (result) {
        fail(error, result == DeserializationError::NoMemory ? "out_of_memory" : "invalid_json",
             result == DeserializationError::NoMemory ? "Cannot allocate parser workspace" : "Invalid JSON");
        template_catalog_destroy(catalog);
        return nullptr;
    }
    CatalogParser parser(*catalog, error);
    if (!parser.parse(document.as<JsonVariantConst>())) {
        template_catalog_destroy(catalog);
        return nullptr;
    }
    return catalog;
}

void template_catalog_destroy(TemplateCatalog* catalog) {
    if (!catalog) return;
    for (size_t index = 0; index < catalog->node_count; ++index) {
        heap_caps_free(catalog->nodes[index].external_fields);
        if (catalog->nodes[index].drawing) {
            catalog->nodes[index].drawing->~TemplateDrawing();
            heap_caps_free(catalog->nodes[index].drawing);
        }
    }
    heap_caps_free(catalog->text);
    heap_caps_free(catalog->pool);
    catalog->~TemplateCatalog();
    heap_caps_free(catalog);
}

size_t template_catalog_count(const TemplateCatalog* catalog) { return catalog ? catalog->count : 0; }
const TemplateDefinition* template_catalog_at(const TemplateCatalog* catalog, size_t index) {
    return catalog && index < catalog->count ? &catalog->definitions[index] : nullptr;
}
const TemplateDefinition* template_catalog_find(const TemplateCatalog* catalog, const char* id) {
    if (!catalog || !id) return nullptr;
    for (size_t i = 0; i < catalog->count; ++i)
        if (!strcmp(catalog->definitions[i].id, id)) return &catalog->definitions[i];
    return nullptr;
}
const TemplateNode* template_catalog_node(const TemplateCatalog* catalog, uint16_t index) {
    return catalog && index < catalog->node_count ? &catalog->nodes[index] : nullptr;
}
uint16_t template_catalog_select_view(const TemplateDefinition* definition,
                                      int32_t width, int32_t height) {
    if (!definition) return 0;
    for (uint8_t i = 0; i < definition->variant_count; ++i) {
        const auto& variant = definition->variants[i];
        if (width >= variant.min_width && height >= variant.min_height) return variant.root;
    }
    return definition->root;
}
const char* template_catalog_text(const TemplateCatalog* catalog, size_t* length) {
    if (length) *length = catalog ? catalog->text_length : 0;
    return catalog ? catalog->text : nullptr;
}

namespace {
void visit_node_properties(const TemplateNode& node, char* path, size_t capacity,
                           TemplateCatalogBindingVisitor visitor, void* context) {
    const size_t base = strlen(path);
    auto visit = [&](const char* suffix, const char* value) {
        if (!value) return;
        const int written = snprintf(path + base, capacity - base, "%s", suffix);
        if (written >= 0 && static_cast<size_t>(written) < capacity - base)
            visitor(value, node.binding_source, node.item_scopes, path, context);
        path[base] = '\0';
    };
    if (node.type == TemplateNodeType::Label || node.type == TemplateNodeType::Button) visit(".text", node.text);
    visit(".value", node.value);
    visit(".visible_if", node.visible_if);
    visit(".x", node.x.geometry);
    visit(".y", node.y.geometry);
    visit(".width", node.width.geometry);
    visit(".height", node.height.geometry);
    visit(".style.background", node.style.background);
    visit(".style.border_color", node.style.border_color);
    visit(".style.text_color", node.style.text_color);
    visit(".style.scrollbar_color", node.style.scrollbar_color);
    visit(".style.pressed_background", node.style.pressed_background);
    visit(".style.pressed_text_color", node.style.pressed_text_color);
    if (node.drawing) {
        const auto& draw = *node.drawing;
        visit(".color", draw.color);
        for (unsigned i = 0; i < draw.point_count; ++i)
            for (unsigned j = 0; j < 2; ++j) {
                char suffix[32];
                snprintf(suffix, sizeof(suffix), ".points[%u][%u]", i, j);
                visit(suffix, draw.points[i][j].binding);
            }
        for (unsigned i = 0; i < 2; ++i) {
            char suffix[20];
            snprintf(suffix, sizeof(suffix), ".pivot[%u]", i);
            visit(suffix, draw.pivot[i].binding);
            snprintf(suffix, sizeof(suffix), ".center[%u]", i);
            visit(suffix, draw.center[i].binding);
        }
        visit(".radius", draw.radius.binding);
        visit(".start", draw.start.binding);
        visit(".sweep", draw.sweep.binding);
        visit(".angle", draw.angle.binding);
        visit(".step", draw.step.binding);
        visit(".stroke", draw.stroke.binding);
    }
}

void visit_node(const TemplateCatalog* catalog, const TemplateNode& node,
                char* path, size_t capacity,
                TemplateCatalogBindingVisitor visitor, void* context) {
    visit_node_properties(node, path, capacity, visitor, context);
    const size_t base = strlen(path);
    for (uint8_t i = 0; i < node.child_count; ++i) {
        const int written = node.type == TemplateNodeType::Repeat
            ? snprintf(path + base, capacity - base, ".item")
            : snprintf(path + base, capacity - base, ".children[%u]", static_cast<unsigned>(i));
        if (written >= 0 && static_cast<size_t>(written) < capacity - base) {
            const TemplateNode* child = template_catalog_node(catalog, node.children[i]);
            if (child) visit_node(catalog, *child, path, capacity, visitor, context);
        }
        path[base] = '\0';
    }
}

struct ConsumerCheck {
    const PadBinding* bindings;
    uint8_t binding_count;
    const ListSourceDescriptor* source = nullptr;
    const ItemBindingScopeSpec* item_scopes = nullptr;
    const char* aliases[PAD_BINDING_MAX_CHAIN_DEPTH] = {};
    unsigned depth = 0;
    unsigned expression_depth = 0;
    unsigned remaining = PAD_BINDING_MAX_EVALUATIONS;
    const char* code = nullptr;
    const char* message = nullptr;
};

void check_consumer_token(const char* scheme, size_t scheme_len, const char* params, void* opaque);

void ignore_token(const char*, size_t, const char*, void*) {}

void check_consumer_template(const char* text, ConsumerCheck& check) {
    if (check.code) return;
    if (!binding_template_well_formed(text) ||
        !binding_template_visit_top_level_tokens(text, check_consumer_token, &check)) {
        check.code = "invalid_binding";
        check.message = "Malformed or overlong binding";
    }
}

void check_consumer_token(const char* scheme, size_t scheme_len, const char* params, void* opaque) {
    auto& check = *static_cast<ConsumerCheck*>(opaque);
    if (check.code) return;
    if (!binding_template_scheme_known(scheme, scheme_len) ||
        binding_template_validate_params(scheme, scheme_len, params)) {
        check.code = "invalid_binding";
        check.message = "Unknown or invalid binding";
        return;
    }
    if (scheme_len == 4 && !strncmp(scheme, "item", 4)) {
        const size_t length = strcspn(params, ";");
        const char* dot = static_cast<const char*>(memchr(params, '.', length));
        if (!check.item_scopes) {
            check.code = "invalid_binding";
            check.message = "Item binding is unavailable outside a repeat";
        } else if (!dot) {
            check.code = "invalid_binding";
            check.message = "Item binding must use its named repeat scope";
        } else {
            const size_t scope_length = static_cast<size_t>(dot - params);
            const size_t field_length = length - scope_length - 1;
            char scope_name[33];
            char field[LIST_SOURCE_MAX_FIELD_BYTES + 1];
            if (scope_length >= sizeof(scope_name) || field_length > LIST_SOURCE_MAX_FIELD_BYTES) {
                check.code = "invalid_item_field";
                check.message = "Unknown item field";
                return;
            }
            memcpy(scope_name, params, scope_length);
            scope_name[scope_length] = '\0';
            memcpy(field, dot + 1, field_length);
            field[field_length] = '\0';
            const ItemBindingScopeSpec* scope = check.item_scopes;
            while (scope && strcmp(scope->name, scope_name)) scope = scope->previous;
            if (scope && list_source_field(scope->source, field)) return;
            check.code = scope ? "invalid_item_field" : "invalid_binding";
            check.message = scope ? "Unknown item field" : "Item binding must use its named repeat scope";
        }
        return;
    }
    if (scheme_len == 3 && !strncmp(scheme, "pad", 3)) {
        const size_t name_len = strcspn(params, ";");
        const char* alias = pad_binding_find_template(check.bindings, check.binding_count,
                                                      params, name_len);
        if (!alias) {
            check.code = "invalid_binding";
            check.message = "Missing pad binding";
            return;
        }
        bool cycle = false;
        for (unsigned i = 0; i < check.depth; ++i) if (check.aliases[i] == alias) cycle = true;
        if (cycle || check.depth >= PAD_BINDING_MAX_CHAIN_DEPTH || !check.remaining) {
            check.code = "invalid_binding";
            check.message = "Pad binding cycle or limit";
            return;
        }
        if (!binding_template_visit_tokens_checked(alias, ignore_token, nullptr)) {
            check.code = "invalid_binding";
            check.message = "Pad binding exceeds token scan limits";
            return;
        }
        --check.remaining;
        check.aliases[check.depth++] = alias;
        check_consumer_template(alias, check);
        --check.depth;
        return;
    }
    const bool expression = scheme_len == 4 && !strncmp(scheme, "expr", 4);
    if (expression && ++check.expression_depth > EXPR_BINDING_MAX_DEPTH) {
        check.code = "invalid_binding";
        check.message = "Expression nesting exceeds limits";
    } else {
        check_consumer_template(params, check);
    }
    if (expression) --check.expression_depth;
}

struct ConsumerVisit {
    const TemplateDefinition* definition;
    const PadBinding* bindings;
    uint8_t binding_count;
    TemplateCatalogError* error;
    bool valid = true;
};

void validate_consumer_property(const char* value, const ListSourceDescriptor* source,
                                const ItemBindingScopeSpec* item_scopes,
                                const char* path, void* opaque) {
    auto& visit = *static_cast<ConsumerVisit*>(opaque);
    if (!visit.valid) return;
    ConsumerCheck check{visit.bindings, visit.binding_count};
    check.source = source;
    check.item_scopes = item_scopes;
    check_consumer_template(value, check);
    if (!check.code && item_binding_validate(value, source, visit.bindings,
                                             visit.binding_count, nullptr, item_scopes)) {
        check.code = "invalid_binding";
        check.message = "Invalid item binding context";
    }
    if (!check.code) return;
    visit.valid = false;
    if (visit.error) {
        snprintf(visit.error->code, sizeof(visit.error->code), "%s", check.code);
        snprintf(visit.error->message, sizeof(visit.error->message), "%s", check.message);
        snprintf(visit.error->template_id, sizeof(visit.error->template_id), "%s", visit.definition->id);
        snprintf(visit.error->path, sizeof(visit.error->path), "%s", path);
    }
}
}

bool template_catalog_visit_bindings(const TemplateCatalog* catalog, const TemplateDefinition* definition,
                                     TemplateCatalogBindingVisitor visitor, void* context) {
    if (!catalog || !definition || !visitor) return false;
    size_t index = 0;
    while (index < catalog->count && &catalog->definitions[index] != definition) ++index;
    if (index == catalog->count) return false;
    char path[192];
    snprintf(path, sizeof(path), "$.templates[%u].view", static_cast<unsigned>(index));
    const TemplateNode* root = template_catalog_node(catalog, definition->root);
    if (!root) return false;
    visit_node(catalog, *root, path, sizeof(path), visitor, context);
    for (uint8_t i = 0; i < definition->variant_count; ++i) {
        snprintf(path, sizeof(path), "$.templates[%u].variants[%u].view",
                 static_cast<unsigned>(index), static_cast<unsigned>(i));
        root = template_catalog_node(catalog, definition->variants[i].root);
        if (!root) return false;
        visit_node(catalog, *root, path, sizeof(path), visitor, context);
    }
    return true;
}

bool template_catalog_validate_consumer(const TemplateCatalog* catalog, const TemplateDefinition* definition,
                                       const PadComposedContext& context, TemplateCatalogError* error) {
    return template_catalog_validate_consumer_bindings(catalog, definition, context.bindings,
                                                       context.binding_count, error);
}

bool template_catalog_validate_consumer_bindings(const TemplateCatalog* catalog,
                                                const TemplateDefinition* definition,
                                                const PadBinding* bindings, uint8_t binding_count,
                                                TemplateCatalogError* error) {
    if (error) *error = {};
    if (!bindings && binding_count) return fail(error, "invalid_binding", "Invalid pad binding context");
    ConsumerVisit visit{definition, bindings, binding_count, error};
    if (!template_catalog_visit_bindings(catalog, definition, validate_consumer_property, &visit))
        return fail(error, "invalid_binding", "Invalid template definition");
    return visit.valid;
}

#endif

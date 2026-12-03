#include "template_catalog.h"

#if HAS_DISPLAY && HAS_PSRAM && HAS_FILESYSTEM

#include "binding_template.h"
#include "expr_binding.h"
#include "item_binding.h"
#include "list_source.h"
#include "pad_binding.h"
#include "pad_composition.h"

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
    size_t count = 0;
    size_t node_count = 0;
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
        return fail(error, "input_limit", "Catalog exceeds 32768 bytes");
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
        if (!check.source) {
            check.code = "invalid_binding";
            check.message = "Item binding is unavailable outside a repeat";
        } else if (!list_source_field(check.source, params)) {
            check.code = "invalid_item_field";
            check.message = "Unknown item field";
        }
    }
}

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
        if (!object["schema"].is<unsigned>() || object["schema"].as<unsigned>() != 1) {
            Path path(*this, ".schema");
            return reject("invalid_schema", "Unsupported catalog schema");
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
              const char* l = nullptr, const char* m = nullptr, const char* n = nullptr) {
        const char* allowed[] = {a, b, c, d, e, f, g, h, i, j, k, l, m, n};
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

    const char* copy_string(JsonVariantConst value, size_t maximum, bool nonempty) {
        if (!value.is<const char*>()) {
            reject("invalid_type", "Expected a string");
            return nullptr;
        }
        JsonString string = value.as<JsonString>();
        if (!string.c_str() || !valid_utf8(string.c_str(), string.size()) ||
            strlen(string.c_str()) != string.size()) {
            reject("invalid_utf8", "Invalid UTF-8 or NUL in string");
            return nullptr;
        }
        if ((nonempty && !string.size()) || string.size() > maximum) {
            reject("input_limit", "String length is outside the allowed range");
            return nullptr;
        }
        if (string.size() + 1 > catalog_.pool_capacity - catalog_.pool_used) {
            reject("out_of_memory", "Catalog string storage is exhausted");
            return nullptr;
        }
        char* result = catalog_.pool + catalog_.pool_used;
        memcpy(result, string.c_str(), string.size());
        result[string.size()] = '\0';
        catalog_.pool_used += string.size() + 1;
        return result;
    }

    bool definition(JsonVariantConst input) {
        current_id_ = nullptr;
        if (!input.is<JsonObjectConst>()) return reject("invalid_type", "Template must be an object");
        JsonObjectConst object = input.as<JsonObjectConst>();
        if (!keys(object, "id", "name", "view")) return false;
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
        template_nodes_ = 0;
        repeat_count_ = 0;
        scroll_count_ = 0;
        {
            Path path(*this, ".view");
            if (!node(object["view"], def.root, 1, true, true, false, false, nullptr, false,
                      TemplateNodeType::Column, false)) return false;
        }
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
                         bool position, const char*& output) {
        output = copy_string(value, 191, true);
        if (!output || !binding(output, source)) return false;
        float parsed = 0;
        bool percent = false;
        if (!binding_template_has_bindings(output) &&
            !template_geometry_decode(output, position, &parsed, &percent))
            return reject("invalid_property", "Invalid overlay geometry");
        return true;
    }

    bool position(JsonObjectConst object, const char* name, const ListSourceDescriptor* source,
                  TemplatePosition& output) {
        if (!object.containsKey(name)) return true;
        Path dot(*this, ".");
        Path property(*this, name);
        JsonVariantConst value = object[name];
        if (value.is<int>() && value.as<int>() >= -4096 && value.as<int>() <= 4096) {
            output.value = static_cast<int16_t>(value.as<int>());
            return true;
        }
        return geometry_string(value, source, true, output.geometry);
    }

    bool dimension(JsonObjectConst object, const char* name, bool root, bool width,
                   bool overlay_child, const ListSourceDescriptor* source, TemplateSize& output) {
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
                if (!geometry_string(value, source, false, output.geometry)) return false;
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

    bool binding(const char* value, const ListSourceDescriptor* source) {
        if (!binding_template_well_formed(value))
            return reject("invalid_binding", "Malformed binding");
        BindingCheck check{source};
        if (!binding_template_visit_tokens_checked(value, check_binding_token, &check))
            return reject("invalid_binding", "Binding exceeds scan limits");
        if (check.code) return reject(check.code, check.message);
        ExpressionDepthCheck depth;
        if (!binding_template_visit_top_level_tokens(value, check_expression_depth, &depth) || depth.invalid)
            return reject("invalid_binding", "Expression nesting exceeds limits");
        if (item_binding_validate(value, source, nullptr, 0))
            return reject("invalid_binding", "Invalid item binding context");
        return true;
    }

    bool color(JsonObjectConst style, const char* name, bool transparent,
               const ListSourceDescriptor* source, const char*& result) {
        if (!style.containsKey(name)) return true;
        Path dot(*this, ".");
        Path property(*this, name);
        result = copy_string(style[name], 191, true);
        if (!result || !binding(result, source)) return false;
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

    bool style(JsonVariantConst value, TemplateNode& result, const ListSourceDescriptor* source) {
        if (!value.is<JsonObjectConst>()) return reject("invalid_type", "Style must be an object");
        JsonObjectConst object = value.as<JsonObjectConst>();
        if (!keys(object, "padding", "gap", "align", "background", "border_color",
                  "border_width", "radius", "text_color", "text_align", "font_size")) return false;
        const bool container = result.type == TemplateNodeType::Row || result.type == TemplateNodeType::Column;
        const char* disallowed = nullptr;
        if (!container && object.containsKey("gap")) disallowed = "gap";
        else if (!container && object.containsKey("align")) disallowed = "align";
        else if (result.type == TemplateNodeType::Box && object.containsKey("text_color")) disallowed = "text_color";
        else if (result.type == TemplateNodeType::Box && object.containsKey("font_size")) disallowed = "font_size";
        else if (result.type != TemplateNodeType::Label && object.containsKey("text_align")) disallowed = "text_align";
        if (disallowed) {
            Path dot(*this, ".");
            Path property(*this, disallowed);
            return reject("invalid_property", "Style property is not supported on this node");
        }
        uint16_t padding = 0, gap = 0, border = 0, radius = 0, font = 0;
        if (!number(object, "padding", 32, padding) || !number(object, "gap", 32, gap) ||
            !number(object, "border_width", 8, border) || !number(object, "radius", 64, radius) ||
            !number(object, "font_size", 36, font)) return false;
        if (object.containsKey("font_size") && font != 12 && font != 14 && font != 18 &&
            font != 24 && font != 32 && font != 36) {
            Path path(*this, ".font_size");
            return reject("invalid_property", "Unsupported font size");
        }
        result.style.padding = static_cast<uint8_t>(padding);
        result.style.gap = static_cast<uint8_t>(gap);
        result.style.border_width = static_cast<uint8_t>(border);
        result.style.radius = static_cast<uint8_t>(radius);
        result.style.font_size = static_cast<uint8_t>(font);
        if (!color(object, "background", true, source, result.style.background) ||
            !color(object, "border_color", false, source, result.style.border_color) ||
            !color(object, "text_color", false, source, result.style.text_color)) return false;
        for (const char* name : {"align", "text_align"}) {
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
            } else {
                if (!strcmp(text, "left")) result.style.text_align = TemplateTextAlign::Left;
                else if (!strcmp(text, "center")) result.style.text_align = TemplateTextAlign::Center;
                else if (!strcmp(text, "right")) result.style.text_align = TemplateTextAlign::Right;
                else return reject("invalid_property", "Invalid text alignment");
            }
        }
        return true;
    }

    bool node(JsonVariantConst input, uint16_t& index, unsigned depth, bool root,
              bool parent_definite, bool parent_column, bool in_item,
              const ListSourceDescriptor* source, bool in_scroll,
              TemplateNodeType parent_type, bool in_overlay) {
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
        if (!strcmp(type.c_str(), "row")) result.type = TemplateNodeType::Row;
        else if (!strcmp(type.c_str(), "column")) result.type = TemplateNodeType::Column;
        else if (!strcmp(type.c_str(), "label")) result.type = TemplateNodeType::Label;
        else if (!strcmp(type.c_str(), "box")) result.type = TemplateNodeType::Box;
        else if (!strcmp(type.c_str(), "repeat")) result.type = TemplateNodeType::Repeat;
        else if (!strcmp(type.c_str(), "overlay")) result.type = TemplateNodeType::Overlay;
        else return reject("invalid_property", "Unknown node type");
        if (root && result.type != TemplateNodeType::Row && result.type != TemplateNodeType::Column)
            return reject("invalid_layout", "Root must be a row or column");
        if (result.type == TemplateNodeType::Repeat) {
            if (!keys(object, "type", "source", "item", "empty_text")) return false;
            if (!parent_column || in_item || in_overlay)
                return reject("invalid_layout", "Invalid repeat placement");
            if (++repeat_count_ > 4) return reject("input_limit", "Too many repeats");
            {
                Path path(*this, ".source");
                const char* token = copy_string(object["source"], 191, true);
                if (!token) return false;
                result.source = list_source_find(token);
                if (!result.source) return reject("invalid_source", "Unknown collection source");
            }
            result.empty_text = "No items";
            if (object.containsKey("empty_text")) {
                Path path(*this, ".empty_text");
                result.empty_text = copy_string(object["empty_text"], 191, false);
                if (!result.empty_text) return false;
                if (!binding_template_well_formed(result.empty_text) ||
                    binding_template_has_bindings(result.empty_text))
                    return reject("invalid_binding", "Empty text must be static");
            }
            Path path(*this, ".item");
            result.child_count = 1;
            return node(object["item"], result.children[0], depth + 1, false, false, false,
                        true, result.source, in_scroll, TemplateNodeType::Repeat, in_overlay);
        }
        const bool overlay_child = parent_type == TemplateNodeType::Overlay && !root;
        if (result.type == TemplateNodeType::Overlay && in_overlay)
            return reject("invalid_layout", "Nested overlays are not supported");
        if (!keys(object, "type", "width", "height", "min_width", "min_height", "style",
                  result.type == TemplateNodeType::Row || result.type == TemplateNodeType::Column ||
                  result.type == TemplateNodeType::Overlay ? "children" :
                  result.type == TemplateNodeType::Label ? "text" : nullptr,
                  result.type == TemplateNodeType::Row ? "wrap" :
                  result.type == TemplateNodeType::Column ? "scroll" : nullptr,
                  overlay_child ? "x" : nullptr, overlay_child ? "y" : nullptr,
                  !root && (parent_type == TemplateNodeType::Row ||
                            parent_type == TemplateNodeType::Column) ? "weight" : nullptr)) return false;
        if (root) result.height.mode = TemplateSizeMode::Fill;
        if (!dimension(object, "width", root, true, overlay_child, source, result.width) ||
            !dimension(object, "height", root, false, overlay_child, source, result.height) ||
            !number(object, "min_width", 4096, result.min_width) ||
            !number(object, "min_height", 4096, result.min_height)) return false;
        if (overlay_child && (!position(object, "x", source, result.x) ||
                              !position(object, "y", source, result.y))) return false;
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
            if (!style(object["style"], result, source)) return false;
        }
        if (result.type == TemplateNodeType::Label) {
            Path path(*this, ".text");
            result.text = copy_string(object["text"], 191, false);
            return result.text && binding(result.text, source);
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
        size_t child_index = 0;
        for (JsonVariantConst child : children) {
            char segment[16];
            snprintf(segment, sizeof(segment), "[%u]", static_cast<unsigned>(child_index));
            Path child_path(*this, segment);
            if (!node(child, result.children[child_index], depth + 1, false, definite,
                      result.type == TemplateNodeType::Column, in_item, source,
                      in_scroll || result.scroll, result.type,
                      in_overlay || result.type == TemplateNodeType::Overlay)) return false;
            ++child_index;
            result.child_count = static_cast<uint8_t>(child_index);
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
    catalog->pool = static_cast<char*>(heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!catalog->text || !catalog->pool) {
        fail(error, "out_of_memory", "Cannot allocate catalog strings");
        template_catalog_destroy(catalog);
        return nullptr;
    }
    memcpy(catalog->text, data, length);
    catalog->text[length] = '\0';
    catalog->text_length = length;
    catalog->pool_capacity = length + 1;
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
const char* template_catalog_text(const TemplateCatalog* catalog, size_t* length) {
    if (length) *length = catalog ? catalog->text_length : 0;
    return catalog ? catalog->text : nullptr;
}

namespace {
void visit_node(const TemplateCatalog* catalog, const TemplateNode& node,
                const ListSourceDescriptor* source, char* path, size_t capacity,
                TemplateCatalogBindingVisitor visitor, void* context) {
    const size_t base = strlen(path);
    auto visit = [&](const char* suffix, const char* value) {
        if (!value) return;
        const int written = snprintf(path + base, capacity - base, "%s", suffix);
        if (written >= 0 && static_cast<size_t>(written) < capacity - base)
            visitor(value, source, path, context);
        path[base] = '\0';
    };
    if (node.type == TemplateNodeType::Label) visit(".text", node.text);
    visit(".x", node.x.geometry);
    visit(".y", node.y.geometry);
    visit(".width", node.width.geometry);
    visit(".height", node.height.geometry);
    visit(".style.background", node.style.background);
    visit(".style.border_color", node.style.border_color);
    visit(".style.text_color", node.style.text_color);
    for (uint8_t i = 0; i < node.child_count; ++i) {
        const int written = node.type == TemplateNodeType::Repeat
            ? snprintf(path + base, capacity - base, ".item")
            : snprintf(path + base, capacity - base, ".children[%u]", static_cast<unsigned>(i));
        if (written >= 0 && static_cast<size_t>(written) < capacity - base) {
            const TemplateNode* child = template_catalog_node(catalog, node.children[i]);
            if (child) visit_node(catalog, *child,
                node.type == TemplateNodeType::Repeat ? node.source : source,
                path, capacity, visitor, context);
        }
        path[base] = '\0';
    }
}

struct ConsumerCheck {
    const PadBinding* bindings;
    uint8_t binding_count;
    const ListSourceDescriptor* source = nullptr;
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
        if (!check.source) {
            check.code = "invalid_binding";
            check.message = "Item binding is unavailable outside a repeat";
        } else if (!list_source_field(check.source, params)) {
            check.code = "invalid_item_field";
            check.message = "Unknown item field";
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
                                const char* path, void* opaque) {
    auto& visit = *static_cast<ConsumerVisit*>(opaque);
    if (!visit.valid) return;
    ConsumerCheck check{visit.bindings, visit.binding_count};
    check.source = source;
    check_consumer_template(value, check);
    if (!check.code && item_binding_validate(value, source, visit.bindings,
                                             visit.binding_count)) {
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
    const TemplateNode* root = template_catalog_node(catalog, definition->root);
    if (!root) return false;
    char path[192];
    snprintf(path, sizeof(path), "$.templates[%u].view", static_cast<unsigned>(index));
    visit_node(catalog, *root, nullptr, path, sizeof(path), visitor, context);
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

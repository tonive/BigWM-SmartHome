#include "ha.h"

typedef struct { const uint8_t *at, *end; } span;

static int space(uint8_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
static void skip(span *s) { while (s->at < s->end && space(*s->at)) ++s->at; }
static int alpha(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int digit(char c) { return c >= '0' && c <= '9'; }

static int prefix(const char *text, const char *head) {
    while (*head && *head == *text) { ++head; ++text; }
    return !*head;
}

static int equals(span value, const char *text) {
    while (value.at < value.end && *text && *value.at == (uint8_t)*text) { ++value.at; ++text; }
    return value.at == value.end && !*text;
}

int ha_endpoint_valid(const char *endpoint) {
    const char *const scheme = "https://";
    if (!prefix(endpoint, scheme)) return 0;
    const char *at = endpoint + 8;
    unsigned label = 0;
    char last = 0;
    for (; *at && *at != ':'; ++at) {
        if ((size_t)(at - endpoint) >= HA_ENDPOINT_SIZE - 1) return 0;
        const char c = *at;
        if (c == '.') {
            if (!label || last == '-') return 0;
            label = 0;
        } else {
            if ((!alpha(c) && !digit(c) && c != '-') || (!label && c == '-') || label == 63) return 0;
            ++label;
        }
        last = c;
    }
    if (!label || last == '-') return 0;
    if (!*at) return 1;
    unsigned port = 0, digits = 0;
    for (++at; *at; ++at) {
        if (!digit(*at) || ++digits > 5 || (size_t)(at - endpoint) >= HA_ENDPOINT_SIZE - 1) return 0;
        port = port * 10 + (unsigned)(*at - '0');
    }
    return port > 0 && port <= 65535;
}

int ha_http_endpoint_valid(const char *endpoint) {
    if (!prefix(endpoint, "http://")) return 0;
    const char *at = endpoint + 7;
    unsigned octets[4];
    for (unsigned i = 0; i < 4; ++i) {
        unsigned value = 0, digits = 0;
        if (*at == '0' && digit(at[1])) return 0;
        while (digit(*at)) {
            if (++digits > 3) return 0;
            value = value * 10u + (unsigned)(*at++ - '0');
        }
        if (!digits || value > 255) return 0;
        octets[i] = value;
        if (i < 3 && *at++ != '.') return 0;
    }
    int private = octets[0] == 10 || (octets[0] == 192 && octets[1] == 168) ||
        (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31);
    if (!private || (*at && *at++ != ':')) return 0;
    if (!*at) return at[-1] != ':';
    unsigned port = 0, digits = 0;
    while (digit(*at)) {
        if (++digits > 5) return 0;
        port = port * 10u + (unsigned)(*at++ - '0');
    }
    return !*at && port > 0 && port <= 65535;
}

int ha_token_valid(const char *token) {
    unsigned segments = 0, length = 0, total = 0;
    for (; *token; ++token) {
        if (++total > 511) return 0;
        if (*token == '.') {
            if (!length) return 0;
            ++segments;
            length = 0;
        } else {
            if (!alpha(*token) && !digit(*token) && *token != '_' && *token != '-') return 0;
            ++length;
        }
    }
    return segments == 2 && length && total >= 32;
}

static int string(span *s) {
    if (s->at == s->end || *s->at++ != '"') return 0;
    while (s->at < s->end) {
        const uint8_t c = *s->at++;
        if (c == '"') return 1;
        if (c < 32) return 0;
        if (c == '\\' && (s->at == s->end || *s->at++ < 32)) return 0;
    }
    return 0;
}

static int value(span *s, unsigned depth) {
    skip(s);
    if (s->at == s->end || depth > 24) return 0;
    uint8_t first = *s->at;
    if (first == '"') return string(s);
    if (first == '{' || first == '[') {
        uint8_t close = first == '{' ? '}' : ']';
        ++s->at;
        skip(s);
        if (s->at < s->end && *s->at == close) { ++s->at; return 1; }
        for (;;) {
            if (first == '{') {
                if (!string(s)) return 0;
                skip(s);
                if (s->at == s->end || *s->at++ != ':') return 0;
            }
            if (!value(s, depth + 1)) return 0;
            skip(s);
            if (s->at == s->end) return 0;
            uint8_t c = *s->at++;
            if (c == close) return 1;
            if (c != ',') return 0;
            skip(s);
        }
    }
    const uint8_t *start = s->at;
    while (s->at < s->end && !space(*s->at) && *s->at != ',' && *s->at != '}' && *s->at != ']') ++s->at;
    return s->at != start;
}

static span member(span object, const char *name) {
    span empty = {object.end, object.end};
    skip(&object);
    if (object.at == object.end || *object.at++ != '{') return empty;
    skip(&object);
    while (object.at < object.end && *object.at == '"') {
        const uint8_t *key = object.at + 1;
        if (!string(&object)) return empty;
        int match = equals((span){key, object.at - 1}, name);
        skip(&object);
        if (object.at == object.end || *object.at++ != ':') return empty;
        skip(&object);
        const uint8_t *start = object.at;
        if (!value(&object, 0)) return empty;
        if (match) return (span){start, object.at};
        skip(&object);
        if (object.at == object.end || *object.at++ != ',') break;
        skip(&object);
    }
    return empty;
}

int ha_environment(const uint8_t *json, size_t size) {
    span object = {json, json + size};
    if (!equals(member(object, "version"), "1") || !equals(member(object, "environment_version"), "1")) return 0;
    span environment = member(object, "environment");
    if (equals(environment, "\"production\"")) return 1;
    return equals(environment, "\"test\"") ? 2 : 0;
}

static int text(span field, char *out, size_t limit, int strict) {
    if (field.end - field.at < 2 || *field.at != '"') return 0;
    ++field.at;
    --field.end;
    size_t n = 0;
    while (field.at < field.end) {
        uint8_t c = *field.at++;
        if (c == '\\') {
            if (strict || field.at == field.end) return 0;
            c = *field.at++;
            if (c == 'u') {
                if (field.end - field.at < 4) return 0;
                field.at += 4;
                c = '?';
            } else if (c == 'n' || c == 'r' || c == 't' || c == 'b' || c == 'f') c = ' ';
        }
        unsigned bytes = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if (bytes - 1 > (size_t)(field.end - field.at)) return 0;
        if (n + bytes >= limit) {
            if (strict) return 0;
            break;
        }
        out[n++] = (char)c;
        while (--bytes) out[n++] = (char)*field.at++;
    }
    out[n] = 0;
    return n != 0;
}

int ha_display_string(const uint8_t *json, size_t size, char *out, size_t capacity) {
    out[0] = 0;
    return text((span){json, json + size}, out, capacity, 0);
}

int ha_is_sensor(const ha_entity *entity) {
    return prefix(entity->id, "sensor.") || prefix(entity->id, "binary_sensor.");
}

static int supported(const char *id) {
    return prefix(id, "light.") || prefix(id, "switch.") || prefix(id, "fan.") ||
           prefix(id, "sensor.") || prefix(id, "binary_sensor.") || prefix(id, "input_boolean.") ||
           prefix(id, "scene.") || prefix(id, "cover.") || prefix(id, "climate.") ||
           prefix(id, "script.") || prefix(id, "humidifier.") || prefix(id, "vacuum.");
}

static int read_unsigned(span number, unsigned limit) {
    unsigned value = 0;
    if (number.at == number.end) return -1;
    while (number.at < number.end) {
        uint8_t c = *number.at++;
        if (!digit((char)c)) return -1;
        value = 10 * value + (unsigned)(c - '0');
        if (value > limit) return -1;
    }
    return (int)value;
}

static int16_t read_temperature(span number) {
    if (number.at == number.end) return HA_TEMP_UNKNOWN;
    int negative = *number.at == '-';
    if (negative) ++number.at;
    const uint8_t *start = number.at;
    while (number.at < number.end && digit((char)*number.at)) ++number.at;
    int whole = read_unsigned((span){start, number.at}, 300);
    if (whole < 0) return HA_TEMP_UNKNOWN;
    int total = whole * 100;
    if (number.at < number.end) {
        if (*number.at++ != '.' || number.at == number.end) return HA_TEMP_UNKNOWN;
        unsigned scale = 10;
        while (number.at < number.end) {
            const uint8_t digit_value = *number.at++;
            if (!digit((char)digit_value)) return HA_TEMP_UNKNOWN;
            total += ((int)digit_value - '0') * (int)scale;
            scale /= 10;
        }
    }
    return (int16_t)(negative ? -total : total);
}

static const char *const climate_modes[] = {"off", "heat", "cool", "heat_cool", "auto", "dry", "fan_only"};

const char *ha_climate_mode(unsigned index) {
    return index < HA_CLIMATE_MODE_COUNT ? climate_modes[index] : 0;
}

static unsigned climate_mode_mask(span values) {
    unsigned mask = 0;
    skip(&values);
    if (values.at == values.end || *values.at++ != '[') return 0;
    skip(&values);
    while (values.at < values.end && *values.at == '"') {
        const uint8_t *start = values.at + 1;
        if (!string(&values)) return 0;
        for (unsigned i = 0; i < HA_CLIMATE_MODE_COUNT; ++i)
            if (equals((span){start, values.at - 1}, climate_modes[i])) mask |= 1u << i;
        skip(&values);
        if (values.at == values.end || *values.at++ != ',') break;
        skip(&values);
    }
    return mask;
}

static int climate_fan_mode(span field, char mode[HA_CLIMATE_FAN_SIZE]) {
    size_t bytes = (size_t)(field.end - field.at);
    if (bytes <= 2 || bytes >= HA_CLIMATE_FAN_SIZE || *field.at != '"') return 0;
    // Keep the complete JSON string for the request, including any escapes.
    for (size_t i = 0; i < bytes; ++i) mode[i] = (char)field.at[i];
    mode[bytes] = 0;
    return 1;
}

static void climate_fan_options(ha_entity *entity, span values) {
    skip(&values);
    if (values.at == values.end || *values.at++ != '[') return;
    skip(&values);
    while (entity->climate_fan_count < HA_CLIMATE_FAN_LIMIT && values.at < values.end && *values.at == '"') {
        const uint8_t *start = values.at;
        if (!string(&values)) break;
        char *mode = entity->climate_fan_modes[entity->climate_fan_count];
        if (climate_fan_mode((span){start, values.at}, mode)) ++entity->climate_fan_count;
        skip(&values);
        if (values.at == values.end || *values.at++ != ',') break;
        skip(&values);
    }
}

void ha_climate_fan_name(const char *mode, char name[HA_CLIMATE_FAN_SIZE]) {
    const char *end = mode;
    while (*end) ++end;
    name[0] = 0;
    text((span){(const uint8_t *)mode, (const uint8_t *)end}, name, HA_CLIMATE_FAN_SIZE, 0);
}

int ha_update_climate_readings(ha_entity *entity, const uint8_t *json, size_t size) {
    span attributes = {json, json + size};
    span current = member(attributes, "current_temperature");
    span target = member(attributes, "temperature");
    span fan = member(attributes, "fan_mode");
    span low = member(attributes, "target_temp_low"), high = member(attributes, "target_temp_high");
    int16_t old_current = entity->climate_current, old_target = entity->climate_target;
    int16_t old_low = entity->climate_low, old_high = entity->climate_high;
    if (current.at != current.end) entity->climate_current = read_temperature(current);
    if (target.at != target.end) entity->climate_target = read_temperature(target);
    if (low.at != low.end) entity->climate_low = read_temperature(low);
    if (high.at != high.end) entity->climate_high = read_temperature(high);
    int fan_changed = 0;
    if (fan.at != fan.end && !equals(fan, entity->climate_fan)) {
        int had_fan = entity->climate_fan[0] != 0;
        int has_fan = climate_fan_mode(fan, entity->climate_fan);
        if (!has_fan) entity->climate_fan[0] = 0;
        fan_changed = had_fan || has_fan;
    }
    return fan_changed || old_current != entity->climate_current || old_target != entity->climate_target ||
        old_low != entity->climate_low || old_high != entity->climate_high;
}

static unsigned fan_speed_count(span step) {
    const uint8_t *at = step.at;
    while (step.at < step.end && digit((char)*step.at)) ++step.at;
    int whole = read_unsigned((span){at, step.at}, 100);
    if (whole < 0) return 0;
    unsigned scaled = (unsigned)whole * 100;
    if (step.at < step.end) {
        if (*step.at++ != '.' || step.at == step.end) return 0;
        unsigned decimal = 10;
        while (step.at < step.end) {
            if (!digit((char)*step.at)) return 0;
            scaled += (unsigned)(*step.at++ - '0') * decimal;
            decimal /= 10;
        }
    }
    if (scaled < 100 || scaled > 10000) return 0;
    return (10000 + scaled / 2) / scaled;
}

unsigned ha_fan_speeds(const ha_entity *entity, unsigned levels[4]) {
    unsigned speeds = entity->fan_speed_count;
    unsigned slots = speeds < 4 ? speeds : 4;
    for (unsigned i = 0; i < slots; ++i) {
        unsigned step = ((i + 1) * speeds + slots / 2) / slots;
        levels[i] = (step * 100) / speeds;
    }
    return slots;
}

enum { LIGHT_BRIGHTNESS = 1, LIGHT_TEMPERATURE = 2, LIGHT_RGB = 4 };

static unsigned light_modes(span modes) {
    static const char *const names[] = {
        "\"brightness\"", "\"color_temp\"", "\"hs\"", "\"rgb\"", "\"rgbw\"", "\"rgbww\"", "\"xy\"", "\"white\""
    };
    static const unsigned capabilities[] = {
        LIGHT_BRIGHTNESS, LIGHT_BRIGHTNESS | LIGHT_TEMPERATURE,
        LIGHT_BRIGHTNESS | LIGHT_RGB, LIGHT_BRIGHTNESS | LIGHT_RGB,
        LIGHT_BRIGHTNESS | LIGHT_RGB, LIGHT_BRIGHTNESS | LIGHT_RGB,
        LIGHT_BRIGHTNESS | LIGHT_RGB, LIGHT_BRIGHTNESS
    };
    unsigned mask = 0;
    skip(&modes);
    if (modes.at == modes.end || *modes.at++ != '[') return 0;
    skip(&modes);
    while (modes.at < modes.end && *modes.at == '"') {
        const uint8_t *start = modes.at;
        if (!string(&modes)) return 0;
        for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); ++i)
            if (equals((span){start, modes.at}, names[i])) mask |= capabilities[i];
        skip(&modes);
        if (modes.at == modes.end || *modes.at++ != ',') break;
        skip(&modes);
    }
    return mask;
}

static int32_t read_rgb(span array) {
    skip(&array);
    if (array.at == array.end || *array.at++ != '[') return -1;
    int32_t rgb = 0;
    for (unsigned i = 0; i < 3; ++i) {
        skip(&array);
        const uint8_t *start = array.at;
        while (array.at < array.end && digit((char)*array.at)) ++array.at;
        int component = read_unsigned((span){start, array.at}, 255);
        if (component < 0) return -1;
        rgb = (rgb << 8) | component;
        skip(&array);
        if (array.at == array.end || *array.at++ != (i == 2 ? ']' : ',')) return -1;
    }
    skip(&array);
    return array.at == array.end ? rgb : -1;
}

int ha_state_string(const uint8_t *json, size_t size, char *out, size_t capacity) {
    return capacity && text((span){json, json + size}, out, capacity, 0);
}

static int entity_from(span object, ha_entity *entity) {
    if (!text(member(object, "entity_id"), entity->id, sizeof(entity->id), 1) ||
        !text(member(object, "state"), entity->state, sizeof(entity->state), 0) ||
        !supported(entity->id)) return 0;
    for (const char *c = entity->id; *c; ++c)
        if (!(*c >= 'a' && *c <= 'z') && !digit(*c) && *c != '.' && *c != '_') return 0;
    span attributes = member(object, "attributes");
    unsigned lighting = prefix(entity->id, "light.") ? light_modes(member(attributes, "supported_color_modes")) : 0;
    entity->dimmable = (lighting & LIGHT_BRIGHTNESS) != 0;
    entity->brightness = entity->dimmable ? read_unsigned(member(attributes, "brightness"), 255) : -1;
    entity->min_kelvin = entity->max_kelvin = entity->kelvin = 0;
    if (lighting & LIGHT_TEMPERATURE) {
        int min = read_unsigned(member(attributes, "min_color_temp_kelvin"), 65535);
        int max = read_unsigned(member(attributes, "max_color_temp_kelvin"), 65535);
        int current = read_unsigned(member(attributes, "color_temp_kelvin"), 65535);
        if (min > 0 && max >= min) {
            entity->min_kelvin = (uint16_t)min;
            entity->max_kelvin = (uint16_t)max;
        }
        if (current > 0) entity->kelvin = (uint16_t)current;
    }
    entity->supports_rgb = (lighting & LIGHT_RGB) != 0;
    entity->rgb = entity->supports_rgb ? read_rgb(member(attributes, "rgb_color")) : -1;
    entity->cover_features = 0;
    entity->cover_position = -1;
    if (ha_is_cover(entity)) {
        span type = member(attributes, "device_class");
        if (!equals(type, "\"curtain\"") && !equals(type, "\"blind\"") && !equals(type, "\"shade\"")) return 0;
        int features = read_unsigned(member(attributes, "supported_features"), 65535);
        if (features >= 0) entity->cover_features = (uint8_t)features & 15u;
        entity->cover_position = read_unsigned(member(attributes, "current_position"), 100);
    }
    entity->climate_modes = entity->climate_unit = entity->climate_temperature_features = 0;
    entity->climate_fan_count = 0;
    entity->climate_fan[0] = 0;
    entity->climate_current = entity->climate_target = entity->climate_min = entity->climate_max = HA_TEMP_UNKNOWN;
    entity->climate_low = entity->climate_high = HA_TEMP_UNKNOWN;
    entity->climate_step = 0;
    if (ha_is_climate(entity)) {
        entity->climate_modes = climate_mode_mask(member(attributes, "hvac_modes"));
        span unit = member(attributes, "temperature_unit");
        entity->climate_unit = equals(unit, "\"°C\"") ? 'C' : equals(unit, "\"°F\"") ? 'F' : 0;
        ha_update_climate_readings(entity, attributes.at, (size_t)(attributes.end - attributes.at));
        int features = read_unsigned(member(attributes, "supported_features"), 65535);
        if (features >= 0) entity->climate_temperature_features = (uint8_t)features & 3;
        if (features >= 0 && (features & 8)) climate_fan_options(entity, member(attributes, "fan_modes"));
        if (features >= 0 && (features & 3)) {
            entity->climate_min = read_temperature(member(attributes, "min_temp"));
            entity->climate_max = read_temperature(member(attributes, "max_temp"));
            int step = read_temperature(member(attributes, "target_temp_step"));
            if (step > 0) entity->climate_step = (int16_t)step;
        }
    }
    entity->humidity_current = entity->humidity_target = entity->humidity_min = entity->humidity_max = -1;
    entity->humidity_step = 0;
    entity->vacuum_features = 0;
    if (ha_is_humidifier(entity)) {
        entity->humidity_current = read_unsigned(member(attributes, "current_humidity"), 100);
        entity->humidity_target = read_unsigned(member(attributes, "humidity"), 100);
        entity->humidity_min = read_unsigned(member(attributes, "min_humidity"), 100);
        entity->humidity_max = read_unsigned(member(attributes, "max_humidity"), 100);
        int step = read_unsigned(member(attributes, "target_humidity_step"), 100);
        entity->humidity_step = step > 0 ? step : 1;
    }
    if (ha_is_vacuum(entity)) {
        int features = read_unsigned(member(attributes, "supported_features"), 65535);
        if (features >= 0) entity->vacuum_features = (uint16_t)features;
    }
    entity->triggered[0] = entity->unit[0] = entity->device_class[0] = entity->last_updated[0] = 0;
    if (ha_is_script(entity)) text(member(attributes, "last_triggered"), entity->triggered, sizeof(entity->triggered), 1);
    text(member(attributes, "unit_of_measurement"), entity->unit, sizeof(entity->unit), 0);
    text(member(attributes, "device_class"), entity->device_class, sizeof(entity->device_class), 1);
    text(member(object, "last_updated"), entity->last_updated, sizeof(entity->last_updated), 1);
    entity->fan_speed_count = 0;
    entity->fan_percentage = -1;
    entity->oscillating = -1;
    if (prefix(entity->id, "fan.")) {
        int features = read_unsigned(member(attributes, "supported_features"), 65535);
        if (features >= 0 && (features & 1)) {
            unsigned speeds = fan_speed_count(member(attributes, "percentage_step"));
            entity->fan_speed_count = speeds ? speeds : 1;
            entity->fan_percentage = read_unsigned(member(attributes, "percentage"), 100);
        }
        if (features >= 0 && (features & 2)) {
            span oscillating = member(attributes, "oscillating");
            if (equals(oscillating, "true")) entity->oscillating = 1;
            else if (equals(oscillating, "false")) entity->oscillating = 0;
        }
    }
    if (!text(member(attributes, "friendly_name"), entity->name, sizeof(entity->name), 0))
        entity->name[0] = 0;
    return 1;
}

int ha_read_entity(const uint8_t *json, size_t size, ha_entity *entity) {
    span object = {json, json + size}, input = object;
    if (!value(&input, 0)) return 0;
    skip(&input);
    return input.at == input.end && entity_from(object, entity);
}

int ha_read_entities(const uint8_t *json, size_t size, ha_entity list[HA_ENTITY_LIMIT],
                     unsigned *count, int *limited) {
    span input = {json, json + size};
    skip(&input);
    if (input.at == input.end || *input.at++ != '[') return 0;
    unsigned used = 0;
    int overflow = 0;
    skip(&input);
    if (input.at < input.end && *input.at != ']') {
        for (;;) {
            const uint8_t *start = input.at;
            if (!value(&input, 0)) return 0;
            ha_entity entity;
            if (entity_from((span){start, input.at}, &entity)) {
                if (used < HA_ENTITY_LIMIT) list[used++] = entity;
                else {
                    overflow = 1;
                    // A long list of diagnostics must not crowd later household controls out of the cache.
                    if (!ha_is_sensor(&entity)) {
                        unsigned slot = used;
                        while (slot && !ha_is_sensor(&list[slot - 1])) --slot;
                        if (slot) list[slot - 1] = entity;
                    }
                }
            }
            skip(&input);
            if (input.at == input.end || *input.at != ',') break;
            ++input.at;
            skip(&input);
        }
    }
    if (input.at == input.end || *input.at++ != ']') return 0;
    skip(&input);
    if (input.at != input.end) return 0;
    *count = used;
    *limited = overflow;
    return 1;
}

int ha_is_scene(const ha_entity *entity) { return prefix(entity->id, "scene."); }
int ha_is_script(const ha_entity *entity) { return prefix(entity->id, "script."); }
int ha_is_vacuum(const ha_entity *entity) { return prefix(entity->id, "vacuum."); }
int ha_is_humidifier(const ha_entity *entity) { return prefix(entity->id, "humidifier."); }

int ha_is_cover(const ha_entity *entity) { return prefix(entity->id, "cover."); }
int ha_is_climate(const ha_entity *entity) { return prefix(entity->id, "climate."); }

int ha_climate_temperature_available(const ha_entity *entity) {
    const char *end = entity->state;
    while (*end) ++end;
    const span state = {(const uint8_t *)entity->state, (const uint8_t *)end};
    return (entity->climate_temperature_features & 1) && entity->climate_min != HA_TEMP_UNKNOWN &&
        entity->climate_max > entity->climate_min &&
        entity->climate_step > 0 && entity->climate_target >= entity->climate_min &&
        entity->climate_target <= entity->climate_max &&
        (equals(state, "heat") || equals(state, "cool"));
}

int ha_climate_range_available(const ha_entity *entity) {
    const char *end = entity->state;
    while (*end) ++end;
    return (entity->climate_temperature_features & 2) &&
        equals((span){(const uint8_t *)entity->state, (const uint8_t *)end}, "heat_cool") &&
        entity->climate_min != HA_TEMP_UNKNOWN && entity->climate_step > 0 &&
        entity->climate_low >= entity->climate_min && entity->climate_low < entity->climate_high &&
        entity->climate_high <= entity->climate_max;
}

int ha_cover_moving(const ha_entity *entity) {
    const char *end = entity->state;
    while (*end) ++end;
    const span state = {(const uint8_t *)entity->state, (const uint8_t *)end};
    return equals(state, "opening") || equals(state, "closing");
}

int ha_scene_logged(const ha_entity *entity) {
    if (!ha_is_scene(entity)) return 0;
    const char *value = entity->state;
    const char format[] = "####-##-##T##:##:##";
    for (unsigned i = 0; format[i]; ++i) {
        if (format[i] == '#' ? !digit(value[i]) : value[i] != format[i]) return 0;
    }
    unsigned i = sizeof(format) - 1;
    if (value[i] == '.') {
        ++i;
        if (!digit(value[i])) return 0;
        while (digit(value[i])) ++i;
    }
    if (value[i] == 'Z') return value[i + 1] == 0;
    if (value[i] != '+' && value[i] != '-') return 0;
    ++i;
    for (const char *zone = "##:##"; *zone; ++zone, ++i)
        if (*zone == '#' ? !digit(value[i]) : value[i] != *zone) return 0;
    return value[i] == 0;
}

const char *ha_service(const ha_entity *entity) {
    const char *end = entity->state;
    while (*end) ++end;
    const span state = {(const uint8_t *)entity->state, (const uint8_t *)end};
    if (ha_is_scene(entity)) return ha_scene_logged(entity) || equals(state, "unknown") ? "scene" : 0;
    if (ha_is_script(entity)) return equals(state, "off") ? "script" : 0;
    if (ha_is_vacuum(entity))
        return entity->vacuum_features && !equals(state, "unavailable") && !equals(state, "unknown") &&
            !equals(state, "error") ? "vacuum" : 0;
    if (ha_is_cover(entity))
        return entity->cover_features && (equals(state, "open") || equals(state, "closed") || ha_cover_moving(entity)) ?
            "cover" : 0;
    if (ha_is_climate(entity))
        return !equals(state, "unavailable") && !equals(state, "unknown") &&
            (entity->climate_modes || ha_climate_temperature_available(entity) || ha_climate_range_available(entity) ||
             (entity->climate_fan_count && !equals(state, "off"))) ? "climate" : 0;
    if (!equals(state, "on") && !equals(state, "off")) return 0;
    if (prefix(entity->id, "light.")) return "light";
    if (prefix(entity->id, "switch.")) return "switch";
    if (prefix(entity->id, "fan.")) return "fan";
    if (ha_is_humidifier(entity)) return "humidifier";
    if (prefix(entity->id, "input_boolean.")) return "input_boolean";
    return 0;
}

uint32_t ha_refresh_delay(unsigned failures) {
    if (!failures) return 5000;
    if (failures > 4) failures = 4;
    return 2000u << (failures - 1);
}

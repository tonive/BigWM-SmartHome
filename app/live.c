#include "live.h"

enum phase { OFF, OPEN, HEADERS, GREETING, AUTH_SEND, AUTH_WAIT, SUB_SEND, SUB_WAIT, LIVE,
             END_FRAME, END_WAIT, END_STREAM, END_RESULT };
static enum phase phase;
static uint64_t id, deadline, heartbeat, heartbeat_deadline;
static int retire_error, waiting_pong, updated, ready, snapshot;
static unsigned received;
static uint8_t incoming[768 * 1024], chunk[4096], transmit[HA_ENTITY_LIMIT * (HA_ENTITY_ID_SIZE + 4) + 96];
static ha_entity *catalog_target;
static unsigned catalog_count;
static int catalog_limited, catalog_complete;
static char expected_accept[29];
static struct { char key[48], name[64]; } areas[HA_ENTITY_LIMIT];
static unsigned area_count;
static unsigned char source[HA_ENTITY_LIMIT];
static int sources_ready;

int live_sources_ready(void) { return sources_ready; }

const char *live_xiaomi_source(unsigned entity) {
    static const char *const names[] = {"", "Xiaomi Home", "Xiaomi Miot", "Xiaomi Miio"};
    return names[source[entity]];
}
static unsigned registry_command, registry_received;
static char entity_area[HA_ENTITY_LIMIT][48], entity_device[HA_ENTITY_LIMIT][48];
static char room_name[HA_ENTITY_LIMIT][64];

#include "ws_protocol.inc"

void live_refresh_rooms(void) {
    // Keep the last complete display until each registry responds.
    if (!registry_received) registry_command = 2;
}

void live_reset_rooms(unsigned entities) {
    area_count = 0;
    sources_ready = 0;
    wipe(source, sizeof(source));
    wipe(entity_area, sizeof(entity_area));
    wipe(entity_device, sizeof(entity_device));
    wipe(room_name, sizeof(room_name));
    registry_received = 0;
    registry_command = entities ? 2 : 0;
}

const char *live_room(unsigned entity) { return room_name[entity]; }
unsigned live_area_count(void) { return area_count; }
const char *live_area_key(unsigned index) { return areas[index].key; }
const char *live_area_name(unsigned index) { return areas[index].name; }
const char *live_area_id(unsigned entity) { return room_name[entity][0] ? entity_area[entity] : ""; }
int live_same_device(unsigned first, unsigned second) {
    return entity_device[first][0] && equal((const uint8_t *)entity_device[first], length(entity_device[first]),
                                            entity_device[second], 0);
}

static struct json_span next_item(struct json_span *array) {
    unsigned start = 0, end, depth = 0, quoted = 0;
    while (start < array->length && (spaces(array->bytes[start]) || array->bytes[start] == ',')) ++start;
    if (start == array->length || array->bytes[start] != '{') return (struct json_span){NULL, 0};
    for (end = start; end < array->length; ++end) {
        uint8_t c = array->bytes[end];
        if (quoted) {
            if (c == '\\') ++end;
            else if (c == '"') quoted = 0;
        } else if (c == '"') quoted = 1;
        else if (c == '{' || c == '[') ++depth;
        else if ((c == '}' || c == ']') && !--depth) {
            struct json_span item = {array->bytes + start, end - start + 1};
            array->bytes += end + 1;
            array->length -= end + 1;
            return item;
        }
    }
    return (struct json_span){NULL, 0};
}

static int registry_key(struct json_span item, const char *key, char *out, unsigned capacity) {
    struct json_span field = member(item, key);
    return field.length && ha_state_string(field.bytes, field.length, out, capacity);
}

static void read_registry(unsigned command, struct json_span result, const ha_entity *entities, unsigned count) {
    struct json_span array = command == 2 ? member(result, "entities") : result;
    if (!array.length || array.bytes[0] != '[') return;
    if (command == 2) {
        wipe(source, sizeof(source));
        wipe(entity_area, sizeof(entity_area));
        wipe(entity_device, sizeof(entity_device));
        sources_ready = updated = 1;
    } else if (command == 4) {
        area_count = 0;
        wipe(room_name, sizeof(room_name));
    }
    ++array.bytes;
    --array.length;
    for (struct json_span item = next_item(&array); item.length; item = next_item(&array)) {
        char key[HA_ENTITY_ID_SIZE];
        if (!registry_key(item, command == 2 ? "ei" : command == 3 ? "id" : "area_id", key, sizeof(key))) continue;
        if (command == 4 && area_count < HA_ENTITY_LIMIT &&
            registry_key(item, "area_id", areas[area_count].key, sizeof(areas[0].key))) {
            struct json_span name = member(item, "name");
            if (name.length && ha_display_string(name.bytes, name.length, areas[area_count].name,
                                                 sizeof(areas[0].name))) ++area_count;
        }
        for (unsigned i = 0; i < count; ++i) {
            const char *match = command == 2 ? entities[i].id : command == 3 ? entity_device[i] : entity_area[i];
            if (!equal((const uint8_t *)match, length(match), key, 0)) continue;
            if (command == 2) {
                struct json_span platform = member(item, "pl");
                source[i] = is(platform, "\"xiaomi_home\"") ? 1 :
                            is(platform, "\"xiaomi_miot\"") ? 2 :
                            is(platform, "\"xiaomi_miio\"") ? 3 : 0;
                registry_key(item, "ai", entity_area[i], sizeof(entity_area[i]));
                registry_key(item, "di", entity_device[i], sizeof(entity_device[i]));
            } else if (command == 3 && !entity_area[i][0]) {
                registry_key(item, "area_id", entity_area[i], sizeof(entity_area[i]));
            } else if (command == 4) {
                struct json_span name = member(item, "name");
                if (name.length) ha_display_string(name.bytes, name.length, room_name[i], sizeof(room_name[i]));
            }
        }
    }
    if (command == 4) updated = 1;
}

static int operation(const dawan_streaming_host *stream, unsigned kind, const char *endpoint,
                     const uint8_t *data, unsigned bytes) {
    const dawan_app_host *host = &stream->base.base;
    dawan_job job = {
        .size = sizeof(job), .kind = kind, .timeout_ms = 6000, .response_limit = sizeof(chunk),
        .generation = host->ui.base.instance, .id = id,
        .url = kind == DAWAN_STREAM_OPEN ? endpoint : "",
        .method = "", .header_name = "", .header_value = "", .key = "", .body = data, .bytes = bytes
    };
    return host->jobs->submit(host->ui.base.instance, &job);
}

static int send_frame(const dawan_streaming_host *stream, uint8_t opcode, const uint8_t *message, unsigned bytes) {
    uint8_t mask[4];
    if (bytes > sizeof(transmit) - 8 ||
        stream->random_bytes(stream->base.base.ui.base.instance, mask, sizeof(mask)) != DAWAN_OK)
        return DAWAN_INVALID;
    unsigned offset = 2;
    transmit[0] = 0x80 | opcode;
    transmit[1] = 0x80 | (bytes < 126 ? bytes : 126);
    if (bytes >= 126) {
        transmit[offset++] = bytes >> 8;
        transmit[offset++] = bytes;
    }
    for (unsigned i = 0; i < sizeof(mask); ++i) transmit[offset++] = mask[i];
    for (unsigned i = 0; i < bytes; ++i) transmit[offset+i] = message[i] ^ mask[i % 4];
    int result = operation(stream, DAWAN_STREAM_SEND, "", transmit, offset + bytes);
    wipe(transmit, offset + bytes);
    return result;
}

static void update_entities(struct json_span block, ha_entity *entities, unsigned count, int delta) {
    // HA indexes snapshot entries by entity ID. Walk the JSON once even for large snapshots.
    if (!block.length || block.bytes[0] != '{') return;
    unsigned cursor = 1;
    while (cursor < block.length) {
        while (cursor < block.length && (spaces(block.bytes[cursor]) || block.bytes[cursor] == ',')) ++cursor;
        if (cursor >= block.length || block.bytes[cursor++] != '"') break;
        unsigned start = cursor;
        while (cursor < block.length && block.bytes[cursor] != '"') ++cursor;
        unsigned size = cursor - start;
        if (cursor >= block.length) break;
        ++cursor;
        while (cursor < block.length && spaces(block.bytes[cursor])) ++cursor;
        if (cursor >= block.length || block.bytes[cursor++] != ':') break;
        struct json_span tail = {block.bytes + cursor, block.length - cursor};
        struct json_span entry = next_item(&tail);
        if (!entry.length) break;
        cursor = block.length - tail.length;
        unsigned i = 0;
        while (i < count && !equal(block.bytes + start, size, entities[i].id, 0)) ++i;
        if (i == count) continue;
        if (delta) entry = member(entry, "+");
        struct json_span state = member(entry, "s");
        char replacement[sizeof(entities[i].state)];
        if (state.length && ha_state_string(state.bytes, state.length, replacement, sizeof(replacement)) &&
            !equal((const uint8_t *)entities[i].state, length(entities[i].state), replacement, 0)) {
            copy(entities[i].state, replacement);
            updated = 1;
        }
        if (ha_is_climate(&entities[i])) {
            struct json_span attributes = member(entry, "a");
            if (attributes.length && ha_update_climate_readings(&entities[i], attributes.bytes, attributes.length))
                updated = 1;
        }
    }
}

static void handle_message(struct json_span message, uint64_t now, ha_entity *entities, unsigned count) {
    struct json_span type = member(message, "type"), number = member(message, "id");
    if (phase == GREETING && is(type, "\"auth_required\"")) {
        phase = AUTH_SEND;
    } else if (phase == AUTH_WAIT) {
        if (is(type, "\"auth_ok\"")) phase = SUB_SEND;
        else if (is(type, "\"auth_invalid\"")) retire_error = 1;
    } else if (phase == SUB_WAIT && is(number, "1") && is(type, "\"result\"")) {
        if (!is(member(message, "success"), "true")) retire_error = 1;
        else if (catalog_target) {
            struct json_span result = member(message, "result");
            catalog_complete = result.length && ha_read_entities(result.bytes, result.length, catalog_target,
                                                                  &catalog_count, &catalog_limited);
            if (!catalog_complete) retire_error = 1;
            phase = END_FRAME;
            deadline = now + 3000;
        } else {
            phase = LIVE;
            heartbeat = now + 10000;
        }
    } else if (phase == LIVE && registry_received && is(type, "\"result\"") &&
               number.length == 1 && number.bytes[0] == '0' + registry_received) {
        if (is(member(message, "success"), "true")) read_registry(registry_received, member(message, "result"), entities, count);
        registry_command = registry_received < 4 ? registry_received + 1 : 0;
        registry_received = 0;
    } else if (phase == LIVE && is(number, "1") && is(type, "\"event\"")) {
        struct json_span event = member(message, "event");
        if (!snapshot) {
            struct json_span added = member(event, "a");
            if (!added.length) return;
            update_entities(added, entities, count, 0);
            snapshot = ready = updated = 1;
        } else {
            update_entities(member(event, "a"), entities, count, 0);
            update_entities(member(event, "c"), entities, count, 1);
            struct json_span removed = member(event, "r");
            if (removed.length > 2) retire_error = 1;
        }
    }
}

static void consume(unsigned bytes) {
    for (unsigned i = bytes; i < received; ++i) incoming[i-bytes] = incoming[i];
    received -= bytes;
}

static void parse(const dawan_streaming_host *stream, uint64_t now, ha_entity *entities, unsigned count) {
    if (phase == HEADERS) {
        unsigned end = 3;
        while (end < received && !(incoming[end-3] == '\r' && incoming[end-2] == '\n' &&
              incoming[end-1] == '\r' && incoming[end] == '\n')) ++end;
        if (end >= received) {
            if (received > 4096) retire_error = 1;
            return;
        }
        if (!accept_upgrade(end + 1)) { retire_error = 1; return; }
        consume(end + 1);
        phase = GREETING;
    }
    while (received >= 2 && phase >= GREETING && phase <= END_WAIT) {
        unsigned opcode = incoming[0] & 15, size = incoming[1] & 127, offset = 2;
        if ((incoming[0] & 0xf0) != 0x80 || (incoming[1] & 128) ||
            (opcode != 1 && opcode != 8 && opcode != 9 && opcode != 10) ||
            (opcode >= 8 && size >= 126)) {
            retire_error = 1;
            return;
        }
        if (size == 127) {
            if (received < 10) return;
            if (incoming[2] || incoming[3] || incoming[4] || incoming[5] || incoming[6]) {
                retire_error = 1;
                return;
            }
            size = ((unsigned)incoming[7] << 16) | ((unsigned)incoming[8] << 8) | incoming[9];
            if (size < 65536) { retire_error = 1; return; }
            offset = 10;
        } else if (size == 126) {
            if (received < 4) return;
            size = (unsigned)incoming[2] << 8 | incoming[3];
            offset = 4;
        }
        if (size > sizeof(incoming) - offset) { retire_error = 1; return; }
        if (received < offset + size) return;
        if (opcode == 8) {
            if (phase != END_WAIT) retire_error = 1;
            phase = END_STREAM;
            deadline = now + 6000;
            received = 0;
            return;
        }
        if (opcode == 9) {
            int rc = send_frame(stream, 10, incoming + offset, size);
            if (rc == DAWAN_BUSY) return;
            if (rc != DAWAN_OK) { retire_error = 1; return; }
        } else if (opcode == 10 && waiting_pong && size == 2 &&
                   incoming[offset] == 'b' && incoming[offset + 1] == 'w') {
            waiting_pong = 0;
            heartbeat = now + 10000;
        } else if (opcode == 1 && phase < END_FRAME) {
            handle_message((struct json_span){incoming + offset, size}, now, entities, count);
        }
        consume(offset + size);
    }
}

static int send_auth(const dawan_streaming_host *stream, const char *token) {
    char message[550];
    copy(copy(copy(message, "{\"type\":\"auth\",\"access_token\":\""), token), "\"}");
    int rc = send_frame(stream, 1, (const uint8_t *)message, length(message));
    wipe(message, sizeof(message));
    return rc;
}

static int send_entity_request(const dawan_streaming_host *stream, const char *header, const ha_entity *entities, unsigned count) {
    static char request[HA_ENTITY_LIMIT * (HA_ENTITY_ID_SIZE + 4) + 128];
    char *out = copy(request, header);
    for (unsigned i = 0; i < count; ++i) {
        if (i) *out++ = ',';
        *out++ = '"';
        out = copy(out, entities[i].id);
        *out++ = '"';
    }
    copy(out, "]}");
    int rc = send_frame(stream, 1, (const uint8_t *)request, length(request));
    wipe(request, sizeof(request));
    return rc;
}

int live_active(void) { return phase != OFF; }
int live_ready(void) { return ready; }

void live_clear(void) {
    phase = OFF;
    catalog_target = NULL;
    if (registry_received) registry_command = !retire_error ? registry_received :
        registry_received < 4 ? registry_received + 1 : 0;
    ready = snapshot = updated = retire_error = waiting_pong = 0;
    registry_received = 0;
    wipe(incoming, sizeof(incoming));
    received = 0;
    wipe(chunk, sizeof(chunk));
}

static int close_result(void) {
    int result = retire_error ? LIVE_FALLBACK : LIVE_STOPPED;
    live_clear();
    return result;
}

int live_start(const dawan_streaming_host *stream, const char *endpoint, uint64_t now, uint64_t *job_id) {
    if (phase != OFF) return 0;
    id = *job_id + 1;
    if (operation(stream, DAWAN_STREAM_OPEN, endpoint, NULL, 0) != DAWAN_OK) return 0;
    *job_id = id;
    phase = OPEN;
    deadline = now + 10000;
    return 1;
}

int live_catalog_start(const dawan_streaming_host *stream, const char *endpoint, uint64_t now,
                       uint64_t *job_id, ha_entity *target) {
    if (!live_start(stream, endpoint, now, job_id)) return 0;
    catalog_target = target;
    catalog_complete = 0;
    deadline = now + 30000;
    return 1;
}

int live_catalog_result(unsigned *count, int *limited) {
    if (!catalog_complete) return 0;
    *count = catalog_count;
    *limited = catalog_limited;
    catalog_complete = 0;
    return 1;
}

int live_tick(const dawan_streaming_host *stream, const char *endpoint, const char *token,
              ha_entity *entities, unsigned count, uint64_t now, int stop) {
    const dawan_app_host *host = &stream->base.base;
    uint64_t instance = host->ui.base.instance;
    if (phase == OFF) return LIVE_STOPPED;
    updated = 0;
    for (unsigned i = 0; i < 4; ++i) {
        dawan_result result = {.size = sizeof(result)};
        if (host->jobs->poll(instance, &result, chunk, sizeof(chunk)) != DAWAN_OK) break;
        if (result.generation != instance || result.id != id) continue;
        if (result.kind == DAWAN_OPENED && phase == OPEN) {
            if (result.result != DAWAN_OK) { retire_error = 1; return close_result(); }
            if (stop) { phase = END_STREAM; deadline = now + 2500; break; }
            uint8_t nonce[16];
            if (stream->random_bytes(instance, nonce, sizeof(nonce)) != DAWAN_OK) { retire_error = 1; break; }
            char request[HA_ENDPOINT_SIZE + 165], key[25];
            encode64(key, nonce, sizeof(nonce));
            accept_for(key, expected_accept);
            char *at = copy(copy(request, "GET /api/websocket HTTP/1.1\r\nHost: "), endpoint + 8);
            at = copy(at, "\r\nConnection: Upgrade\r\nUpgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: ");
            copy(copy(at, key), "\r\n\r\n");
            if (operation(stream, DAWAN_STREAM_SEND, "", (const uint8_t *)request, length(request)) != DAWAN_OK) {
                retire_error = 1; break;
            }
            phase = HEADERS;
        } else if (result.kind == DAWAN_BYTES && phase >= HEADERS && phase <= END_WAIT) {
            if (result.bytes > sizeof(chunk) || result.bytes > sizeof(incoming) - received) { retire_error = 1; break; }
            for (unsigned j = 0; j < result.bytes; ++j) incoming[received++] = chunk[j];
            parse(stream, now, entities, count);
        } else if (result.kind == DAWAN_CLOSED) {
            if (phase < END_FRAME) retire_error = 1;
            return close_result();
        } else if (result.kind == DAWAN_DONE && result.result != DAWAN_OK) {
            if (phase == OPEN) { retire_error = 1; return close_result(); }
            retire_error = 1;
        }
    }

    if (received && phase >= HEADERS && phase <= END_WAIT && !retire_error) parse(stream, now, entities, count);
    if ((phase < LIVE || (phase == LIVE && !ready)) && now >= deadline) retire_error = 1;
    if (waiting_pong && now >= heartbeat_deadline) retire_error = 1;
    if ((stop || retire_error) && phase < END_FRAME) {
        ready = 0;
        phase = retire_error || phase <= HEADERS ? END_STREAM : END_FRAME;
        deadline = now + 3000;
    }
    if (phase == END_WAIT && now >= deadline) {
        phase = END_STREAM;
        deadline = now + 2500;
    }
    if ((phase == END_STREAM || phase == END_RESULT) && now >= deadline) {
        live_clear();
        return LIVE_BLOCKED;
    }
    int rc = DAWAN_OK;
    if (phase == AUTH_SEND) {
        rc = send_auth(stream, token);
        if (rc == DAWAN_OK) phase = AUTH_WAIT;
    } else if (phase == SUB_SEND && catalog_target) {
        static const char request[] = "{\"id\":1,\"type\":\"get_states\"}";
        rc = send_frame(stream, 1, (const uint8_t *)request, sizeof(request) - 1);
        if (rc == DAWAN_OK) phase = SUB_WAIT;
    } else if (phase == SUB_SEND) {
        rc = send_entity_request(stream, "{\"id\":1,\"type\":\"subscribe_entities\",\"entity_ids\":[", entities, count);
        if (rc == DAWAN_OK) phase = SUB_WAIT;
    } else if (phase == LIVE && ready && registry_command && !registry_received) {
        if (registry_command == 2) {
            rc = send_entity_request(stream, "{\"id\":2,\"type\":\"config/entity_registry/list_for_display\",\"entity_ids\":[",
                                     entities, count);
        } else {
            const char *request = registry_command == 3 ? "{\"id\":3,\"type\":\"config/device_registry/list\"}" :
                "{\"id\":4,\"type\":\"config/area_registry/list\"}";
            rc = send_frame(stream, 1, (const uint8_t *)request, length(request));
        }
        if (rc == DAWAN_OK) registry_received = registry_command;
    } else if (phase == LIVE && !waiting_pong && now >= heartbeat) {
        static const uint8_t ping[] = {'b', 'w'};
        rc = send_frame(stream, 9, ping, sizeof(ping));
        if (rc == DAWAN_OK) { waiting_pong = 1; heartbeat_deadline = now + 5500; }
    } else if (phase == END_FRAME) {
        static const uint8_t normal[] = {3, 232};
        rc = send_frame(stream, 8, normal, sizeof(normal));
        if (rc == DAWAN_OK) phase = END_WAIT;
    } else if (phase == END_STREAM) {
        rc = operation(stream, DAWAN_STREAM_CLOSE, "", NULL, 0);
        if (rc == DAWAN_OK) phase = END_RESULT;
    }
    if (rc != DAWAN_OK && rc != DAWAN_BUSY) retire_error = 1;
    return updated ? LIVE_UPDATED : LIVE_WAITING;
}

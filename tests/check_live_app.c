#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "live.c"

static void feed(const char *text, ha_entity *entities) {
    handle_message((struct json_span){(const uint8_t *)text, strlen(text)}, 80, entities, 2);
}

static int emitted;
static int32_t transport_lost(uint64_t instance, dawan_result *result, uint8_t *buffer, uint32_t capacity) {
    (void)buffer; (void)capacity;
    if (emitted++) return DAWAN_BUSY;
    result->generation = instance;
    result->id = id;
    result->kind = DAWAN_CLOSED;
    result->result = -6;
    return DAWAN_OK;
}

int main(void) {
    char key[25], accept[29];
    encode64(key, (const uint8_t *)"the sample nonce", 16);
    accept_for(key, accept);
    assert(!strcmp(accept, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo="));
    ha_entity entities[2] = {{.id = "switch.fixture", .state = "off"}, {.id = "sensor.fixture", .state = "10"}};
    phase = SUB_WAIT;
    feed("{\"id\":1,\"type\":\"result\",\"success\":true}", entities);
    assert(phase == LIVE && !ready);
    feed("{\"id\":1,\"type\":\"event\",\"event\":{\"a\":{\"switch.fixture\":{\"s\":\"on\"},"
         "\"sensor.fixture\":{\"s\":\"11\"}}}}", entities);
    assert(ready && !strcmp(entities[0].state, "on") && !strcmp(entities[1].state, "11"));
    feed("{\"id\":1,\"type\":\"event\",\"event\":{\"c\":{\"switch.fixture\":{\"+\":{\"s\":\"off\"}},"
         "\"sensor.fixture\":{\"+\":{\"a\":{\"s\":\"wrong\"}}}}}}", entities);
    assert(!strcmp(entities[0].state, "off") && !strcmp(entities[1].state, "11"));
    live_reset_rooms(2);
    registry_received = 2;
    feed("{\"id\":2,\"type\":\"result\",\"success\":true,\"result\":{\"entities\":["
         "{\"ei\":\"switch.fixture\",\"pl\":\"xiaomi_home\",\"ai\":\"living\",\"di\":\"dev\"},{\"ei\":\"sensor.fixture\",\"di\":\"dev\"}]}}", entities);
    assert(live_sources_ready() && !strcmp(live_xiaomi_source(0), "Xiaomi Home"));
    assert(!live_xiaomi_source(1)[0]);
    assert(registry_command == 3 && !registry_received);
    registry_received = 3;
    feed("{\"id\":3,\"type\":\"result\",\"success\":true,\"result\":[{\"id\":\"dev\",\"area_id\":\"office\"}]}", entities);
    registry_received = 4;
    feed("{\"id\":4,\"type\":\"result\",\"success\":true,\"result\":["
         "{\"area_id\":\"office\",\"name\":\"Office\"},{\"area_id\":\"living\",\"name\":\"Living\"}]}", entities);
    assert(live_area_count() == 2 && !strcmp(live_area_name(0), "Office"));
    assert(!strcmp(live_area_id(0), live_area_key(1)));
    assert(!registry_command && !registry_received && live_same_device(0, 1));
    assert(!strcmp(live_room(0), "Living") && !strcmp(live_room(1), "Office"));
    live_refresh_rooms();
    assert(registry_command == 2 && live_area_count() == 2);
    assert(!strcmp(live_room(0), "Living") && !strcmp(live_xiaomi_source(0), "Xiaomi Home"));
    registry_received = 2;
    feed("{\"id\":2,\"type\":\"result\",\"success\":true,\"result\":{\"entities\":[]}}", entities);
    assert(!live_xiaomi_source(0)[0] && !strcmp(live_room(0), "Living"));
    registry_received = 4;
    feed("{\"id\":4,\"type\":\"result\",\"success\":true,\"result\":[]}", entities);
    assert(!live_area_count() && !live_room(0)[0]);
    live_reset_rooms(2);
    registry_received = 2;
    feed("{\"id\":2,\"type\":\"result\",\"success\":false,\"error\":{\"code\":\"unauthorized\"}}", entities);
    assert(!live_sources_ready() && !live_xiaomi_source(0)[0]);
    assert(registry_command == 3 && !live_room(0)[0] && live_ready());
    feed("{\"id\":1,\"type\":\"event\",\"event\":{\"r\":[\"switch.fixture\"]}}", entities);
    assert(retire_error);
    const dawan_jobs failed_connection = {.poll = transport_lost};
    const dawan_streaming_host stream = {.base.base.jobs = &failed_connection};
    retire_error = 0;
    phase = LIVE;
    ready = 1;
    assert(live_tick(&stream, "https://ha.example.test", "synthetic.value.here", entities, 2, 100, 0) == LIVE_FALLBACK);
    assert(!live_active() && !live_ready());
    // A get_states result split across reads, with a 64-bit WebSocket length.
    static ha_entity catalog[HA_ENTITY_LIMIT];
    catalog_target = catalog;
    phase = SUB_WAIT;
    char *json = (char *)incoming + 10;
    unsigned used = sprintf(json, "{\"id\":1,\"type\":\"result\",\"success\":true,\"result\":[");
    for (unsigned i = 0; i < 400; ++i)
        used += sprintf(json + used, "%s{\"entity_id\":\"light.room_%u\",\"state\":\"off\",\"attributes\":{\"extra\":\"%0120u\"}}",
                        i ? "," : "", i, i);
    used += sprintf(json + used, "]}");
    assert(used > 65535);
    incoming[0] = 0x81;
    incoming[1] = 127;
    for (unsigned i = 0; i < 4; ++i) incoming[9-i] = used >> (8*i);
    received = used + 9;
    parse(&stream, 10, NULL, 0);
    assert(!catalog_complete && phase == SUB_WAIT);
    ++received;
    parse(&stream, 11, NULL, 0);
    unsigned parsed;
    int limited;
    assert(phase == END_FRAME && live_catalog_result(&parsed, &limited));
    assert(!limited && parsed == 400 && !strcmp(catalog[399].id, "light.room_399"));
    return 0;
}

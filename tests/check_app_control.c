#include <assert.h>
#include <string.h>
#include "app.c"

static connection_store saved_test;
static unsigned submissions;
static unsigned get_status;
static const char *get_body;
static const char *method;
static const char *route;
static const char *payload;
static unsigned request_kind = DAWAN_HTTP;

static int32_t accept_request(uint64_t instance, const dawan_job *request) {
    if (request->kind == DAWAN_SECRET_GET || request->kind == DAWAN_SECRET_PUT) {
        assert(!strcmp(request->key, "ha_test_logins"));
        if (request->kind == DAWAN_SECRET_PUT) {
            assert(request->bytes == sizeof(saved_test));
            memcpy(&saved_test, request->body, sizeof(saved_test));
        }
        return DAWAN_OK;
    }
    assert(request->kind == request_kind && request->generation == instance);
    if (request_kind == DAWAN_HTTP) {
        assert(!strcmp(request->method, method));
        assert(!strcmp(request->url, route));
    } else {
        assert(!strcmp(request->key, "ha_test_stars"));
    }
    if (payload) {
        assert(request->bytes == strlen(payload));
        assert(!memcmp(request->body, payload, request->bytes));
    } else {
        assert(request->bytes == 0);
    }
    ++submissions;
    return DAWAN_OK;
}

static int32_t dispatch_result(uint64_t instance, dawan_result *result, uint8_t *buffer, uint32_t capacity) {
    result->generation = instance;
    result->id = job_id;
    result->kind = DAWAN_DONE;
    result->result = DAWAN_OK;
    result->status = get_status;
    if (active == LOAD_PROFILES || active == VERIFY_PROFILES || active == WRITE_PROFILES) {
        result->bytes = active == WRITE_PROFILES ? 0 : sizeof(saved_test);
        memcpy(buffer, &saved_test, result->bytes);
        return DAWAN_OK;
    }
    result->bytes = (uint32_t)strlen(get_body);
    assert(result->bytes < capacity);
    memcpy(buffer, get_body, result->bytes);
    return DAWAN_OK;
}

static void verify_parameter(const dawan_streaming_host *stream, const char *old_state, const char *new_state,
                             unsigned view, unsigned pick, const char *read_route, const char *service_route,
                             const char *service_payload) {
    const dawan_app_host *host = &stream->base.base;
    assert(ha_read_entity((const uint8_t *)old_state, strlen(old_state), &entities[0]));
    unsigned previous = submissions;
    handle(stream, ENTITY_BASE);
    if (view) handle(stream, view);
    if (pick) handle(stream, pick);
    handle(stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START && submissions == previous);
    method = "GET";
    route = read_route;
    payload = NULL;
    submit(host);
    get_body = old_state;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = service_route;
    payload = service_payload;
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = read_route;
    payload = NULL;
    submit(host);
    get_body = new_state;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == previous + 3);
    handle(stream, DISMISS_RESULT);
}

int main(void) {
    const dawan_jobs jobs = {.submit = accept_request, .poll = dispatch_result};
    const dawan_streaming_host stream = {.base.base.jobs = &jobs};
    const dawan_app_host *host = &stream.base.base;
    copy(endpoint, "https://home.example.test:8123");
    copy(authorization, "Bearer synthetic.value.here");
    page = DASHBOARD;
    active = IDLE;
    next = IDLE;
    online = 1;
    count = 1;
    selected = -1;
    now = 1000;
    refresh_at = 6000;
    copy(entities[0].id, "input_boolean.fixture");
    copy(entities[0].state, "off");
    handle(&stream, ENTITY_BASE);
    assert(selected == 0 && requested_on && next == IDLE);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/input_boolean/turn_on";
    payload = "{\"entity_id\":\"input_boolean.fixture\"}";
    submit(host);
    assert(active == SET_STATE);
    get_status = 200;
    get_body = "[]";
    poll(host);
    assert(next == VERIFY_STATE && !strcmp(entities[0].state, "off"));
    method = "GET";
    route = "https://home.example.test:8123/api/states/input_boolean.fixture";
    payload = NULL;
    submit(host);
    get_body = "{\"entity_id\":\"input_boolean.fixture\",\"state\":\"on\"}";
    poll(host);
    assert(selected == -1 && submissions == 2 && !strcmp(entities[0].state, "on"));
    assert(!strcmp(notice, "控制状态已核对。"));
    assert(feedback == CONTROL_VERIFIED);
    handle(&stream, DISMISS_RESULT);
    assert(feedback == CONTROL_NONE);
    assert(control_note_until == now + 20000);
    node_count = 0;
    render_dashboard();
    int card_found = 0;
    for (unsigned i = 0; i < node_count; ++i) {
        const dawan_ui_node *n = &nodes[i];
        assert(n->x >= 0 && n->y >= 0 && n->x + n->width <= 800 && n->y + n->height <= 480);
        if (n->kind == DAWAN_BOX && n->x == 16 && n->y == 148 && n->width == 248 && n->height == 122) card_found = 1;
    }
    assert(card_found);

    node_count = 0;
    button(412, 367, 264, 48, 21, "确认", CONFIRM_CONTROL, BUTTON_PRIMARY);
    button(124, 194, 123, 44, 20, "降温", 0, BUTTON_DISABLED);
    assert(node_count == 4 && nodes[1].align == 1 && nodes[3].align == 1);
    assert(nodes[0].kind == DAWAN_BOX && nodes[0].background == 0x38bdf8 && (nodes[0].flags & DAWAN_CLICKABLE));
    assert(nodes[1].kind == DAWAN_LABEL && !nodes[1].action && nodes[1].y > nodes[0].y);
    assert(nodes[2].background == 0x141b22 && !nodes[2].action && !(nodes[2].flags & DAWAN_CLICKABLE));

    copy(entities[0].name, "Fixture Relay");
    copy(query, "RELAY");
    assert(rendered_count() == 1);
    handle(&stream, SEARCH);
    assert(search_editor);
    node_count = 0;
    render_dashboard();
    int result_found = 0;
    for (unsigned i = 0; i < node_count; ++i) {
        const dawan_ui_node *n = &nodes[i];
        assert(n->x >= 0 && n->y >= 0 && n->x + n->width <= 800 && n->y + n->height <= 480);
        if (n->action == ENTITY_BASE) result_found = 1;
    }
    assert(result_found);
    handle(&stream, ENTITY_BASE);
    assert(selected == 0 && !search_editor);
    handle(&stream, CANCEL_CONTROL);
    category = 1;
    assert(rendered_count() == 0);
    category = 6;
    assert(rendered_count() == 1);
    favorites_only = 1;
    assert(rendered_count() == 0);
    copy(favorite_ids[favorite_count++], entities[0].id);
    assert(rendered_count() == 1);
    size_t stored = encode_favorites();
    uint8_t record[sizeof(favorite_record)];
    memcpy(record, favorite_record, stored);
    assert(decode_favorites(record, stored));
    assert(favorite_count == 1 && !strcmp(favorite_ids[0], "input_boolean.fixture"));
    assert(!decode_favorites(record, stored - 1));
    assert(favorite_count == 0);
    copy(endpoint, "https://other.example.test");
    assert(!decode_favorites(record, stored));

    const char light[] = "{\"entity_id\":\"light.fixture\",\"state\":\"on\","
                         "\"attributes\":{\"supported_color_modes\":[\"brightness\"],\"brightness\":128}}";
    assert(ha_read_entity((const uint8_t *)light, sizeof(light) - 1, &entities[0]));
    assert(entities[0].dimmable && entities[0].brightness == 128);
    const char onoff_light[] = "{\"entity_id\":\"light.fixture\",\"state\":\"on\","
                               "\"attributes\":{\"supported_color_modes\":[\"onoff\"]}}";
    ha_entity simple_light;
    assert(ha_read_entity((const uint8_t *)onoff_light, sizeof(onoff_light) - 1, &simple_light));
    assert(!simple_light.dimmable && simple_light.brightness == -1);
    copy(endpoint, "https://home.example.test:8123");
    favorites_only = 0;
    category = 0;
    query[0] = 0;
    handle(&stream, ENTITY_BASE);
    handle(&stream, LEVEL_BASE + 1);
    assert(requested_level == 50);
    handle(&stream, CONFIRM_CONTROL);
    method = "POST";
    route = "https://home.example.test:8123/api/services/light/turn_on";
    payload = "{\"entity_id\":\"light.fixture\",\"brightness_pct\":50}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/light.fixture";
    payload = NULL;
    submit(host);
    get_body = light;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 4);
    handle(&stream, DISMISS_RESULT);

    const char fan[] = "{\"entity_id\":\"fan.fixture\",\"state\":\"on\","
                       "\"attributes\":{\"supported_features\":51,\"percentage_step\":33.333333333,\"percentage\":33,\"oscillating\":false}}";
    const char fast_fan[] = "{\"entity_id\":\"fan.fixture\",\"state\":\"on\","
                            "\"attributes\":{\"supported_features\":51,\"percentage_step\":33.333333333,\"percentage\":66,\"oscillating\":false}}";
    const char swing_fan[] = "{\"entity_id\":\"fan.fixture\",\"state\":\"on\","
                             "\"attributes\":{\"supported_features\":51,\"percentage_step\":33.333333333,\"percentage\":66,\"oscillating\":true}}";
    assert(ha_read_entity((const uint8_t *)fan, sizeof(fan) - 1, &entities[0]));
    unsigned levels[4];
    assert(ha_fan_speeds(&entities[0], levels) == 3 && levels[0] == 33 && levels[1] == 66 && levels[2] == 100);
    assert(entities[0].oscillating == 0 && entities[0].fan_percentage == 33);
    handle(&stream, ENTITY_BASE);
    handle(&stream, LEVEL_BASE + 1);
    assert(requested_level == 66 && requested_oscillation == -1);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START);
    method = "GET";
    route = "https://home.example.test:8123/api/states/fan.fixture";
    payload = NULL;
    submit(host);
    get_body = fan;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/fan/set_percentage";
    payload = "{\"entity_id\":\"fan.fixture\",\"percentage\":66}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/fan.fixture";
    payload = NULL;
    submit(host);
    get_body = fast_fan;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 7);
    handle(&stream, DISMISS_RESULT);

    handle(&stream, ENTITY_BASE);
    handle(&stream, OSCILLATION);
    assert(requested_oscillation == 1 && requested_level == 0);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START);
    submit(host);
    get_body = fast_fan;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/fan/oscillate";
    payload = "{\"entity_id\":\"fan.fixture\",\"oscillating\":true}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/fan.fixture";
    payload = NULL;
    submit(host);
    get_body = swing_fan;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 10);
    handle(&stream, DISMISS_RESULT);

    const char scene_unset[] = "{\"entity_id\":\"scene.fixture\",\"state\":\"unknown\"}";
    const char scene_logged[] = "{\"entity_id\":\"scene.fixture\",\"state\":\"2026-01-01T10:01:02.123456+00:00\"}";
    assert(ha_read_entity((const uint8_t *)scene_unset, sizeof(scene_unset) - 1, &entities[0]));
    handle(&stream, ENTITY_BASE);
    assert(selected == -1 && next == IDLE);
    favorites_only = favorites_ready = 1;
    handle(&stream, ENTITY_BASE);
    assert(selected == -1 && next == IDLE);
    copy(favorite_ids[favorite_count++], entities[0].id);
    handle(&stream, ENTITY_BASE);
    assert(selected == 0 && requested_scene && next == IDLE);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START);
    method = "GET";
    route = "https://home.example.test:8123/api/states/scene.fixture";
    payload = NULL;
    submit(host);
    get_body = scene_unset;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/scene/turn_on";
    payload = "{\"entity_id\":\"scene.fixture\"}";
    submit(host);
    get_body = "[]";
    poll(host);
    assert(next == VERIFY_STATE);
    method = "GET";
    route = "https://home.example.test:8123/api/states/scene.fixture";
    payload = NULL;
    submit(host);
    get_body = scene_logged;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 13);
    handle(&stream, DISMISS_RESULT);

    handle(&stream, ENTITY_BASE);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = "{\"entity_id\":\"scene.fixture\",\"state\":\"unavailable\"}";
    poll(host);
    assert(feedback == CONTROL_UNKNOWN && next == IDLE && submissions == 14);
    handle(&stream, DISMISS_RESULT);

    online = 1;
    failures = 0;
    refresh_at = now + 5000;
    favorites_only = 0;
    const char color_before[] = "{\"entity_id\":\"light.color_fixture\",\"state\":\"on\","
        "\"attributes\":{\"supported_color_modes\":[\"color_temp\",\"rgb\"],"
        "\"min_color_temp_kelvin\":2700,\"max_color_temp_kelvin\":6500,\"rgb_color\":[10,100,10]}}";
    const char warm[] = "{\"entity_id\":\"light.color_fixture\",\"state\":\"on\","
        "\"attributes\":{\"supported_color_modes\":[\"color_temp\",\"rgb\"],"
        "\"min_color_temp_kelvin\":2700,\"max_color_temp_kelvin\":6500,\"color_temp_kelvin\":2700}}";
    const char red[] = "{\"entity_id\":\"light.color_fixture\",\"state\":\"on\","
        "\"attributes\":{\"supported_color_modes\":[\"color_temp\",\"rgb\"],"
        "\"min_color_temp_kelvin\":2700,\"max_color_temp_kelvin\":6500,\"rgb_color\":[255,0,0]}}";
    assert(ha_read_entity((const uint8_t *)color_before, sizeof(color_before) - 1, &entities[0]));
    assert(entities[0].supports_rgb && entities[0].min_kelvin == 2700 && entities[0].max_kelvin == 6500);
    handle(&stream, ENTITY_BASE);
    handle(&stream, LIGHT_SETTING);
    handle(&stream, LEVEL_BASE);
    assert(light_setting == LIGHT_KELVIN && requested_kelvin == 2700);
    handle(&stream, CONFIRM_CONTROL);
    method = "GET";
    route = "https://home.example.test:8123/api/states/light.color_fixture";
    payload = NULL;
    submit(host);
    get_body = color_before;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/light/turn_on";
    payload = "{\"entity_id\":\"light.color_fixture\",\"color_temp_kelvin\":2700}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/light.color_fixture";
    payload = NULL;
    submit(host);
    get_body = warm;
    poll(host);
    assert(feedback == CONTROL_VERIFIED);
    handle(&stream, DISMISS_RESULT);

    handle(&stream, ENTITY_BASE);
    handle(&stream, LIGHT_SETTING);
    handle(&stream, LIGHT_SETTING);
    handle(&stream, LEVEL_BASE);
    assert(light_setting == LIGHT_COLOR && requested_color == 1);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = warm;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/light/turn_on";
    payload = "{\"entity_id\":\"light.color_fixture\",\"rgb_color\":[255,0,0]}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/light.color_fixture";
    payload = NULL;
    submit(host);
    get_body = red;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 20);
    handle(&stream, DISMISS_RESULT);

    const char garage[] = "{\"entity_id\":\"cover.fixture\",\"state\":\"closed\","
        "\"attributes\":{\"device_class\":\"garage\",\"supported_features\":15,\"current_position\":0}}";
    const char curtain[] = "{\"entity_id\":\"cover.fixture\",\"state\":\"closed\","
        "\"attributes\":{\"device_class\":\"curtain\",\"supported_features\":15,\"current_position\":0}}";
    const char moving[] = "{\"entity_id\":\"cover.fixture\",\"state\":\"opening\","
        "\"attributes\":{\"device_class\":\"curtain\",\"supported_features\":15,\"current_position\":20}}";
    const char stopped[] = "{\"entity_id\":\"cover.fixture\",\"state\":\"open\","
        "\"attributes\":{\"device_class\":\"curtain\",\"supported_features\":15,\"current_position\":20}}";
    assert(!ha_read_entity((const uint8_t *)garage, sizeof(garage) - 1, &entities[0]));
    assert(ha_read_entity((const uint8_t *)curtain, sizeof(curtain) - 1, &entities[0]));
    handle(&stream, ENTITY_BASE);
    assert(cover_command == 0);
    handle(&stream, COVER_STOP);
    assert(cover_command == 0);
    handle(&stream, LEVEL_BASE + 1);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START);
    method = "GET";
    route = "https://home.example.test:8123/api/states/cover.fixture";
    payload = NULL;
    submit(host);
    get_body = curtain;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/cover/set_cover_position";
    payload = "{\"entity_id\":\"cover.fixture\",\"position\":50}";
    submit(host);
    get_body = "[]";
    poll(host);
    assert(next == VERIFY_STATE && submissions == 22);
    submit(host);
    assert(submissions == 22 && active == IDLE);
    now += 1000;
    method = "GET";
    route = "https://home.example.test:8123/api/states/cover.fixture";
    payload = NULL;
    submit(host);
    get_body = moving;
    poll(host);
    assert(next == VERIFY_STATE && feedback == CONTROL_PENDING);
    handle(&stream, COVER_STOP_WHILE_MOVING);
    assert(next == IDLE && active == IDLE && cover_command == HA_COVER_STOP);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = moving;
    poll(host);
    method = "POST";
    route = "https://home.example.test:8123/api/services/cover/stop_cover";
    payload = "{\"entity_id\":\"cover.fixture\"}";
    submit(host);
    get_body = "[]";
    poll(host);
    now += 1000;
    method = "GET";
    route = "https://home.example.test:8123/api/states/cover.fixture";
    payload = NULL;
    submit(host);
    get_body = stopped;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 26);
    handle(&stream, DISMISS_RESULT);

    const char climate[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":1,\"hvac_modes\":[\"off\",\"cool\",\"fan_only\"],"
        "\"current_temperature\":23.4,\"temperature\":24,\"min_temp\":16,\"max_temp\":30,\"target_temp_step\":0.5}}";
    const char climate_updated[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":1,\"hvac_modes\":[\"off\",\"cool\",\"fan_only\"],"
        "\"current_temperature\":23.4,\"temperature\":24.5,\"min_temp\":16,\"max_temp\":30,\"target_temp_step\":0.5}}";
    const char climate_off[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"off\","
        "\"attributes\":{\"supported_features\":1,\"hvac_modes\":[\"off\",\"cool\",\"fan_only\"],"
        "\"current_temperature\":23.4,\"temperature\":24.5,\"min_temp\":16,\"max_temp\":30,\"target_temp_step\":0.5}}";
    assert(ha_read_entity((const uint8_t *)climate, sizeof(climate) - 1, &entities[0]));
    assert(entities[0].climate_current == 2340 && entities[0].climate_step == 50);
    handle(&stream, ENTITY_BASE);
    handle(&stream, CLIMATE_MODE_BASE + 1);
    assert(climate_change == CLIMATE_NONE);
    handle(&stream, CLIMATE_UP);
    assert(climate_change == CLIMATE_TEMPERATURE && climate_value == 2450);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == READ_CONTROL_START);
    method = "GET";
    route = "https://home.example.test:8123/api/states/climate.fixture";
    payload = NULL;
    submit(host);
    get_body = climate;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/climate/set_temperature";
    payload = "{\"entity_id\":\"climate.fixture\",\"temperature\":24.50}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/climate.fixture";
    payload = NULL;
    submit(host);
    get_body = climate_updated;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 29);
    handle(&stream, DISMISS_RESULT);
    handle(&stream, ENTITY_BASE);
    handle(&stream, CLIMATE_MODE_BASE);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = climate_updated;
    poll(host);
    method = "POST";
    route = "https://home.example.test:8123/api/services/climate/set_hvac_mode";
    payload = "{\"entity_id\":\"climate.fixture\",\"hvac_mode\":\"off\"}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/climate.fixture";
    payload = NULL;
    submit(host);
    get_body = climate_off;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 32);
    handle(&stream, DISMISS_RESULT);

    const char climate_fan[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":8,\"hvac_modes\":[\"off\",\"cool\"],"
        "\"fan_modes\":[\"auto\",\"low\",\"medium\",\"high\",\"Quiet \\\"Night\\\"\"],\"fan_mode\":\"low\"}}";
    const char fan_reordered[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":8,\"fan_modes\":[\"Quiet \\\"Night\\\"\",\"low\"],\"fan_mode\":\"low\"}}";
    const char fan_updated[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":8,\"fan_modes\":[\"Quiet \\\"Night\\\"\",\"low\"],"
        "\"fan_mode\":\"Quiet \\\"Night\\\"\"}}";
    const char fan_removed[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"cool\","
        "\"attributes\":{\"supported_features\":8,\"fan_modes\":[\"low\"],\"fan_mode\":\"low\"}}";
    const char fan_delta[] = "{\"fan_mode\":\"medium\"}";
    const char fan_null[] = "{\"fan_mode\":null}";
    assert(ha_read_entity((const uint8_t *)climate_fan, sizeof(climate_fan) - 1, &entities[0]));
    assert(entities[0].climate_fan_count == 5);
    assert(ha_update_climate_readings(&entities[0], (const uint8_t *)fan_delta, sizeof(fan_delta) - 1));
    assert(same(entities[0].climate_fan, "\"medium\""));
    assert(ha_update_climate_readings(&entities[0], (const uint8_t *)fan_null, sizeof(fan_null) - 1));
    assert(!entities[0].climate_fan[0] && !ha_update_climate_readings(&entities[0], (const uint8_t *)fan_null, sizeof(fan_null) - 1));
    handle(&stream, ENTITY_BASE);
    handle(&stream, CLIMATE_FAN_OPEN);
    handle(&stream, CLIMATE_FAN_BASE + 4);
    assert(climate_fan_open && climate_change == CLIMATE_NONE);
    handle(&stream, CLIMATE_FAN_NEXT);
    handle(&stream, CLIMATE_FAN_BASE + 4);
    assert(climate_change == CLIMATE_FAN && submissions == 32);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = fan_reordered;
    poll(host);
    assert(next == SET_STATE);
    method = "POST";
    route = "https://home.example.test:8123/api/services/climate/set_fan_mode";
    payload = "{\"entity_id\":\"climate.fixture\",\"fan_mode\":\"Quiet \\\"Night\\\"\"}";
    submit(host);
    get_body = "[]";
    poll(host);
    method = "GET";
    route = "https://home.example.test:8123/api/states/climate.fixture";
    payload = NULL;
    submit(host);
    get_body = fan_updated;
    poll(host);
    assert(feedback == CONTROL_VERIFIED && submissions == 35);
    handle(&stream, DISMISS_RESULT);

    handle(&stream, ENTITY_BASE);
    handle(&stream, CLIMATE_FAN_OPEN);
    handle(&stream, CLIMATE_FAN_BASE);
    handle(&stream, CONFIRM_CONTROL);
    submit(host);
    get_body = fan_removed;
    poll(host);
    assert(feedback == CONTROL_UNKNOWN && next == IDLE && submissions == 36);
    handle(&stream, DISMISS_RESULT);

    const char range[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"heat_cool\",\"attributes\":{"
        "\"supported_features\":2,\"min_temp\":5,\"max_temp\":30,\"target_temp_low\":19,"
        "\"target_temp_high\":23,\"target_temp_step\":0.5}}";
    const char range_new[] = "{\"entity_id\":\"climate.fixture\",\"state\":\"heat_cool\",\"attributes\":{"
        "\"supported_features\":2,\"min_temp\":5,\"max_temp\":30,\"target_temp_low\":19.5,"
        "\"target_temp_high\":23,\"target_temp_step\":0.5}}";
    verify_parameter(&stream, range, range_new, CLIMATE_RANGE_VIEW, RANGE_LOW_UP,
        "https://home.example.test:8123/api/states/climate.fixture",
        "https://home.example.test:8123/api/services/climate/set_temperature",
        "{\"entity_id\":\"climate.fixture\",\"target_temp_low\":19.50,\"target_temp_high\":23.00}");

    const char humidity[] = "{\"entity_id\":\"humidifier.fixture\",\"state\":\"on\",\"attributes\":{"
        "\"humidity\":50,\"min_humidity\":30,\"max_humidity\":70,\"target_humidity_step\":5}}";
    const char more_humidity[] = "{\"entity_id\":\"humidifier.fixture\",\"state\":\"on\",\"attributes\":{"
        "\"humidity\":55,\"min_humidity\":30,\"max_humidity\":70,\"target_humidity_step\":5}}";
    verify_parameter(&stream, humidity, more_humidity, 0, HUMIDITY_UP,
        "https://home.example.test:8123/api/states/humidifier.fixture",
        "https://home.example.test:8123/api/services/humidifier/set_humidity",
        "{\"entity_id\":\"humidifier.fixture\",\"humidity\":55}");

    const char vacuum[] = "{\"entity_id\":\"vacuum.fixture\",\"state\":\"docked\",\"attributes\":{\"supported_features\":8196}}";
    const char vacuum_running[] = "{\"entity_id\":\"vacuum.fixture\",\"state\":\"cleaning\",\"attributes\":{\"supported_features\":8196}}";
    verify_parameter(&stream, vacuum, vacuum_running, 0, VACUUM_BASE,
        "https://home.example.test:8123/api/states/vacuum.fixture",
        "https://home.example.test:8123/api/services/vacuum/start",
        "{\"entity_id\":\"vacuum.fixture\"}");

    favorites_ready = favorites_only = 1;
    favorite_count = 1;
    copy(favorite_ids[0], "script.fixture");
    const char script[] = "{\"entity_id\":\"script.fixture\",\"state\":\"off\"}";
    const char script_started[] = "{\"entity_id\":\"script.fixture\",\"state\":\"off\","
        "\"attributes\":{\"last_triggered\":\"2026-01-01T01:02:03+00:00\"}}";
    verify_parameter(&stream, script, script_started, 0, 0,
        "https://home.example.test:8123/api/states/script.fixture",
        "https://home.example.test:8123/api/services/script/turn_on",
        "{\"entity_id\":\"script.fixture\"}");
    assert(submissions == 48);
    favorites_only = 0;
    refresh_preference = 2;
    home_favorites = 1;
    hidden_count = 1;
    copy(hidden_ids[0], "sensor.hidden");
    stored = encode_favorites();
    memcpy(record, favorite_record, stored);
    assert(decode_favorites(record, stored));
    assert(refresh_preference == 2 && home_favorites == 1 && hidden_index("sensor.hidden") == 0);
    const char old_record[] = "BWS1\nhttps://home.example.test:8123\nlight.old\n";
    assert(decode_favorites((const uint8_t *)old_record, sizeof(old_record) - 1));
    assert(favorite_index("light.old") == 0 && hidden_count == 0 && refresh_preference == 0);

    offline("Fixture offline");
    node_count = 0;
    render_dashboard();
    for (unsigned i = 0; i < node_count; ++i) assert(nodes[i].action != ENTITY_BASE);
    handle(&stream, ENTITY_BASE);
    handle(&stream, CONFIRM_CONTROL);
    assert(selected == -1 && next == IDLE);
    assert(failures == 1 && refresh_at == now + 2000);

    copy(endpoint, "http://10.0.0.7:8123");
    copy(authorization + 7, "abcdefghijk.synthetic.valueexample");
    page = SETUP;
    unsigned before = submissions;
    handle(&stream, CONNECT);
    assert(http_confirm && !http_session && next == IDLE && submissions == before);
    handle(&stream, DETAIL_BACK);
    assert(!http_confirm && !http_session && next == IDLE && submissions == before);
    handle(&stream, CONNECT);
    handle(&stream, CONFIRM_HTTP);
    assert(!http_confirm && http_session && next == READ_LIST && submissions == before);
    route = "http://10.0.0.7:8123/api/states";
    method = "GET";
    payload = NULL;
    submit(host);
    get_status = 401;
    get_body = "{}";
    poll(host);
    assert(page == SETUP && !online && !authorization[7] && next == IDLE);
    assert(submissions == before + 1);

    copy(endpoint, "https://home.example.test:8123");
    copy(authorization, "Bearer synthetic.value.here");
    page = DASHBOARD;
    http_session = save_endpoint = 0;
    home_options = favorites_ready = online = 1;
    favorites_key = "ha_test_stars";
    get_status = 200;
    const char *const snapshots[] = {
        "BWS2\nhttps://home.example.test:8123\n10\n",
        "BWS2\nhttps://home.example.test:8123\n20\n",
        "BWS2\nhttps://home.example.test:8123\n00\n"
    };
    for (unsigned i = 0; i < sizeof(snapshots) / sizeof(*snapshots); ++i) {
        handle(&stream, REFRESH_INTERVAL);
        assert(next == SAVE_FAVORITES && refresh_at == now + refresh_ms[(i + 1) % 3]);
        handle(&stream, REFRESH_INTERVAL);
        assert(refresh_preference == (i + 1) % 3);
        request_kind = DAWAN_KV_PUT;
        payload = snapshots[i];
        submit(host);
        get_body = "";
        poll(host);
        assert(next == VERIFY_FAVORITES);
        request_kind = DAWAN_KV_GET;
        payload = NULL;
        submit(host);
        get_body = snapshots[i];
        poll(host);
        assert(next == IDLE && !strcmp(notice, "首页设置已保存。"));
    }

    handle(&stream, DETAIL_BACK);
    request_kind = DAWAN_HTTP;
    const char relay[] = "{\"entity_id\":\"input_boolean.fixture\",\"state\":\"off\"}";
    assert(ha_read_entity((const uint8_t *)relay, sizeof(relay) - 1, &entities[0]));
    count = 1;
    before = submissions;
    handle(&stream, ENTITY_BASE);
    handle(&stream, CONFIRM_CONTROL);
    assert(next == SET_STATE);
    route = "https://home.example.test:8123/api/services/input_boolean/turn_on";
    method = "POST";
    payload = "{\"entity_id\":\"input_boolean.fixture\"}";
    submit(host);
    get_status = 504;
    get_body = "";
    poll(host);
    assert(!online && selected == -1 && feedback == CONTROL_UNKNOWN && next == READ_LIST);
    route = "https://home.example.test:8123/api/states";
    method = "GET";
    payload = NULL;
    submit(host);
    get_status = 200;
    get_body = "[{\"entity_id\":\"input_boolean.fixture\",\"state\":\"on\"}]";
    poll(host);
    assert(online && next == IDLE && feedback == CONTROL_UNKNOWN && submissions == before + 2);
    assert(!strcmp(entities[0].state, "on"));
    all_devices();
    feedback = CONTROL_NONE;
    copy(authorization, "Bearer synthetic.value.here");
    handle(&stream, SHOW_FAVORITES);
    handle(&stream, SEARCH);
    assert(search_editor && !favorites_only);
    handle(&stream, NEXT_CATEGORY);
    handle(&stream, SEARCH_DONE);
    assert(!search_editor && category);
    handle(&stream, RETURN_HOME);
    assert(page == DASHBOARD && online && !category && !query[0]);
    handle(&stream, XIAOMI);
    assert(xiaomi_only && rendered_count() == 0);
    handle(&stream, TYPE_MENU);
    assert(type_menu);
    handle(&stream, TYPE_BASE + 1);
    assert(!type_menu && category == 1 && xiaomi_only);
    handle(&stream, RETURN_HOME);
    assert(!xiaomi_only && !category && rendered_count() == 1);
    node_count = 0;
    render_dashboard();
    assert(node_count < DAWAN_UI_LIMIT);
    handle(&stream, DETAIL_BASE);
    assert(detail == 0 && selected < 0);
    handle(&stream, DETAIL_BACK);
    handle(&stream, NEXT_ROOM);
    assert(room_browser);
    handle(&stream, ROOM_UNKNOWN);
    assert(unknown_room && !room_browser);
    handle(&stream, RETURN_HOME);
    handle(&stream, HOME_OPTIONS);
    handle(&stream, SETTINGS);
    assert(connection_prompt && !settings_pending && page == DASHBOARD);
    handle(&stream, RETURN_HOME);
    assert(!connection_prompt && online && !unknown_room && !room_browser);
    assert(!strcmp(authorization, "Bearer synthetic.value.here"));
    secret_key = "ha_test_logins";
    session_stars = "ha_test_stars";
    favorites_ready = 0;
    for (unsigned slot = 0; slot < 2; ++slot) {
        copy(endpoint, slot ? "https://b.example.test" : "https://a.example.test");
        copy(authorization, slot ? "Bearer synthetic.second.abcdefghijklmnop" :
                                   "Bearer synthetic.first.abcdefghijklmnop");
        profile_menu = 1;
        handle(&stream, SAVE_A + slot);
        assert(next == IDLE && profile_action);
        handle(&stream, PROFILE_CONFIRM);
        assert(next == WRITE_PROFILES);
        submit(host);
        poll(host);
        assert(next == VERIFY_PROFILES);
        submit(host);
        poll(host);
        assert(valid_profiles(&profiles) && profiles.automatic == slot + 1);
    }
    wipe(&profiles, sizeof(profiles));
    next = LOAD_PROFILES;
    submit(host);
    poll(host);
    assert(current_slot == 2 && !strcmp(endpoint, "https://b.example.test"));
    assert(!strcmp(authorization, "Bearer synthetic.second.abcdefghijklmnop"));
    assert(!strcmp(favorites_key, "ha_test_b") && next == READ_LIST);
    next = IDLE;
    profile_menu = 1;
    handle(&stream, USE_A);
    assert(current_slot == 1 && !strcmp(endpoint, "https://a.example.test"));
    assert(!strcmp(authorization, "Bearer synthetic.first.abcdefghijklmnop"));
    publish_catalog(0, 0);
    assert(next == WRITE_PROFILES);
    submit(host);
    poll(host);
    submit(host);
    poll(host);
    assert(profiles.automatic == 1 && next == LOAD_FAVORITES);
    next = IDLE;
    profile_menu = 1;
    handle(&stream, REMOVE_A);
    handle(&stream, PROFILE_CONFIRM);
    submit(host);
    poll(host);
    submit(host);
    poll(host);
    assert(!saved_test.automatic && !saved_test.slots[0].token[0] && saved_test.slots[1].token[0]);
    saved_test.automatic = 3;
    assert(!valid_profiles(&saved_test));
    http_session = 1;
    handle(&stream, SAVE_A);
    handle(&stream, PROFILE_CONFIRM);
    assert(next == IDLE);
    return 0;
}

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ha.h"

static int read_entity(const char *json, ha_entity *entity) {
    return ha_read_entity((const uint8_t *)json, strlen(json), entity);
}

int main(void) {
    ha_entity entity;
    assert(ha_http_endpoint_valid("http://10.0.0.7:8123"));
    assert(ha_http_endpoint_valid("http://172.16.0.1"));
    assert(!ha_http_endpoint_valid("http://172.32.0.1"));
    assert(!ha_http_endpoint_valid("http://10.0.0.7:"));
    assert(!ha_http_endpoint_valid("http://10.0.0.7:8123/"));
    assert(!ha_http_endpoint_valid("http://10.00.0.7:8123"));
    assert(!ha_http_endpoint_valid("http://user@10.0.0.7"));
    assert(ha_endpoint_valid("https://home.example.test:8123"));
    assert(!ha_endpoint_valid("http://10.0.0.7"));

    assert(read_entity("{\"entity_id\":\"climate.fixture\",\"state\":\"heat_cool\",\"attributes\":{"
                       "\"supported_features\":2,\"min_temp\":5,\"max_temp\":30,\"target_temp_low\":19,"
                       "\"target_temp_high\":23,\"target_temp_step\":0.5}}", &entity));
    assert(ha_climate_range_available(&entity));
    assert(!ha_climate_temperature_available(&entity));
    assert(entity.climate_low == 1900 && entity.climate_high == 2300 && entity.climate_step == 50);
    const char delta[] = "{\"target_temp_high\":24.5}";
    assert(ha_update_climate_readings(&entity, (const uint8_t *)delta, sizeof(delta) - 1));
    assert(entity.climate_low == 1900 && entity.climate_high == 2450);

    assert(read_entity("{\"entity_id\":\"script.fixture\",\"state\":\"off\","
                       "\"attributes\":{\"last_triggered\":\"2026-01-01T01:02:03+00:00\"}}", &entity));
    assert(ha_is_script(&entity) && !strcmp(ha_service(&entity), "script") && entity.triggered[0]);
    assert(read_entity("{\"entity_id\":\"script.fixture\",\"state\":\"on\"}", &entity));
    assert(!ha_service(&entity));
    assert(read_entity("{\"entity_id\":\"humidifier.fixture\",\"state\":\"on\",\"attributes\":{"
                       "\"humidity\":50,\"min_humidity\":30,\"max_humidity\":70,\"target_humidity_step\":5}}", &entity));
    assert(ha_is_humidifier(&entity) && entity.humidity_target == 50 && entity.humidity_step == 5);
    assert(read_entity("{\"entity_id\":\"vacuum.fixture\",\"state\":\"docked\","
                       "\"attributes\":{\"supported_features\":8196}}", &entity));
    assert(ha_is_vacuum(&entity) && (entity.vacuum_features & HA_VACUUM_START));
    assert(!(entity.vacuum_features & HA_VACUUM_RETURN));

    assert(read_entity("{\"entity_id\":\"sensor.fixture\",\"state\":\"24\","
                       "\"last_updated\":\"2026-01-01T01:02:03+00:00\","
                       "\"attributes\":{\"device_class\":\"temperature\",\"unit_of_measurement\":\"°C\"}}", &entity));
    assert(!strcmp(entity.unit, "°C") && !strcmp(entity.device_class, "temperature") && entity.last_updated[0]);
    assert(!read_entity("{\"entity_id\":\"lock.fixture\",\"state\":\"locked\"}", &entity));
    assert(!read_entity("{\"entity_id\":\"cover.fixture\",\"state\":\"closed\","
                        "\"attributes\":{\"device_class\":\"garage\"}}", &entity));

    static ha_entity catalog[HA_ENTITY_LIMIT];
    unsigned count = 1;
    int limited = 1;
    assert(ha_read_entities((const uint8_t *)"[]", 2, catalog, &count, &limited));
    assert(count == 0 && !limited);
    assert(read_entity("{\"entity_id\":\"switch.fixture\",\"state\":\"unavailable\"}", &entity));
    assert(!ha_service(&entity));

    static char list[HA_ENTITY_LIMIT * 80] = "[";
    size_t used = 1;
    for (unsigned i = 0; i <= HA_ENTITY_LIMIT; ++i) {
        int written = snprintf(list + used, sizeof(list) - used,
                               "%s{\"entity_id\":\"%s.fixture_%u\",\"state\":\"24\"}", i ? "," : "",
                               i == HA_ENTITY_LIMIT ? "light" : "sensor", i);
        assert(written > 0 && (size_t)written < sizeof(list) - used);
        used += (size_t)written;
    }
    list[used++] = ']';
    assert(ha_read_entities((const uint8_t *)list, used, catalog, &count, &limited));
    assert(count == HA_ENTITY_LIMIT && limited);
    assert(!ha_is_sensor(&catalog[count - 1]));
    assert(!ha_read_entities((const uint8_t *)list, used - 1, catalog, &count, &limited));
    return 0;
}

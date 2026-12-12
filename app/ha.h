#ifndef BIGWM_HA_H
#define BIGWM_HA_H

#include <stddef.h>
#include <stdint.h>

enum { HA_ENDPOINT_SIZE = 192, HA_ENTITY_LIMIT = 512, HA_ENTITY_ID_SIZE = 96 };
enum { HA_COVER_OPEN = 1, HA_COVER_CLOSE = 2, HA_COVER_POSITION = 4, HA_COVER_STOP = 8 };
enum { HA_TEMP_UNKNOWN = INT16_MIN, HA_CLIMATE_MODE_COUNT = 7 };
enum { HA_CLIMATE_FAN_LIMIT = 12, HA_CLIMATE_FAN_SIZE = 32 };
enum { HA_VACUUM_START = 8192, HA_VACUUM_PAUSE = 4, HA_VACUUM_STOP = 8, HA_VACUUM_RETURN = 16 };
typedef struct {
    char id[HA_ENTITY_ID_SIZE];
    char name[82];
    char state[35];
    char last_updated[40], triggered[40], unit[16], device_class[24];
    uint8_t dimmable;
    uint8_t fan_speed_count;
    int8_t oscillating;
    int8_t fan_percentage;
    int16_t brightness;
    uint16_t min_kelvin, max_kelvin, kelvin;
    uint8_t supports_rgb;
    int32_t rgb;
    uint8_t cover_features;
    int8_t cover_position;
    uint8_t climate_modes, climate_unit, climate_temperature_features;
    int16_t climate_current, climate_target, climate_min, climate_max, climate_step;
    int16_t climate_low, climate_high;
    int8_t humidity_current, humidity_target, humidity_min, humidity_max, humidity_step;
    uint16_t vacuum_features;
    uint8_t climate_fan_count;
    char climate_fan[HA_CLIMATE_FAN_SIZE];
    char climate_fan_modes[HA_CLIMATE_FAN_LIMIT][HA_CLIMATE_FAN_SIZE];
} ha_entity;

int ha_endpoint_valid(const char *endpoint);
int ha_http_endpoint_valid(const char *endpoint);
int ha_token_valid(const char *token);
int ha_environment(const uint8_t *json, size_t size);
int ha_read_entities(const uint8_t *json, size_t size, ha_entity list[HA_ENTITY_LIMIT],
                     unsigned *count, int *limited);
int ha_read_entity(const uint8_t *json, size_t size, ha_entity *entity);
int ha_state_string(const uint8_t *json, size_t size, char *out, size_t capacity);
int ha_display_string(const uint8_t *json, size_t size, char *out, size_t capacity);
int ha_is_sensor(const ha_entity *entity);
int ha_is_scene(const ha_entity *entity);
int ha_is_script(const ha_entity *entity);
int ha_is_vacuum(const ha_entity *entity);
int ha_is_humidifier(const ha_entity *entity);
int ha_scene_logged(const ha_entity *entity);
int ha_is_cover(const ha_entity *entity);
int ha_cover_moving(const ha_entity *entity);
int ha_is_climate(const ha_entity *entity);
const char *ha_climate_mode(unsigned index);
int ha_climate_temperature_available(const ha_entity *entity);
int ha_climate_range_available(const ha_entity *entity);
void ha_climate_fan_name(const char *mode, char name[HA_CLIMATE_FAN_SIZE]);
int ha_update_climate_readings(ha_entity *entity, const uint8_t *json, size_t size);
unsigned ha_fan_speeds(const ha_entity *entity, unsigned levels[4]);
const char *ha_service(const ha_entity *entity);
uint32_t ha_refresh_delay(unsigned failures);

#endif

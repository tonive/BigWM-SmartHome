#ifndef BIGWM_LIVE_H
#define BIGWM_LIVE_H

#include "dawan_streaming.h"
#include "ha.h"

enum { LIVE_WAITING, LIVE_UPDATED, LIVE_STOPPED, LIVE_FALLBACK, LIVE_BLOCKED };
int live_catalog_start(const dawan_streaming_host *stream, const char *endpoint, uint64_t now,
                       uint64_t *job_id, ha_entity *target);
int live_catalog_result(unsigned *count, int *limited);
int live_start(const dawan_streaming_host *stream, const char *endpoint, uint64_t now, uint64_t *job_id);
int live_tick(const dawan_streaming_host *stream, const char *endpoint, const char *token,
              ha_entity *entities, unsigned count, uint64_t now, int stop);
int live_active(void);
int live_ready(void);
void live_clear(void);
void live_refresh_rooms(void);
void live_reset_rooms(unsigned entities);
const char *live_xiaomi_source(unsigned entity);
int live_sources_ready(void);
const char *live_room(unsigned entity);
const char *live_area_id(unsigned entity);
unsigned live_area_count(void);
const char *live_area_key(unsigned index);
const char *live_area_name(unsigned index);
int live_same_device(unsigned first, unsigned second);

#endif

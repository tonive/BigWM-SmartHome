#ifndef BIGWM_PAIR_H
#define BIGWM_PAIR_H

#include "dawan_streaming.h"
#include "ha.h"

enum { PAIR_TILE_COUNT = 264, PAIR_TOKEN_SIZE = 512 };
typedef struct { char endpoint[HA_ENDPOINT_SIZE], token[PAIR_TOKEN_SIZE]; } pair_config;

int pair_begin(const dawan_streaming_host *host);
void pair_cancel(void);
int pair_tick(const dawan_streaming_host *host, uint64_t now, uint64_t *job_id, pair_config *config);
int pair_show_frame(dawan_ui_node tiles[PAIR_TILE_COUNT]);
int pair_frame_ready(void);
void pair_clear(void);

#endif

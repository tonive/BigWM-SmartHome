#include "pair.h"
#include "dawan_lan.h"
#include "vendor/monocypher/monocypher.h"
#include <stddef.h>

enum stage { CLOSED, OPEN, RECEIVE, CLOSE };
static enum stage stage;
static uint64_t expected_id, next_poll;
static int cancel_requested, accepted;
static uint8_t private_key[32], public_key[32];
static char page_url[96];
static uint8_t result_bytes[sizeof(dawan_lan_message) + DAWAN_LAN_MESSAGE_MAX];
static pair_config pending_config;
static const uint8_t context[] = "BigWM Smart Home configuration v2";
static const char page[] = "<!doctype html><meta charset=utf-8><title>BigWM setup</title>"
    "<p>Run the BigWM setup tool on the computer connected to this device by USB.</p>";

static size_t text_size(const char *text, size_t limit) {
    size_t count = 0;
    while (count < limit && text[count]) ++count;
    return count;
}

void pair_clear(void) {
    stage = CLOSED;
    expected_id = next_poll = 0;
    accepted = cancel_requested = 0;
    crypto_wipe(private_key, sizeof(private_key));
    crypto_wipe(public_key, sizeof(public_key));
    crypto_wipe(page_url, sizeof(page_url));
    crypto_wipe(&pending_config, sizeof(pending_config));
    crypto_wipe(result_bytes, sizeof(result_bytes));
}

int pair_begin(const dawan_streaming_host *host) {
    pair_clear();
    if (!host->random_bytes ||
        host->random_bytes(host->base.base.ui.base.instance, private_key, sizeof(private_key)) != DAWAN_OK) {
        pair_clear();
        return 0;
    }
    crypto_x25519_public_key(public_key, private_key);
    stage = OPEN;
    return 1;
}

void pair_cancel(void) {
    cancel_requested = 1;
    accepted = 0;
    crypto_wipe(&pending_config, sizeof(pending_config));
    if (stage == RECEIVE && !expected_id) stage = CLOSE;
}

static int decrypt_config(const uint8_t *packet, unsigned size) {
    const unsigned overhead = 4 + 32 + 12 + 16;
    const unsigned payload = size >= overhead ? size - overhead : 0;
    uint8_t plaintext[HA_ENDPOINT_SIZE + PAIR_TOKEN_SIZE];
    if (payload < 34 || payload >= sizeof(plaintext) ||
        packet[0] != 'B' || packet[1] != 'W' || packet[2] != 'M' || packet[3] != '2') return 0;
    uint8_t shared[32], session_key[32], nonzero = 0;
    crypto_x25519(shared, private_key, packet + 4);
    for (unsigned i = 0; i < sizeof(shared); ++i) nonzero |= shared[i];
    if (!nonzero) { crypto_wipe(shared, sizeof(shared)); return 0; }

    crypto_blake2b_ctx hash;
    crypto_blake2b_init(&hash, sizeof(session_key));
    crypto_blake2b_update(&hash, context, sizeof(context) - 1);
    crypto_blake2b_update(&hash, shared, sizeof(shared));
    crypto_blake2b_update(&hash, packet + 4, 32);
    crypto_blake2b_update(&hash, public_key, sizeof(public_key));
    crypto_blake2b_final(&hash, session_key);
    crypto_aead_ctx aead;
    crypto_aead_init_ietf(&aead, session_key, packet + 36);
    int valid = crypto_aead_read(&aead, plaintext, packet + size - 16,
        context, sizeof(context) - 1, packet + 48, payload) == 0;
    crypto_wipe(shared, sizeof(shared));
    crypto_wipe(session_key, sizeof(session_key));
    crypto_wipe(&hash, sizeof(hash));
    crypto_wipe(&aead, sizeof(aead));

    unsigned separator = 0;
    if (valid) {
        while (separator < payload && plaintext[separator] != '\n' && plaintext[separator]) ++separator;
        unsigned rest = payload - separator;
        valid = separator > 0 && separator < payload && separator < sizeof(pending_config.endpoint) && plaintext[separator] == '\n' &&
                rest > 1 && rest <= sizeof(pending_config.token);
        if (valid) {
            for (unsigned i = 0; i < separator; ++i) pending_config.endpoint[i] = (char)plaintext[i];
            for (unsigned i = 0; i < rest - 1; ++i) {
                pending_config.token[i] = (char)plaintext[separator + i + 1];
                if (!pending_config.token[i]) valid = 0;
            }
            valid = valid && ha_endpoint_valid(pending_config.endpoint) && ha_token_valid(pending_config.token);
        }
    }
    crypto_wipe(plaintext, sizeof(plaintext));
    if (!valid) crypto_wipe(&pending_config, sizeof(pending_config));
    return valid;
}

static int finish(pair_config *output, int result) {
    if (result == 1) *output = pending_config;
    pair_clear();
    return result;
}

int pair_tick(const dawan_streaming_host *host, uint64_t now, uint64_t *job_id, pair_config *output) {
    const dawan_app_host *app = &host->base.base;
    uint64_t instance = app->ui.base.instance;
    if (stage == CLOSED) return -1;
    if (expected_id) {
        dawan_result result = {.size = sizeof(result)};
        int rc = app->jobs->poll(instance, &result, result_bytes, sizeof(result_bytes));
        if (rc == DAWAN_BUSY) return 0;
        if (rc != DAWAN_OK) return finish(output, -2);
        if (result.generation != instance || result.id != expected_id) {
            crypto_wipe(result_bytes, sizeof(result_bytes));
            return 0;
        }
        expected_id = 0;
        if (result.kind != DAWAN_DONE || result.bytes > sizeof(result_bytes)) return finish(output, -2);
        if (stage == OPEN) {
            if (result.result != DAWAN_OK) return finish(output, -1);
            if (result.bytes == sizeof(dawan_lan_endpoint)) {
                const char *url = (const char *)result_bytes + offsetof(dawan_lan_endpoint, page_url);
                size_t bytes = text_size(url, sizeof(page_url));
                if (bytes && bytes < sizeof(page_url)) {
                    for (size_t i = 0; i < bytes; ++i) page_url[i] = url[i];
                }
            }
            stage = !cancel_requested && page_url[0] ? RECEIVE : CLOSE;
        } else if (stage == RECEIVE) {
            if (result.result == DAWAN_LAN_EXPIRED) return finish(output, -1);
            if (!cancel_requested && result.result == DAWAN_OK && result.bytes >= sizeof(dawan_lan_message)) {
                dawan_lan_message message;
                const uint8_t *raw = result_bytes;
                uint8_t *dest = (uint8_t *)&message;
                for (size_t i = 0; i < sizeof(message); ++i) dest[i] = raw[i];
                accepted = message.kind == DAWAN_LAN_BINARY && message.bytes == result.bytes - sizeof(message) &&
                    decrypt_config(result_bytes + sizeof(message), message.bytes);
            }
            if (cancel_requested || accepted || (result.result != DAWAN_OK && result.result != DAWAN_BUSY)) stage = CLOSE;
            next_poll = now + 180;
        } else {
            int closed = result.result == DAWAN_OK || result.result == DAWAN_LAN_EXPIRED;
            return finish(output, closed ? accepted ? 1 : -1 : -2);
        }
        crypto_wipe(result_bytes, sizeof(result_bytes));
    }
    if (stage == OPEN && cancel_requested) return finish(output, -1);
    if (stage == RECEIVE && now < next_poll) return 0;
    dawan_job job = {
        .size = sizeof(job), .kind = stage == OPEN ? DAWAN_LAN_OPEN : stage == RECEIVE ? DAWAN_LAN_POLL : DAWAN_LAN_CLOSE,
        .timeout_ms = stage == OPEN ? 15000 : 1000, .response_limit = sizeof(result_bytes),
        .generation = instance, .id = *job_id + 1, .url = "", .method = "", .header_name = "", .header_value = "",
        .key = "", .body = stage == OPEN ? (const uint8_t *)page : NULL, .bytes = stage == OPEN ? sizeof(page) - 1 : 0
    };
    int rc = app->jobs->submit(instance, &job);
    if (rc == DAWAN_OK) expected_id = ++*job_id;
    else if (rc != DAWAN_BUSY) return finish(output, stage == OPEN ? -1 : -2);
    return 0;
}

int pair_frame_ready(void) { return stage == RECEIVE && page_url[0]; }

int pair_show_frame(dawan_ui_node tiles[PAIR_TILE_COUNT]) {
    if (!pair_frame_ready()) return 0;
    const size_t bytes = text_size(page_url, sizeof(page_url));
    const uint8_t prefix[] = "BWP1";
    for (unsigned i = 0; i < PAIR_TILE_COUNT / 2; ++i) {
        unsigned value = i < 4 ? prefix[i] : i == 4 ? bytes :
            i < 100 ? ((i - 5 < bytes) ? (uint8_t)page_url[i - 5] : 0) : public_key[i - 100];
        for (unsigned n = 0; n < 2; ++n) {
            unsigned index = i * 2 + n, digit = n ? value & 15u : value >> 4;
            tiles[index] = (dawan_ui_node){
                .size = sizeof(tiles[index]), .kind = DAWAN_BOX, .x = 23 + (index % 32) * 23,
                .y = 151 + (index / 32) * 26, .width = 18, .height = 18,
                .background = ((digit * 17u) << 16) | 0x00549f, .opacity = 255
            };
        }
    }
    return 1;
}

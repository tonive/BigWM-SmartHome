#include "dawan_services.h"
#include "ha.h"
#include "pair.h"
#include "live.h"

__attribute__((section(".dawan"), used, retain))
static const dawan_module_info module = {
    DAWAN_MODULE_MAGIC, sizeof(dawan_module_info), DAWAN_ABI_STREAMING, 3, {0}
};

enum page { STARTING, SETUP, PAIRING, DASHBOARD };
enum operation { IDLE, HOST_INFO, LOAD_ENDPOINT, SAVE_ENDPOINT, LOAD_FAVORITES, SAVE_FAVORITES,
                 VERIFY_FAVORITES, READ_LIST, SET_STATE, VERIFY_STATE };
enum action { EDIT_ENDPOINT = 1, EDIT_TOKEN, BACKSPACE, CLEAR, CONNECT, SETTINGS, REFRESH,
              PREVIOUS, NEXT, SHOW_FAVORITES, CONFIRM_CONTROL, CANCEL_CONTROL, PAIR_FROM_PC, PAIR_CANCEL,
              SEARCH, SEARCH_DONE, NEXT_CATEGORY,
              KEY_BASE = 50, ENTITY_BASE = 150, FAVORITE_BASE = 230 };
enum { VISIBLE_ROWS = 6 };

static const char keys[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:/_-";
static const char *const categories[] = {"All types", "Lights", "Switches", "Fans", "Sensors", "Binary sensors", "Test helpers"};
static const char *const domains[] = {"", "light.", "switch.", "fan.", "sensor.", "binary_sensor.", "input_boolean."};
static char endpoint[HA_ENDPOINT_SIZE], authorization[519];
static char query[64];
static char request_url[HA_ENDPOINT_SIZE + HA_ENTITY_ID_SIZE + 40], body[HA_ENTITY_ID_SIZE + 20];
static char favorite_ids[HA_ENTITY_LIMIT][HA_ENTITY_ID_SIZE];
static char favorite_record[HA_ENDPOINT_SIZE + HA_ENTITY_LIMIT * HA_ENTITY_ID_SIZE + 8];
static uint8_t response[65536];
static ha_entity entities[HA_ENTITY_LIMIT], staging[HA_ENTITY_LIMIT];
static dawan_ui_node nodes[PAIR_TILE_COUNT + 8];
static enum page page;
static enum operation active, next;
static uint32_t revision;
static uint64_t job_id, refresh_at, live_retry_at, catalog_at, control_note_until, now;
static unsigned count, first, favorite_count, failures, node_count;
static int limited, online, dirty, edit_token, favorites_only, save_endpoint, selected, requested_on, frame_ready;
static int settings_pending, search_editor, favorites_ready;
static unsigned category;
static const char *notice, *endpoint_key, *favorites_key;

static void wipe(volatile void *buffer, size_t size) {
    volatile uint8_t *at = buffer;
    while (size--) *at++ = 0;
}

void *memcpy(void *destination, const void *source, size_t size) {
    volatile uint8_t *to = destination;
    const volatile uint8_t *from = source;
    for (size_t i = 0; i < size; ++i) to[i] = from[i];
    return destination;
}

void *memset(void *destination, int value, size_t size) {
    volatile uint8_t *to = destination;
    for (size_t i = 0; i < size; ++i) to[i] = (uint8_t)value;
    return destination;
}

static unsigned length(const char *text) {
    unsigned size = 0;
    while (text[size]) ++size;
    return size;
}

static char *copy(char *to, const char *from) {
    while (*from) *to++ = *from++;
    *to = 0;
    return to;
}

static int same(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static void status(const char *message) {
    notice = message;
    dirty = 1;
}

static void label(int x, int y, int width, int height, int size, const char *text, unsigned action) {
    dawan_ui_node *n = &nodes[node_count++];
    wipe(n, sizeof(*n));
    n->size = sizeof(*n);
    n->kind = DAWAN_LABEL;
    n->x = x; n->y = y; n->width = width; n->height = height;
    n->pixels = size; n->opacity = 255; n->foreground = 0xf1f5f9;
    if (action) {
        n->action = action;
        n->flags = DAWAN_CLICKABLE;
        n->background = 0x222e3c;
        n->radius = 5;
    } else {
        n->background = 0x0f141a;
    }
    copy(n->text, text);
}

static void panel(int x, int y, int width, int height, uint32_t color) {
    dawan_ui_node *n = &nodes[node_count++];
    wipe(n, sizeof(*n));
    n->size = sizeof(*n);
    n->kind = DAWAN_BOX;
    n->x = x;
    n->y = y;
    n->width = width;
    n->height = height;
    n->background = color;
    n->opacity = 255;
    n->radius = 9;
}

static void card_label(int x, int y, int width, int height, int size, const char *text,
                       unsigned action, uint32_t surface, uint32_t foreground) {
    label(x, y, width, height, size, text, action);
    dawan_ui_node *n = &nodes[node_count - 1];
    n->foreground = foreground;
    if (!action) n->background = surface;
}

static int favorite_index(const char *id) {
    for (unsigned i = 0; i < favorite_count; ++i) if (same(favorite_ids[i], id)) return (int)i;
    return -1;
}

static size_t encode_favorites(void) {
    char *out = copy(copy(favorite_record, "BWS1\n"), endpoint);
    *out++ = '\n';
    for (unsigned i = 0; i < favorite_count; ++i) {
        out = copy(out, favorite_ids[i]);
        *out++ = '\n';
    }
    return (size_t)(out - favorite_record);
}

static int decode_favorites(const uint8_t *data, size_t bytes) {
    const char version[] = "BWS1\n";
    const uint8_t *cursor = data, *end = data + bytes;
    unsigned loaded = 0;
    wipe(favorite_ids, sizeof(favorite_ids));
    favorite_count = 0;
    for (unsigned i = 0; version[i]; ++i)
        if (cursor == end || *cursor++ != (uint8_t)version[i]) return 0;
    for (unsigned i = 0; endpoint[i]; ++i)
        if (cursor == end || *cursor++ != (uint8_t)endpoint[i]) return 0;
    if (cursor == end || *cursor++ != '\n') return 0;
    while (cursor < end && loaded < HA_ENTITY_LIMIT) {
        char *id = favorite_ids[loaded];
        unsigned size = 0, dot = 0;
        while (cursor < end && *cursor != '\n') {
            uint8_t c = *cursor++;
            if (size == HA_ENTITY_ID_SIZE - 1 ||
                !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.')) return 0;
            if (c == '.') {
                if (dot || !size) return 0;
                dot = size;
            }
            id[size++] = (char)c;
        }
        if (cursor == end || !dot || dot + 1 == size) return 0;
        ++cursor;
        ++loaded;
    }
    if (cursor != end) return 0;
    favorite_count = loaded;
    return 1;
}

static char fold(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c; }

static int contains(const char *text, const char *pattern) {
    if (!*pattern) return 1;
    for (; *text; ++text) {
        const char *at = text, *key = pattern;
        while (*key && *at && fold(*key) == fold(*at)) { ++key; ++at; }
        if (!*key) return 1;
    }
    return 0;
}

static int matches_filters(const ha_entity *entity) {
    if (favorites_only && favorite_index(entity->id) < 0) return 0;
    const char *id = entity->id, *domain = domains[category];
    while (*domain && *domain == *id) { ++domain; ++id; }
    return !*domain && (contains(entity->id, query) || contains(entity->name, query));
}

static unsigned rendered_count(void) {
    unsigned total = 0;
    for (unsigned i = 0; i < count; ++i) total += matches_filters(&entities[i]);
    return total;
}

static void keyboard(void) {
    for (unsigned i = 0; keys[i]; ++i) {
        char key[] = {keys[i], 0};
        label(20 + (int)(i % 13) * 59, 167 + (int)(i / 13) * 43, 53, 39, 19, key, KEY_BASE + i);
    }
    label(20, 429, 160, 37, 19, "Backspace", BACKSPACE);
    label(190, 429, 115, 37, 19, "Clear", CLEAR);
}

static void render_dashboard(void) {
    if (search_editor) {
        label(20, 100, 760, 38, 22, query[0] ? query : "Search by name or entity ID", 0);
        keyboard();
        label(550, 429, 228, 37, 19, "Show results", SEARCH_DONE);
        return;
    }
    if (selected >= 0 && (unsigned)selected < count) {
        const ha_entity *entity = &entities[selected];
        panel(100, 104, 600, 330, 0x18212b);
        card_label(124, 128, 552, 44, 30, entity->name[0] ? entity->name : entity->id, 0, 0x18212b, 0xf1f5f9);
        card_label(124, 190, 552, 38, 22, requested_on ? "Turn this entity on?" : "Turn this entity off?", 0, 0x18212b, 0xf1f5f9);
        card_label(124, 233, 552, 38, 18, entity->state, 0, 0x18212b, 0x94a3b8);
        label(124, 344, 264, 68, 22, "Cancel", CANCEL_CONTROL);
        label(412, 344, 264, 68, 22, requested_on ? "Confirm on" : "Confirm off", CONFIRM_CONTROL);
        nodes[node_count - 1].background = 0x38bdf8;
        nodes[node_count - 1].foreground = 0x0f141a;
        return;
    }
    label(16, 88, 155, 44, 18, "Settings", SETTINGS);
    label(183, 88, 151, 44, 18, "Refresh", REFRESH);
    label(346, 88, 206, 44, 18, favorites_only ? "All entities" : "Favorites", SHOW_FAVORITES);
    label(564, 88, 220, 44, 18, query[0] ? "Edit search" : "Search", SEARCH);
    unsigned visible = 0, skip = first, total = rendered_count();
    if (!total) label(20, 160, 740, 45, 22, count ? "No matching entities." : "No supported entities loaded.", 0);
    for (unsigned i = 0; i < count && visible < VISIBLE_ROWS; ++i) {
        ha_entity *entity = &entities[i];
        int favorite = favorite_index(entity->id);
        if (!matches_filters(entity)) continue;
        if (skip) { --skip; continue; }
        int x = 16 + (int)(visible % 3) * 260;
        int y = 148 + (int)(visible++ / 3) * 134;
        int on = same(entity->state, "on");
        uint32_t surface = on ? 0x1d3549 : 0x18212b;
        panel(x, y, 248, 122, surface);
        card_label(x + 12, y + 10, 224, 34, 22, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
        unsigned control = online && active == IDLE && next == IDLE && ha_service(entity) ? ENTITY_BASE + i : 0;
        card_label(x + 12, y + 65, 135, 46, 18, entity->state, control, surface, on ? 0x22c55e : 0xf1f5f9);
        label(x + 157, y + 65, 78, 46, 18, favorite >= 0 ? "Unstar" : "Star",
              favorites_ready && active == IDLE && next == IDLE ? FAVORITE_BASE + i : 0);
    }
    if (first) label(16, 414, 160, 50, 18, "Previous", PREVIOUS);
    if (first + VISIBLE_ROWS < total) label(188, 414, 160, 50, 18, "Next", NEXT);
    if (limited) label(360, 414, 218, 50, 18, "List capped at 64.", 0);
    label(590, 414, 194, 50, 18, categories[category], NEXT_CATEGORY);
}

static void render(const dawan_app_host *host) {
    node_count = 0;
    dawan_ui_node *background = &nodes[node_count++];
    wipe(background, sizeof(*background));
    background->size = sizeof(*background);
    background->kind = DAWAN_BOX;
    background->width = 800; background->height = 480;
    background->background = 0x0f141a; background->opacity = 255;
    label(16, 13, 768, 35, 30, "大万 Smart Home", 0);
    label(20, 53, 760, 32, 18, notice, 0);
    if (page == SETUP) {
        label(20, 86, 174, 34, 19, "HTTPS 地址", EDIT_ENDPOINT);
        label(204, 86, 159, 34, 19, "访问令牌", EDIT_TOKEN);
        if (next == IDLE && active == IDLE) label(530, 86, 248, 34, 19, "从电脑配置", PAIR_FROM_PC);
        label(20, 126, 760, 33, 19, edit_token ? (authorization[7] ? "令牌已输入（隐藏）" : "请输入令牌（隐藏）") : endpoint, 0);
        keyboard();
        if (next == IDLE && active == IDLE) label(550, 429, 228, 37, 19, "连接", CONNECT);
    } else if (page == PAIRING) {
        if (pair_show_frame(nodes + node_count)) node_count += PAIR_TILE_COUNT;
        label(20, 429, 180, 37, 19, "取消配对", PAIR_CANCEL);
    } else if (page == DASHBOARD) {
        render_dashboard();
    }
    if (host->ui.present(host->ui.base.instance, revision + 1, nodes, node_count) == DAWAN_OK) {
        ++revision;
        dirty = 0;
    }
}

static void offline(const char *message) {
    online = 0;
    selected = -1;
    control_note_until = 0;
    if (failures < 4) ++failures;
    refresh_at = now + ha_refresh_delay(failures);
    status(message);
}

static void report(const dawan_host *base, unsigned code, const char *text) {
    if (base->report) base->report(base->instance, code, text, length(text));
}

static int state_current(void) {
    return online && (live_ready() || now < refresh_at);
}

static void enter_settings(void) {
    wipe(authorization, sizeof(authorization));
    online = 0;
    page = SETUP;
    selected = -1;
    settings_pending = 0;
    search_editor = 0;
    status("Connection settings");
}

static void submit(const dawan_app_host *host) {
    const enum operation op = next;
    if (op == IDLE) return;
    dawan_job job = {
        .size = sizeof(job), .kind = DAWAN_HTTP, .timeout_ms = 6500, .response_limit = sizeof(response),
        .generation = host->ui.base.instance, .id = ++job_id,
        .url = "", .method = "", .header_name = "", .header_value = "", .key = ""
    };
    if (op >= HOST_INFO && op <= VERIFY_FAVORITES) {
        job.kind = op == HOST_INFO ? DAWAN_HOST_INFO :
            op == SAVE_ENDPOINT || op == SAVE_FAVORITES ? DAWAN_KV_PUT : DAWAN_KV_GET;
        if (op != HOST_INFO) job.key = op >= LOAD_FAVORITES ? favorites_key : endpoint_key;
        if (op == SAVE_ENDPOINT) {
            job.body = (const uint8_t *)endpoint;
            job.bytes = length(endpoint);
        } else if (op == SAVE_FAVORITES) {
            job.bytes = (uint32_t)encode_favorites();
            job.body = (const uint8_t *)favorite_record;
        }
    } else {
        char *route = copy(request_url, endpoint);
        job.url = request_url;
        job.method = "GET";
        job.header_name = "Authorization";
        job.header_value = authorization;
        if (op == READ_LIST) copy(route, "/api/states");
        if (op == VERIFY_STATE) copy(copy(route, "/api/states/"), entities[selected].id);
        if (op == SET_STATE) {
            const char *domain = ha_service(&entities[selected]);
            if (!domain) { next = IDLE; selected = -1; status("Entity cannot be controlled."); return; }
            copy(copy(copy(route, "/api/services/"), domain), requested_on ? "/turn_on" : "/turn_off");
            copy(copy(copy(body, "{\"entity_id\":\""), entities[selected].id), "\"}");
            job.method = "POST";
            job.body = (const uint8_t *)body;
            job.bytes = length(body);
        }
    }
    int rc = host->jobs->submit(host->ui.base.instance, &job);
    if (op == SAVE_FAVORITES) wipe(favorite_record, sizeof(favorite_record));
    next = IDLE;
    if (rc == DAWAN_OK) {
        active = op;
        dirty = 1;
    } else if (op == READ_LIST || op == SET_STATE || op == VERIFY_STATE) {
        offline(op == SET_STATE ? "Control was not submitted. Refreshing connection." :
                "Request unavailable. Waiting to refresh.");
    } else if (op == LOAD_ENDPOINT) {
        page = SETUP;
        status("请填写 Home Assistant 地址和令牌。");
    } else if (op == HOST_INFO) {
        status("OneOS network services unavailable.");
    } else if (op == SAVE_ENDPOINT) {
        next = LOAD_FAVORITES;
        status("Connected. Address could not be saved.");
    } else if (op == LOAD_FAVORITES) {
        favorites_ready = 1;
    } else {
        status("Favorites changed for this session. Save unverified.");
    }
}

static void poll(const dawan_app_host *host) {
    dawan_result result = {.size = sizeof(result)};
    const uint64_t instance = host->ui.base.instance;
    int rc = host->jobs->poll(instance, &result, response, sizeof(response));
    if (rc == DAWAN_BUSY) return;
    if (rc == DAWAN_OK && (result.generation != instance || result.id != job_id)) return;
    enum operation op = active;
    active = IDLE;
    int valid = rc == DAWAN_OK && result.kind == DAWAN_DONE && result.result == DAWAN_OK &&
                result.bytes <= sizeof(response);
    if (op == HOST_INFO) {
        int environment = valid ? ha_environment(response, result.bytes) : 0;
        if (environment) {
            endpoint_key = environment == 1 ? "ha_prod_origin" : "ha_test_origin";
            favorites_key = environment == 1 ? "ha_prod_stars" : "ha_test_stars";
            next = LOAD_ENDPOINT;
        } else status("Required OneOS services are unavailable.");
    } else if (op == LOAD_ENDPOINT) {
        if (valid && result.bytes && result.bytes < sizeof(endpoint)) {
            memcpy(endpoint, response, result.bytes);
            endpoint[result.bytes] = 0;
            if (!ha_endpoint_valid(endpoint)) wipe(endpoint, sizeof(endpoint));
        }
        page = SETUP;
        edit_token = endpoint[0] != 0;
        if (endpoint[0]) {
            report(&host->ui.base, 7923, "Saved Home Assistant address loaded");
            next = LOAD_FAVORITES;
            status("已加载保存的地址。");
        } else status("请填写 Home Assistant 地址和令牌。");
    } else if (op == SAVE_ENDPOINT) {
        if (!valid) status("Connected. Address could not be saved.");
        else report(&host->ui.base, 7920, "Home Assistant address saved locally");
        next = LOAD_FAVORITES;
    } else if (op == LOAD_FAVORITES) {
        if (valid && decode_favorites(response, result.bytes)) {
            report(&host->ui.base, 7921, "Favorites loaded from app storage");
            if (page == SETUP && favorite_count) {
                status("已恢复地址和收藏。请从电脑配置令牌。");
                report(&host->ui.base, 7924, "Nonempty favorites restored at startup");
            }
        }
        favorites_ready = 1;
    } else if (op == SAVE_FAVORITES) {
        if (valid) next = VERIFY_FAVORITES;
        else status("Favorites changed for this session. Save unverified.");
    } else if (op == VERIFY_FAVORITES) {
        size_t expected = encode_favorites();
        int matched = valid && result.bytes == expected;
        for (size_t i = 0; matched && i < expected; ++i)
            matched = response[i] == (uint8_t)favorite_record[i];
        wipe(favorite_record, sizeof(favorite_record));
        control_note_until = now + 15000;
        status(matched ? "Favorites saved." : "Favorites changed for this session. Save unverified.");
        if (matched) report(&host->ui.base, 7922, "Favorites saved and read back");
    } else if (result.status == 401 || result.status == 403) {
        wipe(authorization, sizeof(authorization));
        page = SETUP;
        online = 0;
        edit_token = 1;
        selected = -1;
        status("Access rejected. Enter a valid Home Assistant token.");
    } else if (op == READ_LIST) {
        unsigned parsed;
        int partial;
        if (valid && result.status == 200 && ha_read_entities(response, result.bytes, staging, &parsed, &partial)) {
            memcpy(entities, staging, parsed * sizeof(*entities));
            count = parsed;
            limited = partial;
            if (first >= rendered_count()) first = 0;
            page = DASHBOARD;
            online = 1;
            failures = 0;
            refresh_at = now + ha_refresh_delay(0);
            catalog_at = now + 120000;
            if (save_endpoint) { next = SAVE_ENDPOINT; save_endpoint = 0; }
            if (now >= control_note_until) status("Connected via HTTPS");
        } else {
            offline(result.bytes >= sizeof(response) ? "HA reply exceeds 64 KiB. Controls paused." :
                    "Entity read failed. Controls paused.");
        }
    } else if (op == SET_STATE) {
        if (valid && result.status == 200) next = VERIFY_STATE;
        else {
            /* A failed write response does not prove that the server ignored the command. */
            offline("Control unconfirmed. Waiting to read current state.");
            next = READ_LIST;
        }
    } else if (op == VERIFY_STATE) {
        ha_entity entity;
        if (valid && result.status == 200 && ha_read_entity(response, result.bytes, &entity) &&
            same(entity.id, entities[selected].id)) {
            memcpy(&entities[selected], &entity, sizeof(entity));
            selected = -1;
            refresh_at = now + ha_refresh_delay(0);
            int verified = same(entity.state, requested_on ? "on" : "off");
            control_note_until = now + 20000;
            status(verified ? "State verified." : "Home Assistant reported a different state.");
            report(&host->ui.base, verified ? 7901 : 7902, verified ? "Control state verified" : "Control state differed");
        } else {
            offline("Control unconfirmed. Waiting to read current state.");
        }
    }
    wipe(response, sizeof(response));
    dirty = 1;
}

static void connect_to_ha(void) {
    static const char prefix[] = "Bearer ";
    for (unsigned i = 0; i < 7; ++i) authorization[i] = prefix[i];
    page = DASHBOARD;
    count = first = failures = favorite_count = 0;
    online = 0;
    live_retry_at = 0;
    control_note_until = 0;
    category = 0;
    search_editor = 0;
    favorites_ready = favorites_only = 0;
    wipe(favorite_ids, sizeof(favorite_ids));
    query[0] = 0;
    selected = -1;
    next = READ_LIST;
    save_endpoint = 1;
    status("Connecting to Home Assistant...");
}

static void edit_field(char *field, unsigned capacity, unsigned action) {
    if (action == CLEAR) wipe(field, capacity);
    else if (action == BACKSPACE) { unsigned n = length(field); if (n) field[n - 1] = 0; }
    else if (action >= KEY_BASE && action < KEY_BASE + sizeof(keys) - 1) {
        unsigned n = length(field);
        if (n + 1 < capacity) { field[n] = keys[action - KEY_BASE]; field[n + 1] = 0; }
    }
}

static void handle(const dawan_streaming_host *stream, unsigned action) {
    if (page == PAIRING) {
        if (action == PAIR_CANCEL) pair_cancel();
        return;
    }
    if (page == SETUP && active == IDLE && next == IDLE) {
        char *field = edit_token ? authorization + 7 : endpoint;
        unsigned capacity = edit_token ? sizeof(authorization) - 7 : sizeof(endpoint);
        if (action == PAIR_FROM_PC) {
            if (pair_begin(stream)) {
                page = PAIRING;
                frame_ready = 0;
                status("请在大万上确认一次局域网配对。");
            } else status("暂时无法开启加密配对。");
        } else if (action == EDIT_ENDPOINT || action == EDIT_TOKEN) edit_token = action == EDIT_TOKEN;
        else if (action == CONNECT) {
            if (!ha_endpoint_valid(endpoint)) status("Use https://host with an optional port.");
            else if (!ha_token_valid(authorization + 7)) status("Enter a valid Home Assistant access token.");
            else connect_to_ha();
        } else edit_field(field, capacity, action);
        dirty = 1;
    } else if (page == DASHBOARD) {
        if (active == SET_STATE || active == VERIFY_STATE || next == SET_STATE || next == VERIFY_STATE) return;
        if (search_editor) {
            if (action == SEARCH_DONE) {
                search_editor = 0;
                first = 0;
            } else edit_field(query, sizeof(query), action);
            dirty = 1;
            return;
        }
        if (action == SETTINGS && active == IDLE && next == IDLE) {
            if (live_active()) {
                selected = -1;
                settings_pending = 1;
                status("Closing live connection...");
            } else enter_settings();
        } else if (action == REFRESH && active == IDLE && next == IDLE) {
            selected = -1;
            next = READ_LIST;
        } else if (action == SHOW_FAVORITES) {
            favorites_only = !favorites_only;
            selected = -1;
            first = 0;
        } else if (action == SEARCH) {
            selected = -1;
            search_editor = 1;
        } else if (action == NEXT_CATEGORY) {
            category = (category + 1) % (sizeof(categories) / sizeof(categories[0]));
            selected = -1;
            first = 0;
        } else if (action == PREVIOUS && first >= VISIBLE_ROWS) first -= VISIBLE_ROWS;
        else if (action == NEXT && first + VISIBLE_ROWS < rendered_count()) first += VISIBLE_ROWS;
        else if (action == CANCEL_CONTROL && active == IDLE && next == IDLE) selected = -1;
        else if (action == CONFIRM_CONTROL && selected >= 0 && state_current() && active == IDLE && next == IDLE) {
            if (!ha_service(&entities[selected]) || same(entities[selected].state, requested_on ? "on" : "off")) {
                selected = -1;
                status("State changed. Select the entity again.");
            } else {
                next = SET_STATE;
                status("Sending control request...");
            }
        } else if (action >= ENTITY_BASE && action < ENTITY_BASE + count && state_current() && next == IDLE && active == IDLE) {
            unsigned i = action - ENTITY_BASE;
            if (ha_service(&entities[i])) {
                selected = (int)i;
                requested_on = same(entities[i].state, "off");
            }
        } else if (action >= FAVORITE_BASE && action < FAVORITE_BASE + count &&
                   favorites_ready && active == IDLE && next == IDLE) {
            const char *id = entities[action - FAVORITE_BASE].id;
            int index = favorite_index(id);
            if (index >= 0) {
                --favorite_count;
                if ((unsigned)index != favorite_count) copy(favorite_ids[index], favorite_ids[favorite_count]);
            } else if (favorite_count < HA_ENTITY_LIMIT) copy(favorite_ids[favorite_count++], id);
            else return;
            if (first >= rendered_count()) first = 0;
            next = SAVE_FAVORITES;
        }
        dirty = 1;
    }
}

int32_t dawan_main(const dawan_host *base, uint32_t event) {
    if (!base || base->abi != DAWAN_ABI_STREAMING || base->size != sizeof(dawan_streaming_host)) return DAWAN_VERSION;
    const dawan_streaming_host *stream = (const dawan_streaming_host *)base;
    const dawan_app_host *host = &stream->base.base;
    if (!host->jobs || !host->jobs->submit || !host->jobs->poll || !host->jobs->cancel ||
        !host->jobs->drained || !host->retire_ui || !host->ui.present || !host->ui.poll ||
        !host->system) return DAWAN_VERSION;
    if (event == DAWAN_STOP) {
        host->jobs->cancel(base->instance, base->instance);
        if (host->jobs->drained(base->instance, base->instance) != DAWAN_OK) return DAWAN_BUSY;
        pair_clear();
        live_clear();
        wipe(authorization, sizeof(authorization));
        wipe(response, sizeof(response));
        wipe(staging, sizeof(staging));
        wipe(entities, sizeof(entities));
        wipe(body, sizeof(body));
        wipe(request_url, sizeof(request_url));
        wipe(query, sizeof(query));
        wipe(favorite_ids, sizeof(favorite_ids));
        wipe(favorite_record, sizeof(favorite_record));
        return host->retire_ui(base->instance);
    }
    if (event == DAWAN_START) {
        revision = 0; job_id = 0; page = STARTING; active = IDLE; next = HOST_INFO;
        selected = -1; online = 0; count = first = favorite_count = failures = 0;
        edit_token = favorites_only = save_endpoint = limited = favorites_ready = 0;
        settings_pending = 0;
        control_note_until = 0;
        search_editor = 0;
        category = 0;
        query[0] = 0;
        wipe(endpoint, sizeof(endpoint));
        wipe(authorization, sizeof(authorization));
        pair_clear();
        live_clear();
        status("Starting OneOS services...");
    }
    dawan_system system = {.size = sizeof(system)};
    if (host->system(base->instance, &system) == DAWAN_OK) now = system.monotonic_ms;
    dawan_ui_event tap = {.size = sizeof(tap)};
    if (host->ui.poll(base->instance, &tap) == DAWAN_OK && tap.revision == revision)
        handle(stream, tap.action);
    if (page == PAIRING) {
        pair_config configuration;
        int paired = pair_tick(stream, now, &job_id, &configuration);
        if (paired == 1) {
            wipe(authorization, sizeof(authorization));
            copy(endpoint, configuration.endpoint);
            copy(authorization + 7, configuration.token);
            wipe(&configuration, sizeof(configuration));
            connect_to_ha();
        } else if (paired < 0) {
            page = paired == -2 ? STARTING : SETUP;
            status(paired == -2 ? "Could not close pairing. Reopen the app." : "Pairing ended. Try again if needed.");
        } else if (!frame_ready && pair_frame_ready()) {
            frame_ready = 1;
            status("请在已连接的电脑上完成配置。");
        }
    }
    if (active != IDLE) poll(host);
    if (page == DASHBOARD && active == IDLE) {
        if (live_active()) {
            if (!settings_pending && next == IDLE && live_ready() && now >= catalog_at && selected < 0) next = READ_LIST;
            int was_ready = live_ready();
            int result = live_tick(stream, endpoint, authorization + 7, entities, count, now, next != IDLE || settings_pending);
            if (result == LIVE_UPDATED) {
                if (!was_ready && live_ready()) {
                    if (now >= control_note_until) status("Connected - live updates");
                    report(base, 7911, "Live subscription ready");
                }
                dirty = 1;
            } else if (result == LIVE_BLOCKED) {
                next = IDLE;
                online = 0;
                selected = -1;
                page = STARTING;
                wipe(authorization, sizeof(authorization));
                status("Connection did not close. Reopen BigWM Smart Home.");
            } else if (result == LIVE_FALLBACK) {
                if (next != SAVE_FAVORITES) next = IDLE;
                offline("Live connection lost. Retrying over HTTPS...");
                live_retry_at = now + 10000;
                report(base, 7910, "Live connection lost");
            }
            if (!live_active() && settings_pending && page == DASHBOARD) enter_settings();
        } else if (next == IDLE) {
            if (now >= refresh_at) {
                selected = -1;
                next = READ_LIST;
            } else if (online && count && now >= live_retry_at && selected < 0) {
                if (!live_start(stream, endpoint, now, &job_id)) live_retry_at = now + 10000;
            }
        }
    }
    if (active == IDLE && !live_active()) submit(host);
    if (page == DASHBOARD && live_ready() && control_note_until && now >= control_note_until) {
        control_note_until = 0;
        status("Connected - live updates");
    }
    if (dirty) render(host);
    return DAWAN_OK;
}

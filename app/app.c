#include "dawan_services.h"
#include "ha.h"
#include "icons.h"
#include "pair.h"
#include "live.h"

__attribute__((section(".dawan"), used, retain))
static const dawan_module_info module = {
    DAWAN_MODULE_MAGIC, sizeof(dawan_module_info), DAWAN_ABI_STREAMING, 3, {0}
};

enum page { STARTING, SETUP, PAIRING, DASHBOARD };
enum operation { IDLE, HOST_INFO, LOAD_PROFILES, WRITE_PROFILES, VERIFY_PROFILES, LOAD_ENDPOINT, SAVE_ENDPOINT, LOAD_FAVORITES, SAVE_FAVORITES,
                 VERIFY_FAVORITES, FORGET_ENDPOINT, READ_LIST, READ_CONTROL_START, SET_STATE, VERIFY_STATE };
enum action { EDIT_ENDPOINT = 1, EDIT_TOKEN, BACKSPACE, CLEAR, CONNECT, SETTINGS, REFRESH,
              PREVIOUS, NEXT, SHOW_FAVORITES, CONFIRM_CONTROL, CANCEL_CONTROL, PAIR_FROM_PC, PAIR_CANCEL,
              SEARCH, SEARCH_DONE, NEXT_CATEGORY, CLEAR_FILTERS, DISMISS_RESULT,
              KEY_BASE = 50, ENTITY_BASE = 1000, FAVORITE_BASE = ENTITY_BASE + HA_ENTITY_LIMIT, LEVEL_BASE = 310, OSCILLATION = 314,
              LIGHT_SETTING = 315, COVER_OPEN = 320, COVER_CLOSE, COVER_STOP, COVER_STOP_WHILE_MOVING,
              CLIMATE_DOWN, CLIMATE_UP, CLIMATE_FAN_OPEN, CLIMATE_FAN_BACK,
              CLIMATE_FAN_PREV, CLIMATE_FAN_NEXT, CLIMATE_MODE_BASE = 340, CLIMATE_FAN_BASE = 350,
              RANGE_LOW_DOWN = 370, RANGE_LOW_UP, RANGE_HIGH_DOWN, RANGE_HIGH_UP, CLIMATE_RANGE_VIEW,
              HUMIDITY_DOWN, HUMIDITY_UP, HUMIDITY_POWER, VACUUM_BASE = 380,
              HOME_OPTIONS = 390, SHOW_ENVIRONMENT, SHOW_HIDDEN, REFRESH_INTERVAL, DEFAULT_HOME, NEXT_ROOM,
              DETAIL_BACK, DETAIL_HIDE, DETAIL_UP, DETAIL_DOWN, CLEAR_TOKEN, FORGET_PROFILE, CONFIRM_FORGET,
              CONFIRM_HTTP, RETURN_HOME, CHANGE_CONNECTION, ROOM_PREV, ROOM_NEXT, ROOM_UNKNOWN, XIAOMI, TYPE_MENU, TYPE_BACK, MANAGE, SAVE_A, SAVE_B,
              USE_A, USE_B, REMOVE_A, REMOVE_B, PROFILE_CONFIRM, PROFILE_CANCEL, TYPE_BASE = 580,
              DETAIL_BASE = FAVORITE_BASE + HA_ENTITY_LIMIT, ROOM_BASE = DETAIL_BASE + HA_ENTITY_LIMIT };
enum { VISIBLE_ROWS = 6 };
enum { CLIMATE_FAN_PAGE_SIZE = 4 };
enum control_feedback { CONTROL_NONE, CONTROL_PENDING, CONTROL_VERIFIED, CONTROL_DIFFERS, CONTROL_UNKNOWN };
enum light_setting { LIGHT_LEVEL, LIGHT_KELVIN, LIGHT_COLOR };
enum climate_change { CLIMATE_NONE, CLIMATE_TEMPERATURE, CLIMATE_MODE, CLIMATE_FAN, CLIMATE_RANGE };

static const char keys[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:/_-";
static const char search_keys[] = "abcdefghijklmnopqrstuvwxyz0123456789._-";
static const char *const categories[] = {"全部类型", "灯光", "开关", "风扇", "传感器", "二值传感器", "测试开关",
    "场景", "窗帘", "空调", "脚本", "加湿与除湿", "扫地机器人"};
static const char *const domains[] = {"", "light.", "switch.", "fan.", "sensor.", "binary_sensor.", "input_boolean.",
    "scene.", "cover.", "climate.", "script.", "humidifier.", "vacuum."};
static char endpoint[HA_ENDPOINT_SIZE], authorization[519];
static char query[64];
static char control_target[HA_ENTITY_ID_SIZE];
static char scene_before[sizeof(((ha_entity *)0)->triggered)];
static char request_url[HA_ENDPOINT_SIZE + HA_ENTITY_ID_SIZE + 40], body[HA_ENTITY_ID_SIZE + HA_CLIMATE_FAN_SIZE + 48];
static char favorite_ids[HA_ENTITY_LIMIT][HA_ENTITY_ID_SIZE];
static char hidden_ids[HA_ENTITY_LIMIT][HA_ENTITY_ID_SIZE];
static char favorite_record[8192];
static uint8_t response[65536];
static ha_entity entities[HA_ENTITY_LIMIT], staging[HA_ENTITY_LIMIT];
static dawan_ui_node nodes[PAIR_TILE_COUNT + 8];
static enum page page;
static enum operation active, next;
static enum control_feedback feedback;
static uint32_t revision;
static uint64_t job_id, refresh_at, live_retry_at, catalog_at, control_note_until, now;
static unsigned count, first, favorite_count, failures, node_count;
static unsigned hidden_count, refresh_preference;
static int show_hidden, show_environment, home_options, home_favorites, detail = -1, forget_pending, forget_confirm;
static int http_confirm, http_session;
static char room_filter[64];
static unsigned room_first;
static int large_catalog, reading_catalog, draining_stream;
static int xiaomi_only, type_menu;
static int room_browser, unknown_room, connection_prompt;
static uint64_t latest_sync;
static int limited, online, dirty, edit_token, favorites_only, save_endpoint, selected, requested_on, frame_ready;
static int settings_pending, search_editor, favorites_ready, resume_pending;
static int requested_scene;
static unsigned category;
static unsigned requested_level;
static unsigned requested_kelvin, requested_color;
static unsigned cover_command, cover_position;
static uint64_t cover_read_at, cover_deadline;
static enum climate_change climate_change;
static unsigned climate_mode;
static int climate_value;
static int climate_range_open, climate_low, climate_high;
static int requested_humidity;
static unsigned vacuum_command;
static int climate_fan_open;
static unsigned climate_fan_first;
static char climate_fan_choice[HA_CLIMATE_FAN_SIZE];
static enum light_setting light_setting;
static int requested_fan, requested_oscillation;
static const unsigned brightness_presets[] = {25, 50, 75, 100};
static const char *const brightness_labels[] = {"25%", "50%", "75%", "100%"};
static const unsigned colors[] = {0xff0000, 0x00ff00, 0x0000ff, 0xff00ff};
static const char *const color_labels[] = {"红色", "绿色", "蓝色", "紫色"};
static const char *const climate_labels[] = {"关闭", "制热", "制冷", "冷热范围", "自动", "除湿", "送风"};
static const unsigned vacuum_features[] = {HA_VACUUM_START, HA_VACUUM_PAUSE, HA_VACUUM_STOP, HA_VACUUM_RETURN};
static const char *const vacuum_labels[] = {"开始清扫", "暂停清扫", "停止清扫", "返回基站"};
static const char *const vacuum_routes[] = {"/start", "/pause", "/stop", "/return_to_base"};
static const unsigned refresh_ms[] = {5000, 15000, 30000};
static const char *const refresh_labels[] = {"备用刷新 5 秒", "备用刷新 15 秒", "备用刷新 30 秒"};
static const char *notice, *endpoint_key, *favorites_key;

// Kept together so selecting another server cannot mix its address and bearer token.
typedef struct { char address[HA_ENDPOINT_SIZE], token[512]; } saved_connection;
typedef struct { char version[4]; uint8_t automatic; saved_connection slots[2]; } connection_store;
static connection_store profiles, pending_profiles;
static const char *secret_key, *session_stars;
static int profile_menu, profile_action, current_slot, switching_slot;
static enum operation after_profile_write;
static int profiles_locked, production_store;
static const char *slot_stars(unsigned slot) {
    int prod = production_store;
    if (slot == 1) return prod ? "ha_prod_a" : "ha_test_a";
    if (slot == 2) return prod ? "ha_prod_b" : "ha_test_b";
    return session_stars;
}

static const char *const slot_titles[] = {"连接 A", "连接 B"};
static void connect_to_ha(void);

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

static char *digits(char *out, unsigned value) {
    unsigned scale = 1;
    while (value / scale >= 10) scale *= 10;
    for (; scale; scale /= 10) *out++ = (char)('0' + (value / scale) % 10);
    *out = 0;
    return out;
}

static char *temperature_text(char *out, int value) {
    if (value == HA_TEMP_UNKNOWN) return copy(out, "—");
    if (value < 0) { *out++ = '-'; value = -value; }
    out = digits(out, (unsigned)value / 100);
    *out++ = '.';
    *out++ = '0' + (value / 10) % 10;
    *out++ = '0' + value % 10;
    *out = 0;
    return out;
}

static unsigned kelvin_choices(const ha_entity *entity) {
    if (!entity->min_kelvin) return 0;
    unsigned total = (unsigned)entity->max_kelvin - entity->min_kelvin + 1;
    return total < 4 ? total : 4;
}

static unsigned kelvin_value(const ha_entity *entity, unsigned index, unsigned count) {
    if (count <= 1) return entity->min_kelvin;
    return entity->min_kelvin + ((unsigned)(entity->max_kelvin - entity->min_kelvin) * index) / (count - 1);
}

static int permits_light_color(const ha_entity *entity) {
    return requested_kelvin ? entity->min_kelvin && requested_kelvin >= entity->min_kelvin &&
        requested_kelvin <= entity->max_kelvin : requested_color && entity->supports_rgb;
}

static int same(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int matches_light_color(const ha_entity *entity) {
    return same(entity->state, "on") &&
        (requested_kelvin ? entity->kelvin == requested_kelvin : entity->rgb == (int32_t)colors[requested_color - 1]);
}

static void status(const char *message) {
    notice = message;
    dirty = 1;
}

enum button_style { BUTTON_PRIMARY, BUTTON_SECONDARY, BUTTON_OPTION, BUTTON_SELECTED,
                    BUTTON_DANGER, BUTTON_DISABLED, BUTTON_WAITING, BUTTON_VERIFIED };

static void style_button(dawan_ui_node *node, enum button_style style) {
    static const struct {
        uint32_t background, foreground, border;
        uint8_t border_width, radius;
    } palette[] = {
        [BUTTON_PRIMARY]   = {0x38bdf8, 0x0b1117, 0x38bdf8, 0, 10},
        [BUTTON_SECONDARY] = {0x223040, 0xf1f5f9, 0x33475b, 1, 10},
        [BUTTON_OPTION]    = {0x18212b, 0xcbd5e1, 0x33475b, 1, 8},
        [BUTTON_SELECTED]  = {0x16324a, 0x38bdf8, 0x38bdf8, 2, 8},
        [BUTTON_DANGER]    = {0xdc2626, 0xffffff, 0xf87171, 1, 10},
        [BUTTON_DISABLED]  = {0x141b22, 0x64748b, 0x24303d, 1, 10},
        [BUTTON_WAITING]   = {0x1e293b, 0x94a3b8, 0x38bdf8, 1, 10},
        [BUTTON_VERIFIED]  = {0x12352c, 0x34d399, 0x10b981, 2, 10},
    };
    node->background = palette[style].background;
    node->foreground = palette[style].foreground;
    node->border = palette[style].border;
    node->border_width = palette[style].border_width;
    node->radius = palette[style].radius;
}

static dawan_ui_node *text_node(int x, int y, int width, int height, int size, const char *text) {
    dawan_ui_node *n = &nodes[node_count++];
    wipe(n, sizeof(*n));
    n->size = sizeof(*n);
    n->kind = DAWAN_LABEL;
    n->x = x; n->y = y; n->width = width; n->height = height;
    n->pixels = size; n->opacity = 255; n->foreground = 0xf1f5f9;
    n->background = 0x0f141a;
    copy(n->text, text);
    return n;
}

static const char *entity_icon(const ha_entity *entity) {
    static const struct { const char *domain, *asset; } types[] = {
        {"light", ICON_LIGHT}, {"switch", ICON_SWITCH}, {"input_boolean", ICON_SWITCH},
        {"fan", ICON_FAN}, {"climate", ICON_CLIMATE}, {"cover", ICON_COVER},
        {"humidifier", ICON_HUMIDIFIER}, {"vacuum", ICON_VACUUM},
        {"scene", ICON_SCENE}, {"script", ICON_SCRIPT}
    };
    for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); ++i) {
        unsigned j = 0;
        while (types[i].domain[j] && types[i].domain[j] == entity->id[j]) ++j;
        if (!types[i].domain[j] && entity->id[j] == '.') return types[i].asset;
    }
    return ICON_SENSOR;
}

static void draw_icon(int x, int y, const char *asset, uint32_t background) {
    dawan_ui_node *n = text_node(x, y, 24, 24, 0, "");
    n->kind = DAWAN_IMAGE;
    n->flags = DAWAN_CONTAIN;
    n->background = background;
    copy(n->asset, asset);
}

static dawan_ui_node *button(int x, int y, int width, int height, int size, const char *text,
                             unsigned action, enum button_style style) {
    dawan_ui_node *box = text_node(x, y, width, height, 0, "");
    box->kind = DAWAN_BOX;
    box->action = action;
    box->flags = action ? DAWAN_CLICKABLE : 0;
    style_button(box, style);
    if (action >= KEY_BASE && action < KEY_BASE + sizeof(keys) - 1) box->radius = 6;

    // OneOS anchors a label's glyphs near its top, so center a shorter caption inside the hit area.
    int caption_height = size + 12;
    if (caption_height > height - 4) caption_height = height - 4;
    dawan_ui_node *caption = text_node(x + 5, y + (height - caption_height) / 2,
                                      width - 10, caption_height, size, text);
    caption->align = 1;
    caption->background = box->background;
    caption->foreground = box->foreground;
    if (action == EDIT_ENDPOINT || action == EDIT_TOKEN) {
        caption->x += 27;
        caption->width -= 27;
        const char *asset = action == EDIT_ENDPOINT ? ICON_SERVER : ICON_KEY;
        draw_icon(x + 7, y + (height - 24) / 2, asset, box->background);
    }
    return box;
}

static void label(int x, int y, int width, int height, int size, const char *text, unsigned action) {
    if (action) button(x, y, width, height, size, text, action, BUTTON_SECONDARY);
    else text_node(x, y, width, height, size, text);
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
    if (action) {
        button(x, y, width, height, size, text, action, BUTTON_SECONDARY);
        return;
    }
    dawan_ui_node *n = text_node(x, y, width, height, size, text);
    n->foreground = foreground;
    n->background = surface;
}

static int preference_index(const char list[][HA_ENTITY_ID_SIZE], unsigned size, const char *id) {
    for (unsigned i = 0; i < size; ++i) if (same(list[i], id)) return (int)i;
    return -1;
}

static int favorite_index(const char *id) { return preference_index(favorite_ids, favorite_count, id); }
static int hidden_index(const char *id) { return preference_index(hidden_ids, hidden_count, id); }

static void remove_preference(char list[][HA_ENTITY_ID_SIZE], unsigned *size, unsigned index) {
    --*size;
    for (; index < *size; ++index) copy(list[index], list[index + 1]);
}

static int space_for_preference(const char *id) {
    size_t bytes = length(endpoint) + 9 + length(id) + 2;
    for (unsigned i = 0; i < favorite_count; ++i) bytes += length(favorite_ids[i]) + 2;
    for (unsigned i = 0; i < hidden_count; ++i) bytes += length(hidden_ids[i]) + 2;
    return bytes < sizeof(favorite_record);
}

static size_t encode_favorites(void) {
    char *out = copy(copy(favorite_record, "BWS2\n"), endpoint);
    *out++ = '\n';
    *out++ = (char)('0' + refresh_preference);
    *out++ = (char)('0' + home_favorites);
    *out++ = '\n';
    for (unsigned i = 0; i < favorite_count; ++i) {
        out = copy(copy(out, "+"), favorite_ids[i]);
        *out++ = '\n';
    }
    for (unsigned i = 0; i < hidden_count; ++i) {
        out = copy(copy(out, "-"), hidden_ids[i]);
        *out++ = '\n';
    }
    return (size_t)(out - favorite_record);
}

static int decode_favorites(const uint8_t *data, size_t bytes) {
    const uint8_t *cursor = data, *end = data + bytes;
    unsigned stars = 0, hidden = 0, interval = 0;
    int use_favorites = 0;
    favorite_count = hidden_count = refresh_preference = 0;
    home_favorites = 0;
    if (bytes < 5 || bytes >= sizeof(favorite_record) || cursor[0] != 'B' || cursor[1] != 'W' || cursor[2] != 'S' ||
        (cursor[3] != '1' && cursor[3] != '2') || cursor[4] != '\n') return 0;
    int modern = cursor[3] == '2';
    cursor += 5;
    for (unsigned i = 0; endpoint[i]; ++i)
        if (cursor == end || *cursor++ != (uint8_t)endpoint[i]) return 0;
    if (cursor == end || *cursor++ != '\n') return 0;
    if (modern) {
        if (end - cursor < 3 || cursor[0] < '0' || cursor[0] > '2' ||
            (cursor[1] != '0' && cursor[1] != '1') || cursor[2] != '\n') return 0;
        interval = cursor[0] - '0';
        use_favorites = cursor[1] - '0';
        cursor += 3;
    }
    while (cursor < end) {
        int star = !modern || *cursor == '+';
        if (modern && *cursor != '+' && *cursor != '-') return 0;
        if (modern) ++cursor;
        unsigned *loaded = star ? &stars : &hidden;
        if (*loaded == HA_ENTITY_LIMIT) return 0;
        char *id = star ? favorite_ids[*loaded] : hidden_ids[*loaded];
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
        id[size] = 0;
        ++cursor;
        ++*loaded;
    }
    favorite_count = stars;
    hidden_count = hidden;
    refresh_preference = interval;
    home_favorites = use_favorites;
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
    if ((hidden_index(entity->id) >= 0) != show_hidden) return 0;
    if (xiaomi_only && !live_xiaomi_source((unsigned)(entity - entities))[0]) return 0;
    const char *area = live_area_id((unsigned)(entity - entities));
    if ((unknown_room && area[0]) || (room_filter[0] && !same(room_filter, area))) return 0;
    if (show_environment) {
        const char *kind = entity->device_class;
        if (!(same(kind, "temperature") || same(kind, "humidity") || same(kind, "aqi") ||
              same(kind, "pm25") || same(kind, "pm10") || same(kind, "carbon_dioxide") ||
              same(kind, "voc") || same(kind, "volatile_organic_compounds") ||
              same(kind, "power") || same(kind, "energy") || same(kind, "door") ||
              same(kind, "window") || same(kind, "opening"))) return 0;
    }
    if (favorites_only && favorite_index(entity->id) < 0) return 0;
    const char *id = entity->id, *domain = domains[category];
    while (*domain && *domain == *id) { ++domain; ++id; }
    return !*domain && (contains(entity->id, query) || contains(entity->name, query));
}

static unsigned dashboard_order(unsigned order) {
    if (!favorites_only || show_hidden) {
        // Put household controls before telemetry while preserving order within each group.
        for (int group = 0; group < 2; ++group) {
            for (unsigned i = 0; i < count; ++i) {
                if (ha_is_sensor(&entities[i]) != group) continue;
                if (!order) return i;
                --order;
            }
        }
        return count;
    }
    if (order < favorite_count) {
        for (unsigned i = 0; i < count; ++i)
            if (same(favorite_ids[order], entities[i].id)) return i;
    }
    return count;
}

static unsigned rendered_count(void) {
    unsigned total = 0;
    for (unsigned i = 0; i < count; ++i) total += matches_filters(&entities[i]);
    return total;
}

static void choose_entity(unsigned index);
static int state_current(void);
static int control_allowed(const ha_entity *entity);
static int permits_vacuum(const ha_entity *entity, unsigned command);
static int humidity_available(const ha_entity *entity);

static const char *entity_state_label(const ha_entity *entity) {
    if (ha_is_scene(entity)) {
        if (same(entity->state, "unavailable")) return "不可用";
        if (control_allowed(entity)) return "触发场景";
        return "从收藏中触发";
    }
    if (ha_is_script(entity)) {
        if (same(entity->state, "on")) return "脚本运行中";
        if (same(entity->state, "off")) return control_allowed(entity) ? "运行脚本" : "从收藏中运行";
    }
    if (ha_is_vacuum(entity)) {
        if (same(entity->state, "cleaning")) return "正在清扫";
        if (same(entity->state, "paused")) return "已暂停";
        if (same(entity->state, "returning")) return "正在回充";
        if (same(entity->state, "docked")) return "在基站";
        if (same(entity->state, "idle")) return "待机";
        if (same(entity->state, "error")) return "设备故障";
    }
    if (ha_is_climate(entity)) {
        for (unsigned i = 0; i < HA_CLIMATE_MODE_COUNT; ++i)
            if (same(entity->state, ha_climate_mode(i))) return climate_labels[i];
    }
    if (same(entity->device_class, "door") || same(entity->device_class, "window") ||
        same(entity->device_class, "opening")) {
        if (same(entity->state, "on")) return "已打开";
        if (same(entity->state, "off")) return "已关闭";
    }
    if (same(entity->state, "on")) return "已开启";
    if (same(entity->state, "off")) return "已关闭";
    if (same(entity->state, "open")) return "已打开";
    if (same(entity->state, "closed")) return "已关闭";
    if (same(entity->state, "opening")) return "正在打开";
    if (same(entity->state, "closing")) return "正在关闭";
    if (same(entity->state, "unavailable") || same(entity->state, "unknown")) return "不可用";
    return entity->state;
}

static void keyboard(void) {
    for (unsigned i = 0; keys[i]; ++i) {
        char key[] = {keys[i], 0};
        label(20 + (int)(i % 13) * 59, 167 + (int)(i / 13) * 43, 53, 39, 19, key, KEY_BASE + i);
    }
    label(20, 429, 160, 37, 19, "退格", BACKSPACE);
    label(190, 429, 115, 37, 19, "清空", CLEAR);
}

static void render_search(void) {
    label(16, 88, 416, 42, 22, query[0] ? query : "按名称或实体 ID 搜索", 0);
    label(448, 88, 158, 42, 18, categories[category], NEXT_CATEGORY);
    label(616, 88, 168, 42, 18, "清空关键词", CLEAR);
    unsigned shown = 0;
    for (unsigned i = 0; i < count && shown < 4; ++i) {
        const ha_entity *entity = &entities[i];
        if (!matches_filters(entity)) continue;
        int y = 140 + (int)shown++ * 65;
        panel(16, y, 416, 58, 0x18212b);
        draw_icon(27, y + 17, entity_icon(entity), 0x18212b);
        card_label(58, y + 9, 236, 38, 20, entity->name[0] ? entity->name : entity->id, 0, 0x18212b, 0xf1f5f9);
        unsigned control = active == IDLE && next == IDLE && state_current() && control_allowed(entity) ? ENTITY_BASE + i : 0;
        if (control) button(302, y + 7, 118, 44, 18, entity_state_label(entity), control, BUTTON_OPTION);
        else card_label(302, y + 7, 118, 44, 18, entity_state_label(entity), 0, 0x18212b, 0x94a3b8);
    }
    if (!shown) label(26, 165, 395, 42, 20, "未找到设备", 0);
    for (unsigned i = 0; search_keys[i]; ++i) {
        unsigned key_index = 0;
        while (keys[key_index] != search_keys[i]) ++key_index;
        const char key[] = {search_keys[i], 0};
        label(448 + (int)(i % 7) * 48, 140 + (int)(i / 7) * 48, 44, 44, 19, key, KEY_BASE + key_index);
    }
    label(448, 429, 112, 38, 18, "退格", BACKSPACE);
    label(16, 414, 160, 50, 20, "返回首页", RETURN_HOME);
    label(186, 414, 246, 50, 20, "查看筛选结果", SEARCH_DONE);
}

static void render_control_result(void) {
    const uint32_t surface = 0x18212b;
    const char *message = feedback == CONTROL_PENDING ? "正在执行并等待回读" :
        feedback == CONTROL_VERIFIED ? (requested_scene == 2 ? "HA 已确认脚本启动" :
            requested_scene ? "HA 已更新场景触发记录" :
            cover_command ? "窗帘状态已核对" : climate_change ? "空调参数已核对" :
            vacuum_command ? "扫地机器人状态已核对" : requested_humidity >= 0 ? "目标湿度已核对" :
            requested_oscillation >= 0 ? "摇头状态已核对" :
            requested_kelvin ? "色温已核对" : requested_color ? "颜色已核对" :
            requested_level ? (requested_fan ? "风速已核对" : "亮度已调整，回读一致") :
            requested_on ? "已开启，回读一致" : "已关闭，回读一致") :
        feedback == CONTROL_DIFFERS ? "实际状态与请求不一致" : "控制结果未确认";
    uint32_t color = feedback == CONTROL_PENDING ? 0xf59e0b :
        feedback == CONTROL_VERIFIED ? 0x22c55e : 0xef4444;
    panel(100, 104, 600, 330, surface);
    panel(124, 133, 8, 36, color);
    card_label(144, 126, 532, 50, 30, message, 0, surface, 0xf1f5f9);
    card_label(124, 192, 552, 44, 22, control_target, 0, surface, 0xf1f5f9);
    if (feedback == CONTROL_UNKNOWN)
        card_label(124, 246, 552, 38, 18, "请先查看当前状态。应用不会自动重发指令。", 0, surface, 0x94a3b8);
    if (feedback != CONTROL_PENDING)
        button(260, 344, 280, 68, 22, "返回设备列表", DISMISS_RESULT,
               feedback == CONTROL_VERIFIED ? BUTTON_VERIFIED : BUTTON_SECONDARY);
    else if (cover_command && cover_command != HA_COVER_STOP && selected >= 0 &&
             next == VERIFY_STATE && active == IDLE && ha_cover_moving(&entities[selected]) &&
             (entities[selected].cover_features & HA_COVER_STOP))
        button(260, 344, 280, 68, 22, "改为停止窗帘", COVER_STOP_WHILE_MOVING, BUTTON_DANGER);
    else button(260, 344, 280, 68, 22, "执行中", 0, BUTTON_WAITING);
}

static void render_cover_confirmation(const ha_entity *entity) {
    const uint32_t surface = 0x18212b;
    char current[72], selected_action[72];
    char *end = copy(copy(current, "当前状态  "), entity_state_label(entity));
    if (entity->cover_position >= 0) copy(digits(copy(end, "  "), (unsigned)entity->cover_position), "%");
    const char *description = cover_command == HA_COVER_OPEN ? "打开窗帘" :
        cover_command == HA_COVER_CLOSE ? "关闭窗帘" : cover_command == HA_COVER_STOP ? "停止移动" : "选择窗帘操作";
    if (cover_command == HA_COVER_POSITION)
        copy(digits(copy(selected_action, "开合位置设为 "), cover_position), "%");
    else copy(selected_action, description);
    panel(100, 104, 600, 330, surface);
    card_label(124, 122, 552, 44, 27, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
    card_label(124, 172, 552, 30, 18, current, 0, surface, 0x94a3b8);
    const unsigned operations[] = {HA_COVER_OPEN, HA_COVER_CLOSE, HA_COVER_STOP};
    const char *const labels[] = {"打开", "关闭", "停止"};
    for (unsigned i = 0; i < 3; ++i) {
        unsigned operation = operations[i];
        if (!(entity->cover_features & operation)) continue;
        int available = operation != HA_COVER_STOP || ha_cover_moving(entity);
        dawan_ui_node *stop = button(124 + (int)i * 185, 210, 170, 46, 20, labels[i], available ? COVER_OPEN + i : 0,
                                    !available ? BUTTON_DISABLED : cover_command == operation ? BUTTON_SELECTED : BUTTON_OPTION);
        if (available && operation == HA_COVER_STOP && cover_command != operation)
            stop->border = 0xf59e0b;
    }
    if (entity->cover_features & HA_COVER_POSITION) {
        for (unsigned i = 0; i < 4; ++i) {
            button(124 + (int)i * 140, 266, 126, 44, 19, brightness_labels[i], LEVEL_BASE + i,
                   cover_command == HA_COVER_POSITION && cover_position == brightness_presets[i] ? BUTTON_SELECTED : BUTTON_OPTION);
        }
    }
    card_label(124, 315, 552, 26, 18, selected_action, 0, surface, 0x94a3b8);
    label(124, 353, 264, 59, 22, "取消", CANCEL_CONTROL);
    button(412, 353, 264, 59, 22, "确认", cover_command ? CONFIRM_CONTROL : 0,
           cover_command ? BUTTON_PRIMARY : BUTTON_DISABLED);
}

static void render_climate_confirmation(const ha_entity *entity) {
    const uint32_t surface = 0x18212b;
    char data[112], change[70];
    char *end = temperature_text(copy(data, "当前 "), entity->climate_current);
    end = temperature_text(copy(end, "  /  设定 "), entity->climate_target);
    copy(end, entity->climate_unit == 'C' ? " °C" : entity->climate_unit == 'F' ? " °F" : "（HA 单位）");
    if (climate_change == CLIMATE_MODE) copy(copy(change, "将切换至 "), climate_labels[climate_mode]);
    else if (climate_change == CLIMATE_TEMPERATURE) temperature_text(copy(change, "目标温度 "), climate_value);
    else copy(change, "请选择目标温度或工作模式");
    panel(100, 104, 600, 330, surface);
    card_label(124, 120, 552, 40, 25, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
    if (climate_range_open) {
        int low = climate_change == CLIMATE_RANGE ? climate_low : entity->climate_low;
        int high = climate_change == CLIMATE_RANGE ? climate_high : entity->climate_high;
        int step = entity->climate_step;
        end = temperature_text(copy(data, "下限 "), low);
        end = temperature_text(copy(end, "  /  上限 "), high);
        copy(end, entity->climate_unit == 'C' ? " °C" : entity->climate_unit == 'F' ? " °F" : "");
        label(124, 194, 264, 40, 19, "返回工作模式", CLIMATE_FAN_BACK);
        if (ha_climate_range_available(entity)) {
            if (low - step >= entity->climate_min) label(124, 242, 264, 43, 19, "降低下限", RANGE_LOW_DOWN);
            if (low + step < high) label(412, 242, 264, 43, 19, "提高下限", RANGE_LOW_UP);
            if (high - step > low) label(124, 290, 264, 43, 19, "降低上限", RANGE_HIGH_DOWN);
            if (high + step <= entity->climate_max) label(412, 290, 264, 43, 19, "提高上限", RANGE_HIGH_UP);
        }
        copy(change, "确认后同时提交上限和下限");
    } else if (climate_fan_open) {
        char name[HA_CLIMATE_FAN_SIZE];
        ha_climate_fan_name(entity->climate_fan, name);
        copy(copy(data, "当前风速 "), name[0] ? name : "未上报");
        label(124, 194, 264, 40, 19, "返回温度和工作模式", CLIMATE_FAN_BACK);
        if (climate_fan_first) label(412, 194, 125, 40, 19, "上一页", CLIMATE_FAN_PREV);
        if (climate_fan_first + CLIMATE_FAN_PAGE_SIZE < entity->climate_fan_count)
            label(551, 194, 125, 40, 19, "下一页", CLIMATE_FAN_NEXT);
        for (unsigned row = 0; row < CLIMATE_FAN_PAGE_SIZE && climate_fan_first + row < entity->climate_fan_count; ++row) {
            unsigned i = climate_fan_first + row;
            ha_climate_fan_name(entity->climate_fan_modes[i], name);
            button(124 + (int)(row % 2) * 288, 242 + (int)(row / 2) * 48, 264, 44, 19, name, CLIMATE_FAN_BASE + i,
                   climate_change == CLIMATE_FAN && same(climate_fan_choice, entity->climate_fan_modes[i]) ?
                   BUTTON_SELECTED : BUTTON_OPTION);
        }
        ha_climate_fan_name(climate_fan_choice, name);
        if (climate_change == CLIMATE_FAN) copy(copy(change, "将设置风速 "), name);
        else copy(change, "请选择风速");
    } else {
        int target = climate_change == CLIMATE_TEMPERATURE ? climate_value : entity->climate_target;
        if (ha_climate_temperature_available(entity)) {
            unsigned down = target - entity->climate_step >= entity->climate_min ? CLIMATE_DOWN : 0;
            unsigned up = target + entity->climate_step <= entity->climate_max ? CLIMATE_UP : 0;
            button(124, 194, 123, 44, 20, "降温", down, down ? BUTTON_OPTION : BUTTON_DISABLED);
            button(255, 194, 123, 44, 20, "升温", up, up ? BUTTON_OPTION : BUTTON_DISABLED);
        }
        if (entity->climate_fan_count && !same(entity->state, "off"))
            label(549, 194, 127, 44, 20, "风速设置", CLIMATE_FAN_OPEN);
        if (ha_climate_range_available(entity))
            label(412, 194, 127, 44, 20, "温度范围", CLIMATE_RANGE_VIEW);
        unsigned visible = 0;
        for (unsigned i = 0; i < HA_CLIMATE_MODE_COUNT; ++i) {
            if (!(entity->climate_modes & (1u << i))) continue;
            button(124 + (int)(visible % 4) * 140, 242 + (int)(visible / 4) * 48, 126, 44, 19,
                   climate_labels[i], CLIMATE_MODE_BASE + i,
                   climate_change == CLIMATE_MODE && climate_mode == i ? BUTTON_SELECTED : BUTTON_OPTION);
            ++visible;
        }
    }
    card_label(124, 161, 552, 32, 19, data, 0, surface, 0x94a3b8);
    card_label(124, 338, 552, 24, 18, change, 0, surface, 0x94a3b8);
    label(124, 367, 264, 48, 21, "取消", CANCEL_CONTROL);
    button(412, 367, 264, 48, 21, "确认", climate_change ? CONFIRM_CONTROL : 0,
           climate_change ? BUTTON_PRIMARY : BUTTON_DISABLED);
}

static void render_appliance_confirmation(const ha_entity *entity) {
    const uint32_t surface = 0x18212b;
    panel(100, 104, 600, 330, surface);
    card_label(124, 120, 552, 40, 25, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
    if (ha_is_vacuum(entity)) {
        card_label(124, 161, 552, 32, 19, entity_state_label(entity), 0, surface, 0x94a3b8);
        for (unsigned i = 0; i < sizeof(vacuum_features) / sizeof(vacuum_features[0]); ++i) {
            if (!permits_vacuum(entity, i + 1)) continue;
            button(124 + (int)(i % 2) * 288, 206 + (int)(i / 2) * 54, 264, 46, 20, vacuum_labels[i], VACUUM_BASE + i,
                   vacuum_command == i + 1 ? BUTTON_SELECTED : BUTTON_OPTION);
        }
        card_label(124, 324, 552, 36, 19, vacuum_command ? vacuum_labels[vacuum_command - 1] : "请选择清扫操作",
                   0, surface, 0x94a3b8);
    } else {
        char value[112];
        char *out = copy(copy(value, entity_state_label(entity)), "   当前湿度 ");
        out = entity->humidity_current < 0 ? copy(out, "—") : copy(digits(out, entity->humidity_current), "%");
        out = copy(out, "   目标 ");
        int target = requested_humidity >= 0 ? requested_humidity : entity->humidity_target;
        if (target < 0) copy(out, "—");
        else copy(digits(out, target), "%");
        card_label(124, 161, 552, 32, 19, value, 0, surface, 0x94a3b8);
        if (humidity_available(entity)) {
            if (target - entity->humidity_step >= entity->humidity_min)
                label(124, 220, 125, 48, 19, "降低湿度", HUMIDITY_DOWN);
            if (target + entity->humidity_step <= entity->humidity_max)
                label(259, 220, 125, 48, 19, "提高湿度", HUMIDITY_UP);
        }
        label(412, 220, 264, 48, 19, requested_on ? "选择开启" : "选择关闭", HUMIDITY_POWER);
        card_label(124, 324, 552, 36, 19, requested_humidity >= 0 ? "将调整目标湿度" :
                   requested_on ? "将开启设备" : "将关闭设备", 0, surface, 0x94a3b8);
    }
    label(124, 367, 264, 48, 21, "取消", CANCEL_CONTROL);
    unsigned confirm = !ha_is_vacuum(entity) || vacuum_command ? CONFIRM_CONTROL : 0;
    button(412, 367, 264, 48, 21, "确认", confirm, confirm ? BUTTON_PRIMARY : BUTTON_DISABLED);
}

static void all_devices(void) {
    favorites_only = show_hidden = show_environment = home_options = search_editor = 0;
    xiaomi_only = type_menu = 0;
    connection_prompt = room_browser = unknown_room = 0;
    category = first = room_first = 0;
    room_filter[0] = query[0] = 0;
    selected = detail = -1;
}

static void render_rooms(void) {
    unsigned total = live_area_count();
    label(20, 88, 570, 45, 25, "房间", 0);
    label(605, 88, 175, 45, 20, "返回首页", RETURN_HOME);
    if (room_first >= total) room_first = 0;
    for (unsigned i = room_first; i < total && i < room_first + 6; ++i) {
        unsigned slot = i - room_first;
        char text[96];
        unsigned devices = 0;
        for (unsigned j = 0; j < count; ++j)
            if (hidden_index(entities[j].id) < 0 && same(live_area_id(j), live_area_key(i))) ++devices;
        char *end = copy(copy(text, live_area_name(i)), " · ");
        copy(digits(end, devices), " 项");
        label(20 + 255 * (slot % 3), 155 + 105 * (slot / 3), 244, 85, 20, text, ROOM_BASE + i);
    }
    if (!total) label(20, 165, 750, 50, 21, "尚未读取到 HA 房间，可查看归属未知的设备。", 0);
    if (room_first) label(20, 412, 150, 48, 19, "上一页", ROOM_PREV);
    if (room_first + 6 < total) label(182, 412, 150, 48, 19, "下一页", ROOM_NEXT);
    label(390, 412, 385, 48, 19, "未分配或归属未知的设备", ROOM_UNKNOWN);
}

static void render_profiles(void) {
    if (profile_action) {
        int remove = profile_action >= REMOVE_A;
        unsigned slot = remove ? profile_action - REMOVE_A : profile_action - SAVE_A;
        label(36, 104, 740, 42, 24, remove ? "忘记此连接及其本机令牌？" : "记住此连接并在启动时自动连接？", 0);
        label(36, 158, 720, 36, 20, slot_titles[slot], 0);
        label(36, 202, 730, 38, 20, remove ? profiles.slots[slot].address : endpoint, 0);
        label(36, 256, 740, 44, 18, remove ? "保留当前会话。可在 HA 中撤销令牌。" :
              "将覆盖此位置。设备凭据区按应用隔离，未确认静态加密。", 0);
        label(36, 350, 330, 60, 21, "取消", PROFILE_CANCEL);
        button(408, 350, 340, 60, 21, remove ? "确认忘记" : "记住并自动连接", PROFILE_CONFIRM,
               remove ? BUTTON_DANGER : BUTTON_PRIMARY);
        return;
    }
    label(20, 90, 740, 42, 24, "管理连接", 0);
    for (unsigned i = 0; i < 2; ++i) {
        int y = 146 + 104 * i;
        int saved = profiles.slots[i].address[0] != 0;
        label(20, y, 100, 36, 20, slot_titles[i], 0);
        label(120, y, 650, 36, 19, saved ? profiles.slots[i].address : "空闲", 0);
        if (saved && !profiles_locked) {
            label(20, y + 38, 205, 46, 18, profiles.automatic == i + 1 ? "连接 · 自动" : "连接", USE_A + i);
            label(235, y + 38, 160, 46, 18, "忘记", REMOVE_A + i);
        }
        if (page == DASHBOARD && online && !http_session && !profiles_locked)
            label(408, y + 38, 345, 46, 18, saved ? "用当前连接覆盖" : "记住当前连接", SAVE_A + i);
    }
    label(20, 393, 330, 54, 20, "返回", DETAIL_BACK);
    if (page == DASHBOARD) label(370, 393, 390, 54, 20, "配置其他服务器", SETTINGS);
}

static void render_dashboard(void) {
    if (feedback != CONTROL_NONE) {
        render_control_result();
        return;
    }
    if (type_menu) {
        label(16, 90, 480, 44, 23, "选择设备类型", 0);
        label(610, 88, 174, 44, 19, "返回", TYPE_BACK);
        for (unsigned i = 0; i < sizeof(categories) / sizeof(*categories); ++i)
            button(16 + (i % 4) * 194, 150 + (i / 4) * 78, 184, 64, 20,
                   categories[i], TYPE_BASE + i, i == category ? BUTTON_SELECTED : BUTTON_OPTION);
        return;
    }
    if (connection_prompt) {
        label(120, 150, 570, 65, 23, "配置其他服务器将结束当前会话，已记住的连接可再次使用。", 0);
        label(120, 296, 260, 65, 20, "返回首页", RETURN_HOME);
        label(415, 296, 260, 65, 20, "确认更换连接", CHANGE_CONNECTION);
        return;
    }
    if (room_browser) { render_rooms(); return; }
    if (search_editor) {
        render_search();
        return;
    }
    if (home_options) {
        const uint32_t surface = 0x18212b;
        panel(100, 104, 600, 330, surface);
        card_label(124, 126, 552, 44, 25, "首页设置", 0, surface, 0xf1f5f9);
        label(124, 190, 264, 52, 20, refresh_labels[refresh_preference], REFRESH_INTERVAL);
        label(412, 190, 264, 52, 20, home_favorites ? "默认显示收藏" : "默认显示全部", DEFAULT_HOME);
        label(124, 255, 264, 52, 20, show_hidden ? "返回普通设备" : "管理隐藏设备", SHOW_HIDDEN);
        label(412, 255, 264, 52, 20, show_environment ? "返回设备列表" : "查看环境与能耗", SHOW_ENVIRONMENT);
        label(124, 322, 552, 40, 18, "管理连接 · 记住或切换 HA", MANAGE);
        label(124, 370, 552, 46, 20, "返回", DETAIL_BACK);
        return;
    }
    if (detail >= 0 && (unsigned)detail < count) {
        const uint32_t surface = 0x18212b;
        const ha_entity *entity = &entities[detail];
        char data[160];
        panel(100, 104, 600, 330, surface);
        card_label(124, 120, 552, 40, 25, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
        char *end = copy(copy(data, "状态  "), entity_state_label(entity));
        if (entity->unit[0]) copy(copy(end, " "), entity->unit);
        card_label(124, 161, 552, 32, 19, data, 0, surface, 0x94a3b8);
        copy(copy(data, "房间  "), live_room(detail)[0] ? live_room(detail) : "未分配或不可读取");
        card_label(124, 193, 552, 32, 19, data, 0, surface, 0x94a3b8);
        const char *stamp = entity->last_updated[0] ? entity->last_updated : "未上报";
        copy(copy(data, "上次完整读取的 HA 时间  "), stamp);
        card_label(124, 225, 552, 32, 17, data, 0, surface, 0x94a3b8);
        unsigned related = 0;
        for (unsigned i = 0; i < count && related < 2; ++i) {
            if (i == (unsigned)detail || !live_same_device(detail, i) ||
                !(same(entities[i].device_class, "power") || same(entities[i].device_class, "energy"))) continue;
            copy(copy(copy(copy(data, same(entities[i].device_class, "power") ? "功率  " : "能耗  "),
                           entity_state_label(&entities[i])), " "), entities[i].unit);
            card_label(124, 254 + (int)related++ * 25, 552, 26, 17, data, 0, surface, 0x94a3b8);
        }
        int star = favorite_index(entity->id);
        if (favorites_ready && active == IDLE && next == IDLE) {
            if (star > 0) label(124, 310, 125, 44, 18, "收藏前移", DETAIL_UP);
            if (star >= 0 && (unsigned)(star + 1) < favorite_count)
                label(259, 310, 125, 44, 18, "收藏后移", DETAIL_DOWN);
            label(412, 310, 264, 44, 18, hidden_index(entity->id) >= 0 ? "恢复显示" : "隐藏设备", DETAIL_HIDE);
        }
        label(124, 370, 552, 46, 20, "返回", DETAIL_BACK);
        return;
    }
    if (selected >= 0 && (unsigned)selected < count) {
        const ha_entity *entity = &entities[selected];
        if (ha_is_cover(entity)) {
            render_cover_confirmation(entity);
            return;
        }
        if (ha_is_climate(entity)) {
            render_climate_confirmation(entity);
            return;
        }
        if (ha_is_humidifier(entity) || ha_is_vacuum(entity)) {
            render_appliance_confirmation(entity);
            return;
        }
        panel(100, 104, 600, 330, 0x18212b);
        card_label(124, 128, 552, 44, 30, entity->name[0] ? entity->name : entity->id, 0, 0x18212b, 0xf1f5f9);
        char change[64];
        if (requested_scene) copy(change, requested_scene == 2 ? "即将运行此脚本" : "即将触发此场景");
        else if (requested_oscillation >= 0) copy(change, requested_oscillation ? "即将开启摇头" : "即将关闭摇头");
        else if (requested_kelvin) copy(digits(copy(change, "即将开启并设为 "), requested_kelvin), " K");
        else if (requested_color) copy(copy(change, "即将开启并设为 "), color_labels[requested_color - 1]);
        else if (requested_level)
            copy(digits(copy(change, requested_fan ? "风速将设为 " : "即将开启并设为 "), requested_level), "%");
        else copy(change, requested_on ? "即将开启此设备" : "即将关闭此设备");
        card_label(124, 190, 552, 38, 22, change, 0, 0x18212b, 0xf1f5f9);
        char current[72];
        if (requested_scene) copy(current, "自动化步骤可能同时更改多个设备。");
        else copy(copy(current, "当前状态  "), entity_state_label(entity));
        int oscillation_control = requested_fan && same(entity->state, "on") && entity->oscillating >= 0;
        int light_settings = entity->min_kelvin || entity->supports_rgb;
        card_label(124, 233, oscillation_control || light_settings ? 270 : 552, 38, 18, current, 0, 0x18212b, 0x94a3b8);
        if (oscillation_control) {
            button(416, 230, 260, 44, 20, entity->oscillating ? "选择关闭摇头" : "选择开启摇头", OSCILLATION,
                   requested_oscillation >= 0 ? BUTTON_SELECTED : BUTTON_OPTION);
        }
        if (light_settings) {
            const char *tab = light_setting == LIGHT_KELVIN ? "色温 · 切换选项" :
                light_setting == LIGHT_COLOR ? "颜色 · 切换选项" : "亮度 · 切换选项";
            label(416, 230, 260, 44, 20, tab, LIGHT_SETTING);
        }
        unsigned fan_levels[4];
        unsigned level_count = light_setting == LIGHT_KELVIN ? kelvin_choices(entity) :
            light_setting == LIGHT_COLOR ? (entity->supports_rgb ? 4 : 0) :
            entity->dimmable ? 4 : ha_fan_speeds(entity, fan_levels);
        for (unsigned i = 0; i < level_count; ++i) {
            char value_label[12];
            const char *option = value_label;
            unsigned value = 0, chosen;
            if (light_setting == LIGHT_KELVIN) {
                value = kelvin_value(entity, i, level_count);
                copy(digits(value_label, value), " K");
                chosen = value == requested_kelvin;
            } else if (light_setting == LIGHT_COLOR) {
                option = color_labels[i];
                chosen = i + 1 == requested_color;
            } else {
                value = entity->dimmable ? brightness_presets[i] : fan_levels[i];
                if (entity->dimmable) option = brightness_labels[i];
                else copy(digits(value_label, value), "%");
                chosen = value == requested_level;
            }
            int x = 124 + (int)i * 140;
            button(x, 283, 126, 50, 20, option, LEVEL_BASE + i, chosen ? BUTTON_SELECTED : BUTTON_OPTION);
            if (light_setting == LIGHT_COLOR) panel(x + 99, 303, 16, 10, colors[i]);
        }
        label(124, 344, 264, 68, 22, "取消", CANCEL_CONTROL);
        button(412, 344, 264, 68, 22, requested_scene ? "确认触发" : requested_oscillation >= 0 ? "确认摇头" :
              requested_kelvin ? "确认色温" : requested_color ? "确认颜色" :
              requested_level ? (requested_fan ? "确认风速" : "确认亮度") :
              requested_on ? "确认开启" : "确认关闭", CONFIRM_CONTROL, BUTTON_PRIMARY);
        return;
    }
    label(456, 8, 104, 44, 18, "搜索", SEARCH);
    label(568, 8, 104, 44, 18, online ? "刷新" : "重连", REFRESH);
    label(680, 8, 104, 44, 18, "设置", HOME_OPTIONS);
    int in_room = room_filter[0] || unknown_room;
    int overview = !in_room && !xiaomi_only && !favorites_only && !show_environment && !show_hidden &&
                   !query[0] && !category;
    button(16, 88, 132, 46, 20, "全部设备", RETURN_HOME, overview ? BUTTON_SELECTED : BUTTON_SECONDARY);
    button(158, 88, 122, 46, 20, "米家", XIAOMI, xiaomi_only ? BUTTON_SELECTED : BUTTON_SECONDARY);
    button(290, 88, 122, 46, 20, "房间", NEXT_ROOM, in_room ? BUTTON_SELECTED : BUTTON_SECONDARY);
    button(422, 88, 122, 46, 20, "收藏", SHOW_FAVORITES, favorites_only ? BUTTON_SELECTED : BUTTON_SECONDARY);
    button(554, 88, 230, 46, 19, categories[category], TYPE_MENU, category ? BUTTON_SELECTED : BUTTON_OPTION);
    unsigned total = rendered_count();
    if (first >= total && (!xiaomi_only || live_sources_ready())) first = 0;
    unsigned visible = 0, skip = first;
    if (!total) {
        if (xiaomi_only && !category && !query[0]) {
            const char *reason = !live_sources_ready() ? "尚未取得集成来源，请检查实时连接或查看全部设备。" :
                                 "已载入的可见实体中没有识别到米家来源，请查看全部设备。";
            label(20, 180, 760, 48, 20, reason, 0);
        } else if ((room_filter[0] || unknown_room) && active != READ_LIST && next != READ_LIST)
            label(20, 160, 755, 48, 21, "这个房间暂无已载入的可见设备。", 0);
        else if (active == READ_LIST || next == READ_LIST) {
            label(20, 160, 740, 45, 22, "正在同步设备状态…", 0);
        } else if (count) {
            label(20, 160, 740, 45, 22, "没有符合条件的设备", 0);
            label(20, 223, 224, 48, 20, "清除筛选条件", CLEAR_FILTERS);
        } else label(20, 160, 740, 45, 22, online ? "暂无支持的设备" : "连接未就绪，请检查设置", 0);
    }
    unsigned ordered_count = favorites_only && !show_hidden ? favorite_count : count;
    for (unsigned order = 0; order < ordered_count && visible < VISIBLE_ROWS; ++order) {
        unsigned i = dashboard_order(order);
        if (i >= count) continue;
        ha_entity *entity = &entities[i];
        int favorite = favorite_index(entity->id);
        if (!matches_filters(entity)) continue;
        if (skip) { --skip; continue; }
        int x = 16 + (int)(visible % 3) * 260;
        int y = 148 + (int)(visible++ / 3) * 134;
        int on = same(entity->state, "on");
        int unavailable = same(entity->state, "unavailable") || same(entity->state, "unknown");
        int running = on || same(entity->state, "cleaning") || same(entity->state, "open") ||
                      (ha_is_climate(entity) && !same(entity->state, "off") && !unavailable);
        uint32_t surface = !online || unavailable ? 0x141a20 : running ? 0x183735 : 0x1b242e;
        panel(x, y, 248, 122, surface);
        dawan_ui_node *tile = &nodes[node_count - 1];
        tile->radius = 16;
        tile->border_width = 1;
        tile->border = online && running ? 0x29776d : 0x283543;
        panel(x + 5, y + 5, 238, 55, surface);
        nodes[node_count - 1].action = DETAIL_BASE + i;
        nodes[node_count - 1].flags = DAWAN_CLICKABLE;
        draw_icon(x + 12, y + 16, entity_icon(entity), surface);
        card_label(x + 46, y + 5, 190, 31, 20, entity->name[0] ? entity->name : entity->id,
                   0, surface, 0xf1f5f9);
        char context[100];
        const char *source = live_xiaomi_source(i);
        char *suffix = copy(context, source);
        if (*source && live_room(i)[0]) suffix = copy(suffix, " · ");
        copy(suffix, live_room(i));
        card_label(x + 46, y + 35, 190, 26, 16, context[0] ? context : "查看详情", 0,
                   surface, source[0] ? 0xfbbf64 : 0x94a3b8);
        unsigned control = !show_hidden && active == IDLE && next == IDLE && state_current() && control_allowed(entity) ? ENTITY_BASE + i : 0;
        char reading[96];
        char *end = copy(reading, entity_state_label(entity));
        if (entity->unit[0] && !unavailable) copy(copy(end, " "), entity->unit);
        if (control) button(x + 12, y + 65, 135, 46, 18, reading, control, on ? BUTTON_SELECTED : BUTTON_OPTION);
        else card_label(x + 12, y + 65, 135, 46, 18, reading, 0, surface,
                        !online || unavailable ? 0x94a3b8 : 0xf1f5f9);
        unsigned star = favorites_ready && active == IDLE && next == IDLE ? FAVORITE_BASE + i : 0;
        button(x + 157, y + 65, 78, 46, 18, favorite >= 0 ? "已收藏" : "收藏",
               star, !star ? BUTTON_DISABLED : favorite >= 0 ? BUTTON_SELECTED : BUTTON_OPTION);
    }
    if (first) label(16, 414, 160, 50, 18, "上一页", PREVIOUS);
    if (first + VISIBLE_ROWS < total) label(188, 414, 160, 50, 18, "下一页", NEXT);
    if (xiaomi_only && !live_sources_ready()) return;
    char summary[96];
    char *end = digits(summary, total);
    end = copy(end, " 项");
    if (total) {
        end = digits(copy(end, "    第 "), first / VISIBLE_ROWS + 1);
        end = digits(copy(end, " / "), (total + VISIBLE_ROWS - 1) / VISIBLE_ROWS);
        end = copy(end, " 页");
    }
    if (limited) copy(end, " · 缓存已满");
    label(365, 420, 415, 42, 18, summary, 0);
}

static void render(const dawan_app_host *host) {
    node_count = 0;
    dawan_ui_node *background = &nodes[node_count++];
    wipe(background, sizeof(*background));
    background->size = sizeof(*background);
    background->kind = DAWAN_BOX;
    background->width = 800; background->height = 480;
    background->background = 0x0f141a; background->opacity = 255;
    const char *title = "大万 Smart Home";
    if (page == DASHBOARD && !room_browser) {
        title = "家庭总览";
        if (xiaomi_only) title = "米家设备";
        else if (show_hidden) title = "隐藏设备";
        else if (show_environment) title = "环境与能耗";
        else if (unknown_room) title = "归属未知的设备";
        else if (room_filter[0]) {
            for (unsigned i = 0; i < live_area_count(); ++i)
                if (same(room_filter, live_area_key(i))) title = live_area_name(i);
        } else if (favorites_only) title = "我的收藏";
        else if (query[0] || category) title = "筛选结果";
        else if (limited) title = "全部设备 · 已载入 512 项";
    }
    label(16, 13, 428, 35, 28, title, 0);
    char freshness[112];
    if (page == DASHBOARD && !online && latest_sync && now >= latest_sync) {
        uint64_t elapsed = now - latest_sync;
        unsigned minutes = (elapsed > UINT32_MAX ? UINT32_MAX : (uint32_t)elapsed) / 60000u;
        char *out = copy(freshness, "离线 · 上次同步 ");
        copy(minutes ? digits(out, minutes) : copy(out, "不到 1"), " 分钟前");
        label(20, 53, 760, 32, 18, freshness, 0);
    } else label(20, 53, 760, 32, 18, notice, 0);
    if (profile_menu) {
        render_profiles();
    } else if (page == SETUP) {
        if (active == IDLE && next == IDLE) label(574, 8, 204, 44, 19, "管理连接", MANAGE);
        button(20, 86, 174, 34, 19, "服务器地址", EDIT_ENDPOINT, edit_token ? BUTTON_SECONDARY : BUTTON_SELECTED);
        button(204, 86, 159, 34, 19, "访问令牌", EDIT_TOKEN, edit_token ? BUTTON_SELECTED : BUTTON_SECONDARY);
        if (next == IDLE && active == IDLE && endpoint[0]) label(377, 86, 139, 34, 19, "清除地址", FORGET_PROFILE);
        if (next == IDLE && active == IDLE) label(530, 86, 248, 34, 19, "从电脑配置", PAIR_FROM_PC);
        label(20, 126, 760, 33, 19, edit_token ? (authorization[7] ? "令牌已输入（隐藏）" : "请输入令牌（隐藏）") : endpoint, 0);
        keyboard();
        if (next == IDLE && active == IDLE) button(550, 429, 228, 37, 19, "连接", CONNECT, BUTTON_PRIMARY);
        if (next == IDLE && active == IDLE && authorization[7]) label(395, 429, 140, 37, 19, "清除令牌", CLEAR_TOKEN);
        if (forget_confirm || http_confirm) {
            node_count = 3;
            panel(100, 104, 600, 330, 0x18212b);
            card_label(124, 136, 552, 44, 25, forget_confirm ? "解除 Home Assistant 绑定" : "使用局域网 HTTP",
                       0, 0x18212b, 0xf1f5f9);
            card_label(124, 205, 552, 38, 19, forget_confirm ? "清除当前地址和临时设置。保存的连接请在管理连接中忘记。" :
                       "HTTP 会明文传输令牌。仅在可信局域网继续。", 0, 0x18212b, 0x94a3b8);
            label(124, 348, 264, 57, 21, "取消", DETAIL_BACK);
            button(412, 348, 264, 57, 21, forget_confirm ? "确认解除" : "本次允许 HTTP",
                   forget_confirm ? CONFIRM_FORGET : CONFIRM_HTTP, BUTTON_DANGER);
        }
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
    if (feedback == CONTROL_PENDING) feedback = CONTROL_UNKNOWN;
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

static int control_allowed(const ha_entity *entity) {
    return ha_service(entity) && (!(ha_is_scene(entity) || ha_is_script(entity)) ||
        (favorites_only && favorites_ready && favorite_index(entity->id) >= 0));
}

static int humidity_available(const ha_entity *entity) {
    return same(entity->state, "on") && entity->humidity_min >= 0 &&
        entity->humidity_target >= entity->humidity_min && entity->humidity_target <= entity->humidity_max &&
        entity->humidity_step > 0 && entity->humidity_min < entity->humidity_max;
}

static int permits_vacuum(const ha_entity *entity, unsigned command) {
    if (!command || command > sizeof(vacuum_features) / sizeof(vacuum_features[0]) ||
        !(entity->vacuum_features & vacuum_features[command - 1])) return 0;
    int cleaning = same(entity->state, "cleaning");
    int paused = same(entity->state, "paused");
    int returning = same(entity->state, "returning");
    int idle = same(entity->state, "idle"), docked = same(entity->state, "docked");
    if (command == 1) return idle || docked || paused;
    if (command == 2) return cleaning;
    if (command == 3) return cleaning || paused || returning;
    return cleaning || paused || idle;
}

static int vacuum_arrived(const ha_entity *entity) {
    if (vacuum_command == 1) return same(entity->state, "cleaning");
    if (vacuum_command == 2) return same(entity->state, "paused");
    if (vacuum_command == 3) return same(entity->state, "idle") || same(entity->state, "docked");
    return same(entity->state, "returning") || same(entity->state, "docked");
}

static int permits_fan_parameter(const ha_entity *entity) {
    if (requested_oscillation >= 0)
        return same(entity->state, "on") && entity->oscillating >= 0;
    unsigned levels[4];
    unsigned count = ha_fan_speeds(entity, levels);
    for (unsigned i = 0; i < count; ++i) if (levels[i] == requested_level) return 1;
    return 0;
}

static int cover_target_reached(const ha_entity *entity) {
    if (!ha_service(entity) || ha_cover_moving(entity)) return 0;
    switch (cover_command) {
        case HA_COVER_OPEN:
            return same(entity->state, "open") && (entity->cover_position < 0 || entity->cover_position == 100);
        case HA_COVER_CLOSE:
            return same(entity->state, "closed") && entity->cover_position <= 0;
        case HA_COVER_POSITION:
            return entity->cover_position == (int)cover_position;
        case HA_COVER_STOP:
            return same(entity->state, "open") || same(entity->state, "closed");
        default:
            return 0;
    }
}

static int permits_climate_change(const ha_entity *entity) {
    if (climate_change == CLIMATE_MODE)
        return climate_mode < HA_CLIMATE_MODE_COUNT && (entity->climate_modes & (1u << climate_mode));
    if (climate_change == CLIMATE_FAN) {
        if (same(entity->state, "off")) return 0;
        for (unsigned i = 0; i < entity->climate_fan_count; ++i)
            if (same(climate_fan_choice, entity->climate_fan_modes[i])) return 1;
        return 0;
    }
    if (climate_change == CLIMATE_RANGE)
        return ha_climate_range_available(entity) && climate_low >= entity->climate_min &&
            climate_high <= entity->climate_max && climate_low < climate_high &&
            (climate_low - entity->climate_low) % entity->climate_step == 0 &&
            (climate_high - entity->climate_high) % entity->climate_step == 0;
    return climate_change == CLIMATE_TEMPERATURE && ha_climate_temperature_available(entity) &&
        climate_value >= entity->climate_min && climate_value <= entity->climate_max &&
        (climate_value - entity->climate_target) % entity->climate_step == 0;
}

static int matches_climate_change(const ha_entity *entity) {
    if (climate_change == CLIMATE_MODE) return same(entity->state, ha_climate_mode(climate_mode));
    if (climate_change == CLIMATE_FAN) return same(entity->climate_fan, climate_fan_choice);
    if (climate_change == CLIMATE_RANGE) return entity->climate_low == climate_low && entity->climate_high == climate_high;
    return entity->climate_target == climate_value;
}

static void choose_entity(unsigned index) {
    if (index >= count || active != IDLE || next != IDLE || !state_current() ||
        hidden_index(entities[index].id) >= 0 || !control_allowed(&entities[index])) return;
    selected = (int)index;
    requested_on = same(entities[index].state, "off");
    requested_scene = ha_is_script(&entities[index]) ? 2 : ha_is_scene(&entities[index]);
    requested_fan = same(ha_service(&entities[index]), "fan");
    requested_oscillation = -1;
    requested_level = 0;
    requested_color = requested_kelvin = 0;
    cover_command = cover_position = 0;
    cover_read_at = cover_deadline = 0;
    climate_change = CLIMATE_NONE;
    climate_mode = 0;
    climate_value = HA_TEMP_UNKNOWN;
    climate_range_open = 0;
    climate_low = climate_high = HA_TEMP_UNKNOWN;
    requested_humidity = -1;
    vacuum_command = 0;
    climate_fan_open = 0;
    climate_fan_first = 0;
    climate_fan_choice[0] = 0;
    light_setting = LIGHT_LEVEL;
    wipe(scene_before, sizeof(scene_before));
    search_editor = 0;
}

static int valid_profiles(const connection_store *data) {
    if (data->version[0] != 'H' || data->version[1] != 'A' || data->version[2] != '0' ||
        data->version[3] != '1' || data->automatic > 2) return 0;
    for (unsigned i = 0; i < 2; ++i) {
        const saved_connection *c = &data->slots[i];
        if (c->address[sizeof(c->address)-1] || c->token[sizeof(c->token)-1]) return 0;
        if (!c->address[0] && !c->token[0] && data->automatic != i + 1) continue;
        if (!ha_endpoint_valid(c->address) || !ha_token_valid(c->token)) return 0;
    }
    return 1;
}

static void use_saved_connection(unsigned slot) {
    const saved_connection *saved = &profiles.slots[slot - 1];
    wipe(authorization, sizeof(authorization));
    copy(endpoint, saved->address);
    copy(authorization + 7, saved->token);
    current_slot = slot;
    http_session = settings_pending = switching_slot = profile_menu = 0;
    connect_to_ha();
}

static void enter_settings(void) {
    wipe(authorization, sizeof(authorization));
    online = 0;
    page = SETUP;
    selected = -1;
    settings_pending = 0;
    search_editor = 0;
    http_session = http_confirm = 0;
    current_slot = profile_menu = 0;
    favorites_key = session_stars;
    status("可从电脑配置，或在管理连接中选用已保存的服务器。");
}

static void finish_switch(void) {
    if (switching_slot) use_saved_connection(switching_slot);
    else enter_settings();
}

static void profile_failed(void) {
    wipe(&pending_profiles, sizeof(pending_profiles));
    profiles_locked = 1;
    after_profile_write = 0;
    status("未能核对凭据保存结果，请重启后检查管理连接。");
}

static void submit(const dawan_app_host *host) {
    const enum operation op = next;
    if (op == IDLE) return;
    if (op == VERIFY_STATE && cover_command && now < cover_read_at) return;
    dawan_job job = {
        .size = sizeof(job), .kind = DAWAN_HTTP, .timeout_ms = 6500, .response_limit = sizeof(response),
        .generation = host->ui.base.instance, .id = ++job_id,
        .url = "", .method = "", .header_name = "", .header_value = "", .key = ""
    };
    if (op >= LOAD_PROFILES && op <= VERIFY_PROFILES) {
        job.kind = op == WRITE_PROFILES ? DAWAN_SECRET_PUT : DAWAN_SECRET_GET;
        job.key = secret_key;
        if (op == WRITE_PROFILES) {
            job.body = (const uint8_t *)&pending_profiles;
            job.bytes = sizeof(pending_profiles);
        }
    } else if (op >= HOST_INFO && op <= FORGET_ENDPOINT) {
        job.kind = op == HOST_INFO ? DAWAN_HOST_INFO :
            op == SAVE_ENDPOINT || op == SAVE_FAVORITES || op == FORGET_ENDPOINT ? DAWAN_KV_PUT : DAWAN_KV_GET;
        if (op != HOST_INFO) job.key = op >= LOAD_FAVORITES && op <= VERIFY_FAVORITES ? favorites_key : endpoint_key;
        if (op == SAVE_ENDPOINT) {
            job.body = (const uint8_t *)endpoint;
            job.bytes = length(endpoint);
        } else if (op == FORGET_ENDPOINT) {
            job.body = (const uint8_t *)"-";
            job.bytes = 1;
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
        if (op == READ_CONTROL_START || op == VERIFY_STATE) copy(copy(route, "/api/states/"), entities[selected].id);
        if (op == SET_STATE) {
            const char *domain = ha_service(&entities[selected]);
            if (!domain || !control_allowed(&entities[selected]) ||
                (climate_change && !permits_climate_change(&entities[selected])) ||
                (vacuum_command && !permits_vacuum(&entities[selected], vacuum_command))) {
                next = IDLE;
                selected = -1;
                feedback = CONTROL_UNKNOWN;
                status("此设备当前无法控制。");
                return;
            }
            const char *service = climate_change == CLIMATE_MODE ? "/set_hvac_mode" :
                climate_change == CLIMATE_TEMPERATURE || climate_change == CLIMATE_RANGE ? "/set_temperature" :
                climate_change == CLIMATE_FAN ? "/set_fan_mode" :
                vacuum_command ? vacuum_routes[vacuum_command - 1] :
                requested_humidity >= 0 ? "/set_humidity" :
                cover_command == HA_COVER_OPEN ? "/open_cover" :
                cover_command == HA_COVER_CLOSE ? "/close_cover" :
                cover_command == HA_COVER_STOP ? "/stop_cover" :
                cover_command == HA_COVER_POSITION ? "/set_cover_position" :
                requested_oscillation >= 0 ? "/oscillate" :
                requested_fan && requested_level ? "/set_percentage" :
                requested_scene || requested_on || requested_level || requested_kelvin || requested_color ? "/turn_on" : "/turn_off";
            copy(copy(copy(route, "/api/services/"), domain), service);
            char *out = copy(copy(copy(body, "{\"entity_id\":\""), entities[selected].id), "\"");
            if (climate_change == CLIMATE_MODE)
                out = copy(copy(copy(out, ",\"hvac_mode\":\""), ha_climate_mode(climate_mode)), "\"");
            else if (climate_change == CLIMATE_TEMPERATURE)
                out = temperature_text(copy(out, ",\"temperature\":"), climate_value);
            else if (climate_change == CLIMATE_FAN)
                out = copy(copy(out, ",\"fan_mode\":"), climate_fan_choice);
            else if (climate_change == CLIMATE_RANGE) {
                out = temperature_text(copy(out, ",\"target_temp_low\":"), climate_low);
                out = temperature_text(copy(out, ",\"target_temp_high\":"), climate_high);
            } else if (requested_humidity >= 0)
                out = digits(copy(out, ",\"humidity\":"), requested_humidity);
            else if (cover_command == HA_COVER_POSITION) out = digits(copy(out, ",\"position\":"), cover_position);
            else if (requested_oscillation >= 0)
                out = copy(copy(out, ",\"oscillating\":"), requested_oscillation ? "true" : "false");
            else if (requested_level)
                out = digits(copy(out, requested_fan ? ",\"percentage\":" : ",\"brightness_pct\":"), requested_level);
            else if (requested_kelvin) out = digits(copy(out, ",\"color_temp_kelvin\":"), requested_kelvin);
            else if (requested_color) {
                unsigned rgb = colors[requested_color - 1];
                out = digits(copy(out, ",\"rgb_color\":["), rgb >> 16);
                out = digits(copy(out, ","), (rgb >> 8) & 255);
                out = copy(digits(copy(out, ","), rgb & 255), "]");
            }
            copy(out, "}");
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
    } else if (op == LOAD_PROFILES) {
        profiles_locked = 1;
        next = LOAD_ENDPOINT;
    } else if (op == WRITE_PROFILES || op == VERIFY_PROFILES) {
        next = after_profile_write == LOAD_FAVORITES ? LOAD_FAVORITES : IDLE;
        profile_failed();
    } else if (op == READ_LIST || op == READ_CONTROL_START || op == SET_STATE || op == VERIFY_STATE) {
        offline(op == SET_STATE ? "Control was not submitted. Refreshing connection." :
                "Request unavailable. Waiting to refresh.");
    } else if (forget_pending && (op == SAVE_FAVORITES || op == VERIFY_FAVORITES)) {
        forget_pending = 2;
        next = FORGET_ENDPOINT;
    } else if (forget_pending && (op == FORGET_ENDPOINT || op == LOAD_ENDPOINT)) {
        forget_pending = 0;
        status("会话已清除，未能核对本机绑定设置。");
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

static void publish_catalog(unsigned parsed, int partial) {
    int catalog_changed = count != parsed;
    for (unsigned i = 0; !catalog_changed && i < parsed; ++i)
        catalog_changed = !same(entities[i].id, staging[i].id);
    if (catalog_changed || !catalog_at) {
        live_reset_rooms(parsed);
        if (catalog_changed) {
            detail = -1;
            first = 0;
        }
    } else if (parsed && (now >= catalog_at || !live_sources_ready())) live_refresh_rooms();
    memcpy(entities, staging, parsed * sizeof(*entities));
    count = parsed;
    limited = partial;
    if (first >= rendered_count()) first = 0;
    page = DASHBOARD;
    online = 1;
    failures = 0;
    latest_sync = now;
    refresh_at = now + refresh_ms[refresh_preference];
    catalog_at = now + 120000;
    if (save_endpoint) {
        save_endpoint = 0;
        next = current_slot ? LOAD_FAVORITES : SAVE_ENDPOINT;
        if (current_slot && profiles.automatic != current_slot) {
            pending_profiles = profiles;
            pending_profiles.automatic = current_slot;
            after_profile_write = LOAD_FAVORITES;
            next = WRITE_PROFILES;
        }
    }
    if (now >= control_note_until) status(http_session ? "已连接 · HTTP 明文" : "已连接 · HTTPS");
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
            favorites_key = session_stars = environment == 1 ? "ha_prod_stars" : "ha_test_stars";
            production_store = environment == 1;
            secret_key = production_store ? "ha_prod_logins" : "ha_test_logins";
            next = LOAD_PROFILES;
        } else status("Required OneOS services are unavailable.");
    } else if (op == LOAD_PROFILES) {
        if (valid && result.bytes == sizeof(profiles)) {
            memcpy(&profiles, response, sizeof(profiles));
            if (!valid_profiles(&profiles)) {
                profiles_locked = 1;
                wipe(&profiles, sizeof(profiles));
            }
        } else if (result.bytes) profiles_locked = 1;
        if (profiles.automatic) use_saved_connection(profiles.automatic);
        else next = LOAD_ENDPOINT;
    } else if (op == WRITE_PROFILES) {
        if (valid) next = VERIFY_PROFILES;
        else {
            next = after_profile_write == LOAD_FAVORITES ? LOAD_FAVORITES : IDLE;
            profile_failed();
        }
    } else if (op == VERIFY_PROFILES) {
        int matched = valid && result.bytes == sizeof(pending_profiles);
        for (unsigned i = 0; matched && i < sizeof(pending_profiles); ++i)
            matched = response[i] == ((const uint8_t *)&pending_profiles)[i];
        next = after_profile_write == LOAD_FAVORITES ? LOAD_FAVORITES : IDLE;
        if (!matched) profile_failed();
        else {
            if (after_profile_write == SAVE_FAVORITES) {
                current_slot = pending_profiles.automatic;
                favorites_key = slot_stars(current_slot);
                if (favorites_ready) next = SAVE_FAVORITES;
            } else if (current_slot && !pending_profiles.slots[current_slot - 1].address[0]) {
                current_slot = 0;
                favorites_key = session_stars;
            }
            profiles = pending_profiles;
            wipe(&pending_profiles, sizeof(pending_profiles));
            after_profile_write = 0;
            control_note_until = now + 10000;
            status("连接设置已保存并核对。");
        }
    } else if (op == LOAD_ENDPOINT) {
        if (forget_pending) {
            int cleared = valid && result.bytes == 1 && response[0] == '-' && forget_pending == 1;
            forget_pending = 0;
            status(cleared ? "本机绑定已解除。" : "会话已清除，本机绑定设置未完全核对。");
            wipe(response, sizeof(response));
            return;
        }
        if (valid && result.bytes && result.bytes < sizeof(endpoint)) {
            memcpy(endpoint, response, result.bytes);
            endpoint[result.bytes] = 0;
            if (!ha_endpoint_valid(endpoint) && !ha_http_endpoint_valid(endpoint)) wipe(endpoint, sizeof(endpoint));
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
        if (page == DASHBOARD && !room_browser && !search_editor && !room_filter[0] && !unknown_room)
            favorites_only = home_favorites && favorite_count;
        favorites_ready = 1;
    } else if (op == SAVE_FAVORITES) {
        if (valid) next = VERIFY_FAVORITES;
        else if (forget_pending) {
            forget_pending = 2;
            next = FORGET_ENDPOINT;
        }
        else status("Favorites changed for this session. Save unverified.");
    } else if (op == VERIFY_FAVORITES) {
        size_t expected = encode_favorites();
        int matched = valid && result.bytes == expected;
        for (size_t i = 0; matched && i < expected; ++i)
            matched = response[i] == (uint8_t)favorite_record[i];
        wipe(favorite_record, sizeof(favorite_record));
        control_note_until = now + 15000;
        status(matched ? (profile_menu ? "连接和首页设置已保存。" : "首页设置已保存。") : "本次会话已更新，未能核对保存结果。");
        if (matched) report(&host->ui.base, 7922, "Favorites saved and read back");
        if (forget_pending) {
            if (!matched) forget_pending = 2;
            next = FORGET_ENDPOINT;
        }
    } else if (op == FORGET_ENDPOINT) {
        if (valid) next = LOAD_ENDPOINT;
        else {
            forget_pending = 0;
            status("会话已清除，未能保存解除绑定。");
        }
    } else if (result.status == 401 || result.status == 403) {
        wipe(authorization, sizeof(authorization));
        page = SETUP;
        online = 0;
        edit_token = 1;
        selected = -1;
        feedback = CONTROL_NONE;
        profile_menu = profile_action = current_slot = 0;
        favorites_key = session_stars;
        status("认证失败，请重新配置令牌或在管理连接中忘记旧连接。");
    } else if (op == READ_LIST) {
        unsigned parsed;
        int partial;
        if (valid && result.status == 200 && ha_read_entities(response, result.bytes, staging, &parsed, &partial)) {
            publish_catalog(parsed, partial);
        } else if (!http_session && (!valid || result.status == 200)) {
            large_catalog = 1;
            next = READ_LIST;
            status("正在通过安全连接读取完整设备列表…");
        } else {
            offline(result.bytes >= sizeof(response) ? "HA reply exceeds 64 KiB. Controls paused." :
                    "Entity read failed. Controls paused.");
        }
    } else if (op == READ_CONTROL_START) {
        ha_entity entity;
        if (valid && result.status == 200 && ha_read_entity(response, result.bytes, &entity) &&
            same(entity.id, entities[selected].id) && control_allowed(&entity)) {
            memcpy(&entities[selected], &entity, sizeof(entity));
            if (requested_scene) {
                copy(scene_before, requested_scene == 2 ? entity.triggered : entity.state);
                next = SET_STATE;
            } else if (climate_change) {
                if (!permits_climate_change(&entity)) {
                    selected = -1;
                    feedback = CONTROL_UNKNOWN;
                    status("空调当前可用参数已变化，未发送请求。");
                } else if (matches_climate_change(&entity)) {
                    selected = -1;
                    feedback = CONTROL_VERIFIED;
                    status("空调当前参数已与选择一致。");
                } else next = SET_STATE;
            } else if (vacuum_command || requested_humidity >= 0) {
                int allowed = vacuum_command ? permits_vacuum(&entity, vacuum_command) :
                    humidity_available(&entity) && requested_humidity >= entity.humidity_min &&
                    requested_humidity <= entity.humidity_max &&
                    (requested_humidity - entity.humidity_target) % entity.humidity_step == 0;
                if (!allowed) {
                    selected = -1;
                    feedback = CONTROL_UNKNOWN;
                    status("设备当前可用参数已变化，未发送请求。");
                } else if (!vacuum_command && requested_humidity == entity.humidity_target) {
                    selected = -1;
                    feedback = CONTROL_VERIFIED;
                    status("当前湿度设定已与选择一致。");
                } else next = SET_STATE;
            } else if (cover_command) {
                if (!(entity.cover_features & cover_command)) {
                    selected = -1;
                    feedback = CONTROL_UNKNOWN;
                    status("窗帘能力已变化，未发送控制请求。");
                } else if (cover_target_reached(&entity)) {
                    selected = -1;
                    feedback = CONTROL_VERIFIED;
                    status("窗帘当前状态已与选择一致。");
                } else next = SET_STATE;
            } else if (requested_fan ? permits_fan_parameter(&entity) : permits_light_color(&entity)) {
                int already_set = !requested_fan ? matches_light_color(&entity) :
                    requested_oscillation >= 0 ? entity.oscillating == requested_oscillation :
                    same(entity.state, "on") && entity.fan_percentage == (int)requested_level;
                if (already_set) {
                    selected = -1;
                    feedback = CONTROL_VERIFIED;
                    status("当前设备参数已与选择一致。");
                } else next = SET_STATE;
            } else {
                selected = -1;
                feedback = CONTROL_UNKNOWN;
                status("设备能力已变化，未发送控制请求。");
            }
        } else offline("未确认当前设备状态，未发送控制请求。");
    } else if (op == SET_STATE) {
        if (valid && result.status == 200) {
            if (cover_command) {
                cover_read_at = now + 1000;
                cover_deadline = now + 20000;
            }
            next = VERIFY_STATE;
        }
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
            if (cover_command && ha_service(&entity) && !cover_target_reached(&entity) && now < cover_deadline) {
                cover_read_at = now + 1000;
                refresh_at = now + refresh_ms[refresh_preference];
                next = VERIFY_STATE;
                status("等待窗帘到达目标位置…");
                wipe(response, sizeof(response));
                return;
            }
            selected = -1;
            latest_sync = now;
            refresh_at = now + refresh_ms[refresh_preference];
            int verified = same(entity.state, requested_on || requested_level || requested_kelvin || requested_color ? "on" : "off");
            int missing_level = climate_change == CLIMATE_TEMPERATURE ? entity.climate_target == HA_TEMP_UNKNOWN :
                climate_change == CLIMATE_FAN ? !entity.climate_fan[0] :
                climate_change == CLIMATE_RANGE ? entity.climate_low == HA_TEMP_UNKNOWN || entity.climate_high == HA_TEMP_UNKNOWN :
                requested_humidity >= 0 ? entity.humidity_target < 0 :
                requested_oscillation >= 0 ? entity.oscillating < 0 :
                requested_kelvin ? !entity.kelvin : requested_color ? entity.rgb < 0 :
                requested_level && (requested_fan ? entity.fan_percentage : entity.brightness) < 0;
            if (climate_change) verified = matches_climate_change(&entity);
            else if (vacuum_command) verified = vacuum_arrived(&entity);
            else if (requested_humidity >= 0) verified = entity.humidity_target == requested_humidity;
            else if (cover_command) verified = cover_target_reached(&entity);
            else if (requested_scene == 2)
                verified = same(entity.state, "on") || (entity.triggered[0] && !same(entity.triggered, scene_before));
            else if (requested_scene)
                verified = ha_scene_logged(&entity) && !same(entity.state, scene_before);
            else if (requested_oscillation >= 0)
                verified = entity.oscillating == requested_oscillation;
            else if (requested_kelvin || requested_color)
                verified = matches_light_color(&entity);
            else if (requested_level && requested_fan)
                verified = same(entity.state, "on") && entity.fan_percentage == (int)requested_level;
            else if (requested_level) {
                int expected = (int)((requested_level * 255 + 50) / 100);
                verified = verified && entity.brightness >= expected - 1 && entity.brightness <= expected + 1;
            }
            feedback = missing_level || ((cover_command || requested_scene || vacuum_command) && !verified) ? CONTROL_UNKNOWN :
                verified ? CONTROL_VERIFIED : CONTROL_DIFFERS;
            control_note_until = now + 20000;
            status(cover_command ? (verified ? "窗帘状态已核对。" : "未确认窗帘到达目标状态。") :
                   requested_scene == 2 ? (verified ? "已核对脚本启动。" : "未确认脚本启动。") :
                   requested_scene ? (verified ? "已核对 HA 场景触发记录。" : "未读到新的场景触发记录。") :
                   missing_level ? "Home Assistant 未返回所请求的设备参数。" :
                   verified ? "控制状态已核对。" : "Home Assistant 回读状态与请求不一致。");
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
    favorites_key = slot_stars(current_slot);
    large_catalog = reading_catalog = 0;
    all_devices();
    page = DASHBOARD;
    count = first = failures = favorite_count = hidden_count = refresh_preference = 0;
    online = 0;
    live_retry_at = 0;
    control_note_until = 0;
    category = 0;
    search_editor = 0;
    feedback = CONTROL_NONE;
    favorites_ready = favorites_only = home_favorites = home_options = show_environment = show_hidden = 0;
    detail = -1;
    latest_sync = catalog_at = 0;
    room_filter[0] = 0;
    live_reset_rooms(0);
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

static void manage_connection(unsigned action) {
    if (active != IDLE || next != IDLE || settings_pending) return;
    dirty = 1;
    if (profile_action) {
        int choice = profile_action;
        profile_action = 0;
        if (action != PROFILE_CONFIRM || profiles_locked) return;
        int remove = choice >= REMOVE_A;
        unsigned slot = remove ? choice - REMOVE_A : choice - SAVE_A;
        if (!remove && (page != DASHBOARD || !online || http_session ||
                        !ha_endpoint_valid(endpoint) || !ha_token_valid(authorization + 7))) return;
        pending_profiles = profiles;
        memcpy(pending_profiles.version, "HA01", 4);
        saved_connection *saved = &pending_profiles.slots[slot];
        wipe(saved, sizeof(*saved));
        after_profile_write = IDLE;
        if (remove) {
            if (pending_profiles.automatic == slot + 1) pending_profiles.automatic = 0;
        } else {
            copy(saved->address, endpoint);
            copy(saved->token, authorization + 7);
            pending_profiles.automatic = slot + 1;
            after_profile_write = SAVE_FAVORITES;
        }
        next = WRITE_PROFILES;
        status("正在保存连接…");
        return;
    }
    if (action == DETAIL_BACK) profile_menu = 0;
    else if (action == SETTINGS && page == DASHBOARD) {
        profile_menu = 0;
        connection_prompt = 1;
    } else if ((action == USE_A || action == USE_B) && profiles.slots[action - USE_A].address[0]) {
        switching_slot = action - USE_A + 1;
        settings_pending = 1;
        if (!live_active()) finish_switch();
        else status("正在切换连接…");
    } else if (action == SAVE_A || action == SAVE_B || action == REMOVE_A || action == REMOVE_B)
        profile_action = action;
}

static void handle(const dawan_streaming_host *stream, unsigned action) {
    if (!action || draining_stream || reading_catalog || settings_pending) return;
    if (profile_menu) { manage_connection(action); return; }
    if (action == MANAGE && (page == SETUP || home_options) && active == IDLE && next == IDLE) {
        home_options = 0;
        profile_menu = dirty = 1;
        if (profiles_locked) status("凭据区读取异常，已暂停保存。");
        return;
    }
    if (page == PAIRING) {
        if (action == PAIR_CANCEL) pair_cancel();
        return;
    }
    if (page == SETUP && active == IDLE && next == IDLE) {
        char *field = edit_token ? authorization + 7 : endpoint;
        unsigned capacity = edit_token ? sizeof(authorization) - 7 : sizeof(endpoint);
        if (http_confirm) {
            http_confirm = 0;
            if (action == CONFIRM_HTTP && ha_http_endpoint_valid(endpoint) && ha_token_valid(authorization + 7)) {
                http_session = 1;
                connect_to_ha();
            }
        } else if (forget_confirm) {
            if (action == CONFIRM_FORGET) {
                wipe(endpoint, sizeof(endpoint));
                wipe(authorization, sizeof(authorization));
                wipe(favorite_ids, sizeof(favorite_ids));
                wipe(hidden_ids, sizeof(hidden_ids));
                wipe(entities, sizeof(entities));
                favorite_count = hidden_count = refresh_preference = count = 0;
                home_favorites = edit_token = 0;
                latest_sync = 0;
                live_reset_rooms(0);
                forget_pending = 1;
                next = SAVE_FAVORITES;
                status("正在解除本机绑定…");
            }
            forget_confirm = 0;
        } else if (action == FORGET_PROFILE && endpoint_key) {
            forget_confirm = 1;
        } else if (action == CLEAR_TOKEN) {
            wipe(authorization, sizeof(authorization));
            status("本机会话令牌已清除。");
        } else if (action == PAIR_FROM_PC) {
            if (pair_begin(stream)) {
                page = PAIRING;
                frame_ready = 0;
                status("请在大万上确认一次局域网配对。");
            } else status("暂时无法开启加密配对。");
        } else if (action == EDIT_ENDPOINT || action == EDIT_TOKEN) edit_token = action == EDIT_TOKEN;
        else if (action == CONNECT) {
            if (!ha_endpoint_valid(endpoint) && !ha_http_endpoint_valid(endpoint))
                status("请输入 HTTPS 地址或私有 IPv4 HTTP 地址。");
            else if (!ha_token_valid(authorization + 7)) status("Enter a valid Home Assistant access token.");
            else if (ha_http_endpoint_valid(endpoint)) http_confirm = 1;
            else {
                http_session = 0;
                connect_to_ha();
            }
        } else edit_field(field, capacity, action);
        dirty = 1;
    } else if (page == DASHBOARD) {
        if (action == COVER_STOP_WHILE_MOVING && feedback == CONTROL_PENDING && selected >= 0 &&
            cover_command && cover_command != HA_COVER_STOP && next == VERIFY_STATE && active == IDLE &&
            ha_cover_moving(&entities[selected]) && (entities[selected].cover_features & HA_COVER_STOP)) {
            next = IDLE;
            cover_command = HA_COVER_STOP;
            feedback = CONTROL_NONE;
            status("请确认是否停止窗帘。");
            return;
        }
        if ((active >= READ_CONTROL_START && active <= VERIFY_STATE) ||
            (next >= READ_CONTROL_START && next <= VERIFY_STATE)) return;
        if (feedback != CONTROL_NONE) {
            if (action == DISMISS_RESULT && feedback != CONTROL_PENDING) {
                feedback = CONTROL_NONE;
                dirty = 1;
            }
            return;
        }
        if (action == RETURN_HOME) { all_devices(); dirty = 1; return; }
        if (type_menu) {
            if (action == TYPE_BACK) type_menu = 0;
            if (action >= TYPE_BASE && action < TYPE_BASE + sizeof(categories) / sizeof(*categories)) {
                category = action - TYPE_BASE;
                first = type_menu = 0;
            }
            dirty = 1;
            return;
        }
        if (room_browser) {
            unsigned areas = live_area_count();
            if (action == ROOM_PREV && room_first >= 6) room_first -= 6;
            else if (action == ROOM_NEXT && room_first + 6 < areas) room_first += 6;
            else if (action == ROOM_UNKNOWN || (action >= ROOM_BASE && action < ROOM_BASE + areas)) {
                all_devices();
                if (action == ROOM_UNKNOWN) unknown_room = 1;
                else copy(room_filter, live_area_key(action - ROOM_BASE));
            }
            dirty = 1;
            return;
        }
        if (connection_prompt) {
            if (action == CHANGE_CONNECTION && active == IDLE && next == IDLE) {
                connection_prompt = 0;
                if (live_active()) settings_pending = 1;
                else enter_settings();
            }
            dirty = 1;
            return;
        }
        if (home_options) {
            if (action == DETAIL_BACK) home_options = 0;
            else if (action == SETTINGS) { home_options = 0; connection_prompt = 1; }
            else if ((action == REFRESH_INTERVAL || action == DEFAULT_HOME) &&
                     favorites_ready && active == IDLE && next == IDLE) {
                if (action == REFRESH_INTERVAL) {
                    refresh_preference = (refresh_preference + 1) % (sizeof(refresh_ms) / sizeof(refresh_ms[0]));
                    if (online) refresh_at = now + refresh_ms[refresh_preference];
                } else home_favorites = !home_favorites;
                next = SAVE_FAVORITES;
            } else if (action == SHOW_HIDDEN || action == SHOW_ENVIRONMENT) {
                show_hidden = action == SHOW_HIDDEN && !show_hidden;
                show_environment = action == SHOW_ENVIRONMENT && !show_environment;
                xiaomi_only = unknown_room = 0;
                favorites_only = category = first = 0;
                query[0] = room_filter[0] = 0;
                home_options = 0;
            }
            dirty = 1;
            return;
        }
        if (detail >= 0) {
            if (action == DETAIL_BACK) detail = -1;
            else if (favorites_ready && active == IDLE && next == IDLE && (unsigned)detail < count) {
                const char *id = entities[detail].id;
                int star = favorite_index(id), hidden = hidden_index(id);
                if (action == DETAIL_HIDE) {
                    if (hidden >= 0) remove_preference(hidden_ids, &hidden_count, hidden);
                    else if (hidden_count < HA_ENTITY_LIMIT && space_for_preference(id))
                        copy(hidden_ids[hidden_count++], id);
                    else {
                        status("本机首页设置已到容量上限。");
                        return;
                    }
                    detail = -1;
                    if (first >= rendered_count()) first = 0;
                    next = SAVE_FAVORITES;
                } else if (star >= 0 && (action == DETAIL_UP || action == DETAIL_DOWN)) {
                    int destination = star + (action == DETAIL_UP ? -1 : 1);
                    if (destination >= 0 && (unsigned)destination < favorite_count) {
                        char moving[HA_ENTITY_ID_SIZE];
                        copy(moving, favorite_ids[star]);
                        copy(favorite_ids[star], favorite_ids[destination]);
                        copy(favorite_ids[destination], moving);
                        first = 0;
                        next = SAVE_FAVORITES;
                    }
                }
            }
            dirty = 1;
            return;
        }
        if (search_editor) {
            if (action == SEARCH_DONE) {
                search_editor = 0;
                first = 0;
            } else if (action == NEXT_CATEGORY) {
                category = (category + 1) % (sizeof(categories) / sizeof(categories[0]));
                first = 0;
            } else if (action >= ENTITY_BASE && action < ENTITY_BASE + count) {
                choose_entity(action - ENTITY_BASE);
            } else edit_field(query, sizeof(query), action);
            dirty = 1;
            return;
        }
        if (action == REFRESH && active == IDLE && next == IDLE) {
            selected = -1;
            next = READ_LIST;
        } else if (action == TYPE_MENU) {
            type_menu = 1;
        } else if (action == XIAOMI) {
            all_devices();
            xiaomi_only = 1;
        } else if (action == SHOW_FAVORITES) {
            int open_favorites = !favorites_only;
            all_devices();
            favorites_only = open_favorites;
            show_environment = show_hidden = 0;
            selected = -1;
            first = 0;
        } else if (action == HOME_OPTIONS) {
            selected = -1;
            home_options = 1;
        } else if (action == NEXT_ROOM) {
            all_devices();
            room_browser = 1;
        } else if (action == SEARCH) {
            if (!xiaomi_only && !room_filter[0] && !unknown_room && !query[0]) all_devices();
            first = 0;
            search_editor = 1;
        } else if (action == NEXT_CATEGORY) {
            category = (category + 1) % (sizeof(categories) / sizeof(categories[0]));
            selected = -1;
            first = 0;
        } else if (action == CLEAR_FILTERS) {
            all_devices();
        } else if (action == PREVIOUS && first >= VISIBLE_ROWS) first -= VISIBLE_ROWS;
        else if (action == NEXT && first + VISIBLE_ROWS < rendered_count()) first += VISIBLE_ROWS;
        else if (action == CANCEL_CONTROL && active == IDLE && next == IDLE) selected = -1;
        else if (action >= CLIMATE_FAN_OPEN && action <= CLIMATE_FAN_NEXT && selected >= 0 &&
                 ha_is_climate(&entities[selected]) && active == IDLE && next == IDLE) {
            const ha_entity *entity = &entities[selected];
            if (action == CLIMATE_FAN_OPEN && entity->climate_fan_count && !same(entity->state, "off")) {
                climate_fan_open = 1;
                climate_fan_first = 0;
                climate_change = CLIMATE_NONE;
            } else if (action == CLIMATE_FAN_BACK) {
                climate_fan_open = 0;
                climate_range_open = 0;
                climate_change = CLIMATE_NONE;
            } else if (climate_fan_open && action == CLIMATE_FAN_PREV && climate_fan_first) {
                climate_fan_first -= CLIMATE_FAN_PAGE_SIZE;
            } else if (climate_fan_open && action == CLIMATE_FAN_NEXT &&
                       climate_fan_first + CLIMATE_FAN_PAGE_SIZE < entity->climate_fan_count) {
                climate_fan_first += CLIMATE_FAN_PAGE_SIZE;
            }
        } else if (action >= CLIMATE_FAN_BASE && action < CLIMATE_FAN_BASE + HA_CLIMATE_FAN_LIMIT &&
                   selected >= 0 && climate_fan_open && active == IDLE && next == IDLE) {
            const ha_entity *entity = &entities[selected];
            unsigned i = action - CLIMATE_FAN_BASE;
            if (i >= climate_fan_first && i < climate_fan_first + CLIMATE_FAN_PAGE_SIZE &&
                i < entity->climate_fan_count && !same(entity->state, "off")) {
                climate_change = CLIMATE_FAN;
                copy(climate_fan_choice, entity->climate_fan_modes[i]);
            }
        } else if (action >= RANGE_LOW_DOWN && action <= CLIMATE_RANGE_VIEW && selected >= 0 &&
                   active == IDLE && next == IDLE && ha_climate_range_available(&entities[selected])) {
            const ha_entity *entity = &entities[selected];
            if (action == CLIMATE_RANGE_VIEW) {
                climate_range_open = 1;
                climate_change = CLIMATE_NONE;
                climate_low = entity->climate_low;
                climate_high = entity->climate_high;
            } else if (climate_range_open) {
                int adjustment = (action == RANGE_LOW_UP || action == RANGE_HIGH_UP) ?
                    entity->climate_step : -entity->climate_step;
                int low = climate_low, high = climate_high;
                if (action <= RANGE_LOW_UP) low += adjustment;
                else high += adjustment;
                if (low >= entity->climate_min && high <= entity->climate_max && low < high) {
                    climate_low = low;
                    climate_high = high;
                    climate_change = CLIMATE_RANGE;
                }
            }
        } else if (action >= HUMIDITY_DOWN && action <= HUMIDITY_POWER && selected >= 0 &&
                   active == IDLE && next == IDLE && ha_is_humidifier(&entities[selected])) {
            const ha_entity *entity = &entities[selected];
            if (action == HUMIDITY_POWER) requested_humidity = -1;
            else if (humidity_available(entity)) {
                int value = requested_humidity >= 0 ? requested_humidity : entity->humidity_target;
                value += action == HUMIDITY_UP ? entity->humidity_step : -entity->humidity_step;
                if (value >= entity->humidity_min && value <= entity->humidity_max) requested_humidity = value;
            }
        } else if (action >= VACUUM_BASE && action < VACUUM_BASE + sizeof(vacuum_features) / sizeof(vacuum_features[0]) &&
                   selected >= 0 && active == IDLE && next == IDLE && ha_is_vacuum(&entities[selected])) {
            unsigned command = action - VACUUM_BASE + 1;
            if (permits_vacuum(&entities[selected], command)) vacuum_command = command;
        } else if ((action == CLIMATE_DOWN || action == CLIMATE_UP) && selected >= 0 &&
                 !climate_fan_open && !climate_range_open &&
                 ha_climate_temperature_available(&entities[selected])) {
            const ha_entity *entity = &entities[selected];
            int target = climate_change == CLIMATE_TEMPERATURE ? climate_value : entity->climate_target;
            int next_value = target + (action == CLIMATE_UP ? entity->climate_step : -entity->climate_step);
            if (next_value >= entity->climate_min && next_value <= entity->climate_max) {
                climate_change = CLIMATE_TEMPERATURE;
                climate_value = next_value;
            }
        } else if (action >= CLIMATE_MODE_BASE && action < CLIMATE_MODE_BASE + HA_CLIMATE_MODE_COUNT &&
                   selected >= 0 && !climate_fan_open && !climate_range_open && ha_is_climate(&entities[selected])) {
            unsigned mode = action - CLIMATE_MODE_BASE;
            if (entities[selected].climate_modes & (1u << mode)) {
                climate_change = CLIMATE_MODE;
                climate_mode = mode;
            }
        } else if (action >= COVER_OPEN && action <= COVER_STOP && selected >= 0 && ha_is_cover(&entities[selected])) {
            static const unsigned operations[] = {HA_COVER_OPEN, HA_COVER_CLOSE, HA_COVER_STOP};
            unsigned operation = operations[action - COVER_OPEN];
            if ((entities[selected].cover_features & operation) &&
                (operation != HA_COVER_STOP || ha_cover_moving(&entities[selected]))) cover_command = operation;
        } else if (action >= LEVEL_BASE && action < LEVEL_BASE + 4 && selected >= 0) {
            const ha_entity *entity = &entities[selected];
            unsigned i = action - LEVEL_BASE, fan_levels[4];
            if (ha_is_cover(entity) && (entity->cover_features & HA_COVER_POSITION)) {
                cover_command = HA_COVER_POSITION;
                cover_position = brightness_presets[i];
            } else if (light_setting == LIGHT_KELVIN && i < kelvin_choices(entity)) {
                unsigned value = kelvin_value(entity, i, kelvin_choices(entity));
                requested_kelvin = value == requested_kelvin ? 0 : value;
            } else if (light_setting == LIGHT_COLOR && entity->supports_rgb) {
                requested_color = requested_color == i + 1 ? 0 : i + 1;
            } else if (light_setting == LIGHT_LEVEL) {
                unsigned level_count = entity->dimmable ? 4 : ha_fan_speeds(entity, fan_levels);
                if (i < level_count) {
                    unsigned picked = entity->dimmable ? brightness_presets[i] : fan_levels[i];
                    requested_level = requested_level == picked ? 0 : picked;
                    requested_oscillation = -1;
                }
            }
        } else if (action == LIGHT_SETTING && selected >= 0) {
            const ha_entity *entity = &entities[selected];
            if (light_setting == LIGHT_LEVEL && entity->min_kelvin) light_setting = LIGHT_KELVIN;
            else if (light_setting != LIGHT_COLOR && entity->supports_rgb) light_setting = LIGHT_COLOR;
            else light_setting = LIGHT_LEVEL;
            requested_level = requested_kelvin = requested_color = 0;
        } else if (action == OSCILLATION && selected >= 0 && requested_fan && same(entities[selected].state, "on") &&
                   entities[selected].oscillating >= 0) {
            requested_level = 0;
            requested_oscillation = requested_oscillation >= 0 ? -1 : !entities[selected].oscillating;
        } else if (action == CONFIRM_CONTROL && selected >= 0 && state_current() && active == IDLE && next == IDLE) {
            const ha_entity *entity = &entities[selected];
            int fan_parameter = requested_fan && (requested_level || requested_oscillation >= 0);
            int light_color = requested_kelvin || requested_color;
            int valid = requested_scene || (ha_is_climate(entity) ? permits_climate_change(entity) :
                ha_is_cover(entity) ? (entity->cover_features & cover_command) != 0 :
                ha_is_vacuum(entity) ? permits_vacuum(entity, vacuum_command) :
                requested_humidity >= 0 ? humidity_available(entity) :
                fan_parameter ? permits_fan_parameter(entity) :
                light_color ? permits_light_color(entity) :
                requested_level ? entity->dimmable :
                !same(entity->state, requested_on ? "on" : "off"));
            if (!control_allowed(entity) || !valid) {
                selected = -1;
                status("State changed. Select the entity again.");
            } else {
                const ha_entity *entity = &entities[selected];
                copy(control_target, entity->name[0] ? entity->name : entity->id);
                feedback = CONTROL_PENDING;
                next = requested_scene || cover_command || climate_change || vacuum_command ||
                    requested_humidity >= 0 || fan_parameter || light_color ?
                    READ_CONTROL_START : SET_STATE;
                status("正在发送控制请求…");
            }
        } else if (action >= DETAIL_BASE && action < DETAIL_BASE + count && selected < 0) {
            detail = (int)(action - DETAIL_BASE);
        } else if (action >= ENTITY_BASE && action < ENTITY_BASE + count && state_current() && next == IDLE && active == IDLE) {
            choose_entity(action - ENTITY_BASE);
        } else if (action >= FAVORITE_BASE && action < FAVORITE_BASE + count &&
                   favorites_ready && active == IDLE && next == IDLE) {
            const char *id = entities[action - FAVORITE_BASE].id;
            int index = favorite_index(id);
            if (index >= 0) remove_preference(favorite_ids, &favorite_count, index);
            else if (favorite_count < HA_ENTITY_LIMIT && space_for_preference(id)) copy(favorite_ids[favorite_count++], id);
            else {
                status("本机首页设置已到容量上限。");
                return;
            }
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
        wipe(&profiles, sizeof(profiles));
        wipe(&pending_profiles, sizeof(pending_profiles));
        live_clear();
        wipe(authorization, sizeof(authorization));
        wipe(response, sizeof(response));
        wipe(staging, sizeof(staging));
        wipe(entities, sizeof(entities));
        wipe(body, sizeof(body));
        wipe(request_url, sizeof(request_url));
        wipe(query, sizeof(query));
        wipe(control_target, sizeof(control_target));
        wipe(scene_before, sizeof(scene_before));
        wipe(favorite_ids, sizeof(favorite_ids));
        wipe(hidden_ids, sizeof(hidden_ids));
        wipe(favorite_record, sizeof(favorite_record));
        return host->retire_ui(base->instance);
    }
    if (event == DAWAN_START) {
        wipe(&profiles, sizeof(profiles));
        wipe(&pending_profiles, sizeof(pending_profiles));
        profile_action = profile_menu = current_slot = switching_slot = profiles_locked = after_profile_write = 0;
        large_catalog = reading_catalog = draining_stream = 0;
        revision = 0; job_id = 0; page = STARTING; active = IDLE; next = HOST_INFO;
        selected = -1; online = 0; count = first = favorite_count = failures = 0;
        hidden_count = refresh_preference = 0;
        detail = -1;
        all_devices();
        show_hidden = show_environment = home_options = home_favorites = forget_pending = forget_confirm = 0;
        http_session = http_confirm = 0;
        latest_sync = 0;
        room_filter[0] = 0;
        live_reset_rooms(0);
        edit_token = favorites_only = save_endpoint = limited = favorites_ready = 0;
        settings_pending = 0;
        control_note_until = 0;
        search_editor = 0;
        resume_pending = 0;
        feedback = CONTROL_NONE;
        category = 0;
        requested_level = 0;
        requested_color = requested_kelvin = 0;
        cover_command = cover_position = 0;
        cover_read_at = cover_deadline = 0;
        climate_change = CLIMATE_NONE;
        climate_mode = 0;
        climate_value = HA_TEMP_UNKNOWN;
        climate_range_open = 0;
        requested_humidity = -1;
        vacuum_command = 0;
        light_setting = LIGHT_LEVEL;
        requested_scene = requested_fan = 0;
        requested_oscillation = -1;
        query[0] = 0;
        wipe(endpoint, sizeof(endpoint));
        wipe(authorization, sizeof(authorization));
        pair_clear();
        live_clear();
        status("Starting OneOS services...");
    }
    uint64_t previous_tick = now;
    dawan_system system = {.size = sizeof(system)};
    if (host->system(base->instance, &system) == DAWAN_OK) now = system.monotonic_ms;
    if (event == DAWAN_TICK && page == DASHBOARD && previous_tick && now > previous_tick + 75000) {
        online = 0;
        refresh_at = now;
        resume_pending = 1;
        status("应用已恢复，正在重新读取设备状态…");
    }
    dawan_ui_event tap = {.size = sizeof(tap)};
    if (host->ui.poll(base->instance, &tap) == DAWAN_OK && tap.revision == revision)
        handle(stream, tap.action);
    if (page == PAIRING) {
        pair_config configuration;
        int paired = pair_tick(stream, now, &job_id, &configuration);
        if (paired == 1) {
            http_session = 0;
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
    if (resume_pending && active == IDLE) {
        resume_pending = 0;
        if (next == READ_CONTROL_START || next == SET_STATE) {
            feedback = CONTROL_UNKNOWN;
            next = IDLE;
        }
        if (next == IDLE) {
            selected = -1;
            next = READ_LIST;
        }
    }
    if (draining_stream) {
        if (host->jobs->drained(base->instance, base->instance) != DAWAN_OK) {
            if (dirty) render(host);
            return DAWAN_OK;
        }
        draining_stream = 0;
        refresh_at = now;
        if (settings_pending) finish_switch();
    }
    if (page == DASHBOARD && active == IDLE) {
        if (live_active()) {
            if (!settings_pending && next == IDLE && live_ready() && now >= catalog_at && selected < 0) next = READ_LIST;
            int was_ready = live_ready();
            int result = live_tick(stream, endpoint, authorization + 7, entities, count, now, next != IDLE || settings_pending);
            if (reading_catalog && !live_active() && result != LIVE_BLOCKED) {
                reading_catalog = 0;
                unsigned parsed;
                int partial;
                if (result == LIVE_STOPPED && live_catalog_result(&parsed, &partial)) {
                    publish_catalog(parsed, partial);
                    report(base, 7912, "WebSocket catalog loaded");
                } else offline("设备列表获取失败，稍后重试。");
            } else if (result == LIVE_UPDATED) {
                if (live_ready()) latest_sync = now;
                if (!was_ready && live_ready()) {
                    if (now >= control_note_until) status("已连接，实时更新");
                    report(base, 7911, "Live subscription ready");
                }
                dirty = 1;
            } else if (result == LIVE_BLOCKED) {
                next = IDLE;
                online = 0;
                selected = -1;
                reading_catalog = 0;
                host->jobs->cancel(base->instance, base->instance);
                draining_stream = 1;
                offline("正在释放旧连接，完成后自动重连…");
            } else if (result == LIVE_FALLBACK) {
                if (next != SAVE_FAVORITES && next != VERIFY_FAVORITES && next != WRITE_PROFILES) next = IDLE;
                offline("实时连接已断开，正在通过 HTTPS 重连…");
                live_retry_at = now + 10000;
                report(base, 7910, "Live connection lost");
            }
            if (!live_active() && settings_pending && page == DASHBOARD && !draining_stream) finish_switch();
        } else if (next == IDLE) {
            if (now >= refresh_at) {
                selected = -1;
                next = READ_LIST;
            } else if (!http_session && online && count && now >= live_retry_at && selected < 0) {
                if (!live_start(stream, endpoint, now, &job_id)) live_retry_at = now + 10000;
            }
        }
    }
    if (active == IDLE && !live_active() && !draining_stream) {
        if (next == READ_LIST && large_catalog && !http_session) {
            next = IDLE;
            status("正在读取完整设备列表…");
            reading_catalog = live_catalog_start(stream, endpoint, now, &job_id, staging);
            if (!reading_catalog) offline("暂时无法读取设备列表，稍后重试。");
        } else submit(host);
    }
    if (page == DASHBOARD && live_ready() && control_note_until && now >= control_note_until) {
        control_note_until = 0;
        status("已连接，实时更新");
    }
    if (dirty) render(host);
    return DAWAN_OK;
}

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
                 VERIFY_FAVORITES, READ_LIST, READ_CONTROL_START, SET_STATE, VERIFY_STATE };
enum action { EDIT_ENDPOINT = 1, EDIT_TOKEN, BACKSPACE, CLEAR, CONNECT, SETTINGS, REFRESH,
              PREVIOUS, NEXT, SHOW_FAVORITES, CONFIRM_CONTROL, CANCEL_CONTROL, PAIR_FROM_PC, PAIR_CANCEL,
              SEARCH, SEARCH_DONE, NEXT_CATEGORY, CLEAR_FILTERS, DISMISS_RESULT,
              KEY_BASE = 50, ENTITY_BASE = 150, FAVORITE_BASE = 230, LEVEL_BASE = 310, OSCILLATION = 314,
              LIGHT_SETTING = 315, COVER_OPEN = 320, COVER_CLOSE, COVER_STOP, COVER_STOP_WHILE_MOVING,
              CLIMATE_DOWN, CLIMATE_UP, CLIMATE_FAN_OPEN, CLIMATE_FAN_BACK,
              CLIMATE_FAN_PREV, CLIMATE_FAN_NEXT, CLIMATE_MODE_BASE = 340, CLIMATE_FAN_BASE = 350 };
enum { VISIBLE_ROWS = 6 };
enum { CLIMATE_FAN_PAGE_SIZE = 4 };
enum control_feedback { CONTROL_NONE, CONTROL_PENDING, CONTROL_VERIFIED, CONTROL_DIFFERS, CONTROL_UNKNOWN };
enum light_setting { LIGHT_LEVEL, LIGHT_KELVIN, LIGHT_COLOR };
enum climate_change { CLIMATE_NONE, CLIMATE_TEMPERATURE, CLIMATE_MODE, CLIMATE_FAN };

static const char keys[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.:/_-";
static const char search_keys[] = "abcdefghijklmnopqrstuvwxyz0123456789._-";
static const char *const categories[] = {"全部类型", "灯光", "开关", "风扇", "传感器", "二值传感器", "测试开关", "场景", "窗帘", "空调"};
static const char *const domains[] = {"", "light.", "switch.", "fan.", "sensor.", "binary_sensor.", "input_boolean.", "scene.", "cover.", "climate."};
static char endpoint[HA_ENDPOINT_SIZE], authorization[519];
static char query[64];
static char control_target[HA_ENTITY_ID_SIZE];
static char scene_before[sizeof(((ha_entity *)0)->state)];
static char request_url[HA_ENDPOINT_SIZE + HA_ENTITY_ID_SIZE + 40], body[HA_ENTITY_ID_SIZE + HA_CLIMATE_FAN_SIZE + 48];
static char favorite_ids[HA_ENTITY_LIMIT][HA_ENTITY_ID_SIZE];
static char favorite_record[HA_ENDPOINT_SIZE + HA_ENTITY_LIMIT * HA_ENTITY_ID_SIZE + 8];
static uint8_t response[65536];
static ha_entity entities[HA_ENTITY_LIMIT], staging[HA_ENTITY_LIMIT];
static dawan_ui_node nodes[PAIR_TILE_COUNT + 8];
static enum page page;
static enum operation active, next;
static enum control_feedback feedback;
static uint32_t revision;
static uint64_t job_id, refresh_at, live_retry_at, catalog_at, control_note_until, now;
static unsigned count, first, favorite_count, failures, node_count;
static int limited, online, dirty, edit_token, favorites_only, save_endpoint, selected, requested_on, frame_ready;
static int settings_pending, search_editor, favorites_ready;
static int requested_scene;
static unsigned category;
static unsigned requested_level;
static unsigned requested_kelvin, requested_color;
static unsigned cover_command, cover_position;
static uint64_t cover_read_at, cover_deadline;
static enum climate_change climate_change;
static unsigned climate_mode;
static int climate_value;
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

static void choose_entity(unsigned index);
static int state_current(void);
static int control_allowed(const ha_entity *entity);

static const char *entity_state_label(const ha_entity *entity) {
    if (ha_is_scene(entity)) {
        if (same(entity->state, "unavailable")) return "不可用";
        if (control_allowed(entity)) return "触发场景";
        return "从收藏中触发";
    }
    if (ha_is_climate(entity)) {
        for (unsigned i = 0; i < HA_CLIMATE_MODE_COUNT; ++i)
            if (same(entity->state, ha_climate_mode(i))) return climate_labels[i];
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
        card_label(27, y + 9, 267, 38, 20, entity->name[0] ? entity->name : entity->id, 0, 0x18212b, 0xf1f5f9);
        unsigned control = active == IDLE && next == IDLE && state_current() && control_allowed(entity) ? ENTITY_BASE + i : 0;
        card_label(302, y + 7, 118, 44, 18, entity_state_label(entity), control, 0x18212b, 0x94a3b8);
    }
    if (!shown) label(26, 165, 395, 42, 20, "未找到设备", 0);
    for (unsigned i = 0; search_keys[i]; ++i) {
        unsigned key_index = 0;
        while (keys[key_index] != search_keys[i]) ++key_index;
        const char key[] = {search_keys[i], 0};
        label(448 + (int)(i % 7) * 48, 140 + (int)(i / 7) * 48, 44, 44, 19, key, KEY_BASE + key_index);
    }
    label(448, 429, 112, 38, 18, "退格", BACKSPACE);
    label(16, 414, 416, 50, 20, "查看筛选后的设备", SEARCH_DONE);
}

static void render_control_result(void) {
    const uint32_t surface = 0x18212b;
    const char *message = feedback == CONTROL_PENDING ? "正在执行并等待回读" :
        feedback == CONTROL_VERIFIED ? (requested_scene ? "HA 已更新场景触发记录" :
            cover_command ? "窗帘状态已核对" : climate_change ? "空调参数已核对" :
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
    if (feedback != CONTROL_PENDING) label(260, 344, 280, 68, 22, "返回设备列表", DISMISS_RESULT);
    else if (cover_command && cover_command != HA_COVER_STOP && selected >= 0 &&
             next == VERIFY_STATE && active == IDLE && ha_cover_moving(&entities[selected]) &&
             (entities[selected].cover_features & HA_COVER_STOP))
        label(260, 344, 280, 68, 22, "改为停止窗帘", COVER_STOP_WHILE_MOVING);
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
        label(124 + (int)i * 185, 210, 170, 45, 20, labels[i], available ? COVER_OPEN + i : 0);
        if (available && cover_command == operation) nodes[node_count - 1].background = 0x1d3549;
    }
    if (entity->cover_features & HA_COVER_POSITION) {
        for (unsigned i = 0; i < 4; ++i) {
            label(124 + (int)i * 140, 266, 126, 44, 19, brightness_labels[i], LEVEL_BASE + i);
            if (cover_command == HA_COVER_POSITION && cover_position == brightness_presets[i])
                nodes[node_count - 1].background = 0x1d3549;
        }
    }
    card_label(124, 315, 552, 26, 18, selected_action, 0, surface, 0x94a3b8);
    label(124, 353, 264, 59, 22, "取消", CANCEL_CONTROL);
    label(412, 353, 264, 59, 22, "确认", cover_command ? CONFIRM_CONTROL : 0);
    if (cover_command) {
        nodes[node_count - 1].background = 0x38bdf8;
        nodes[node_count - 1].foreground = 0x0f141a;
    }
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
    if (climate_fan_open) {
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
            label(124 + (int)(row % 2) * 288, 242 + (int)(row / 2) * 48, 264, 43, 19, name, CLIMATE_FAN_BASE + i);
            if (climate_change == CLIMATE_FAN && same(climate_fan_choice, entity->climate_fan_modes[i]))
                nodes[node_count - 1].background = 0x1d3549;
        }
        ha_climate_fan_name(climate_fan_choice, name);
        if (climate_change == CLIMATE_FAN) copy(copy(change, "将设置风速 "), name);
        else copy(change, "请选择风速");
    } else {
        int target = climate_change == CLIMATE_TEMPERATURE ? climate_value : entity->climate_target;
        if (ha_climate_temperature_available(entity)) {
            if (target - entity->climate_step >= entity->climate_min) label(124, 194, 123, 44, 20, "降低温度", CLIMATE_DOWN);
            if (target + entity->climate_step <= entity->climate_max) label(255, 194, 123, 44, 20, "提高温度", CLIMATE_UP);
        }
        if (entity->climate_fan_count && !same(entity->state, "off"))
            label(412, 194, 264, 44, 20, "风速设置", CLIMATE_FAN_OPEN);
        unsigned visible = 0;
        for (unsigned i = 0; i < HA_CLIMATE_MODE_COUNT; ++i) {
            if (!(entity->climate_modes & (1u << i))) continue;
            label(124 + (int)(visible % 4) * 140, 242 + (int)(visible / 4) * 48, 126, 43, 19,
                  climate_labels[i], CLIMATE_MODE_BASE + i);
            if (climate_change == CLIMATE_MODE && climate_mode == i) nodes[node_count - 1].background = 0x1d3549;
            ++visible;
        }
    }
    card_label(124, 161, 552, 32, 19, data, 0, surface, 0x94a3b8);
    card_label(124, 338, 552, 24, 18, change, 0, surface, 0x94a3b8);
    label(124, 367, 264, 48, 21, "取消", CANCEL_CONTROL);
    label(412, 367, 264, 48, 21, "确认", climate_change ? CONFIRM_CONTROL : 0);
    if (climate_change) {
        nodes[node_count - 1].background = 0x38bdf8;
        nodes[node_count - 1].foreground = 0x0f141a;
    }
}

static void render_dashboard(void) {
    if (feedback != CONTROL_NONE) {
        render_control_result();
        return;
    }
    if (search_editor) {
        render_search();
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
        panel(100, 104, 600, 330, 0x18212b);
        card_label(124, 128, 552, 44, 30, entity->name[0] ? entity->name : entity->id, 0, 0x18212b, 0xf1f5f9);
        char change[64];
        if (requested_scene) copy(change, "即将触发此场景");
        else if (requested_oscillation >= 0) copy(change, requested_oscillation ? "即将开启摇头" : "即将关闭摇头");
        else if (requested_kelvin) copy(digits(copy(change, "即将开启并设为 "), requested_kelvin), " K");
        else if (requested_color) copy(copy(change, "即将开启并设为 "), color_labels[requested_color - 1]);
        else if (requested_level)
            copy(digits(copy(change, requested_fan ? "风速将设为 " : "即将开启并设为 "), requested_level), "%");
        else copy(change, requested_on ? "即将开启此设备" : "即将关闭此设备");
        card_label(124, 190, 552, 38, 22, change, 0, 0x18212b, 0xf1f5f9);
        char current[72];
        if (requested_scene) copy(current, "场景可能同时更改多个设备。");
        else copy(copy(current, "当前状态  "), entity_state_label(entity));
        int oscillation_control = requested_fan && same(entity->state, "on") && entity->oscillating >= 0;
        int light_settings = entity->min_kelvin || entity->supports_rgb;
        card_label(124, 233, oscillation_control || light_settings ? 270 : 552, 38, 18, current, 0, 0x18212b, 0x94a3b8);
        if (oscillation_control) {
            label(416, 230, 260, 44, 20, entity->oscillating ? "选择关闭摇头" : "选择开启摇头", OSCILLATION);
            if (requested_oscillation >= 0) nodes[node_count - 1].background = 0x1d3549;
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
            label(x, 283, 126, 50, 20, option, LEVEL_BASE + i);
            if (chosen) nodes[node_count - 1].background = 0x1d3549;
            if (light_setting == LIGHT_COLOR) panel(x + 88, 290, 28, 12, colors[i]);
        }
        label(124, 344, 264, 68, 22, "取消", CANCEL_CONTROL);
        label(412, 344, 264, 68, 22, requested_scene ? "确认触发" : requested_oscillation >= 0 ? "确认摇头" :
              requested_kelvin ? "确认色温" : requested_color ? "确认颜色" :
              requested_level ? (requested_fan ? "确认风速" : "确认亮度") :
              requested_on ? "确认开启" : "确认关闭", CONFIRM_CONTROL);
        nodes[node_count - 1].background = 0x38bdf8;
        nodes[node_count - 1].foreground = 0x0f141a;
        return;
    }
    label(16, 88, 155, 44, 18, "设置", SETTINGS);
    label(183, 88, 151, 44, 18, online ? "刷新" : "立即重连", REFRESH);
    label(346, 88, 206, 44, 18, favorites_only ? "全部设备" : "我的收藏", SHOW_FAVORITES);
    label(564, 88, 220, 44, 18, query[0] ? "编辑搜索" : "搜索设备", SEARCH);
    unsigned visible = 0, skip = first, total = rendered_count();
    if (!total) {
        if (active == READ_LIST || next == READ_LIST) {
            label(20, 160, 740, 45, 22, "正在同步设备状态…", 0);
        } else if (count) {
            label(20, 160, 740, 45, 22, "没有符合条件的设备", 0);
            label(20, 223, 224, 48, 20, "清除筛选条件", CLEAR_FILTERS);
        } else label(20, 160, 740, 45, 22, online ? "暂无支持的设备" : "连接未就绪，请检查设置", 0);
    }
    for (unsigned i = 0; i < count && visible < VISIBLE_ROWS; ++i) {
        ha_entity *entity = &entities[i];
        int favorite = favorite_index(entity->id);
        if (!matches_filters(entity)) continue;
        if (skip) { --skip; continue; }
        int x = 16 + (int)(visible % 3) * 260;
        int y = 148 + (int)(visible++ / 3) * 134;
        int on = same(entity->state, "on");
        int unavailable = same(entity->state, "unavailable") || same(entity->state, "unknown");
        uint32_t surface = online && on ? 0x1d3549 : 0x18212b;
        panel(x, y, 248, 122, surface);
        card_label(x + 12, y + 10, 224, 34, 22, entity->name[0] ? entity->name : entity->id, 0, surface, 0xf1f5f9);
        unsigned control = active == IDLE && next == IDLE && state_current() && control_allowed(entity) ? ENTITY_BASE + i : 0;
        card_label(x + 12, y + 65, 135, 46, 18, entity_state_label(entity), control, surface,
                   !online || unavailable ? 0x94a3b8 : on ? 0x22c55e : 0xf1f5f9);
        label(x + 157, y + 65, 78, 46, 18, favorite >= 0 ? "已收藏" : "收藏",
              favorites_ready && active == IDLE && next == IDLE ? FAVORITE_BASE + i : 0);
    }
    if (first) label(16, 414, 160, 50, 18, "上一页", PREVIOUS);
    if (first + VISIBLE_ROWS < total) label(188, 414, 160, 50, 18, "下一页", NEXT);
    if (limited) label(360, 414, 218, 50, 18, "最多显示 64 个设备", 0);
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
    return ha_service(entity) && (!ha_is_scene(entity) ||
        (favorites_only && favorites_ready && favorite_index(entity->id) >= 0));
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
    return climate_change == CLIMATE_TEMPERATURE && ha_climate_temperature_available(entity) &&
        climate_value >= entity->climate_min && climate_value <= entity->climate_max &&
        (climate_value - entity->climate_target) % entity->climate_step == 0;
}

static int matches_climate_change(const ha_entity *entity) {
    if (climate_change == CLIMATE_MODE) return same(entity->state, ha_climate_mode(climate_mode));
    if (climate_change == CLIMATE_FAN) return same(entity->climate_fan, climate_fan_choice);
    return entity->climate_target == climate_value;
}

static void choose_entity(unsigned index) {
    if (index >= count || active != IDLE || next != IDLE || !state_current() || !control_allowed(&entities[index])) return;
    selected = (int)index;
    requested_on = same(entities[index].state, "off");
    requested_scene = ha_is_scene(&entities[index]);
    requested_fan = same(ha_service(&entities[index]), "fan");
    requested_oscillation = -1;
    requested_level = 0;
    requested_color = requested_kelvin = 0;
    cover_command = cover_position = 0;
    cover_read_at = cover_deadline = 0;
    climate_change = CLIMATE_NONE;
    climate_mode = 0;
    climate_value = HA_TEMP_UNKNOWN;
    climate_fan_open = 0;
    climate_fan_first = 0;
    climate_fan_choice[0] = 0;
    light_setting = LIGHT_LEVEL;
    wipe(scene_before, sizeof(scene_before));
    search_editor = 0;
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
    if (op == VERIFY_STATE && cover_command && now < cover_read_at) return;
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
        if (op == READ_CONTROL_START || op == VERIFY_STATE) copy(copy(route, "/api/states/"), entities[selected].id);
        if (op == SET_STATE) {
            const char *domain = ha_service(&entities[selected]);
            if (!domain || !control_allowed(&entities[selected]) ||
                (climate_change && !permits_climate_change(&entities[selected]))) {
                next = IDLE;
                selected = -1;
                feedback = CONTROL_UNKNOWN;
                status("此设备当前无法控制。");
                return;
            }
            const char *service = climate_change == CLIMATE_MODE ? "/set_hvac_mode" :
                climate_change == CLIMATE_TEMPERATURE ? "/set_temperature" :
                climate_change == CLIMATE_FAN ? "/set_fan_mode" :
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
    } else if (op == READ_LIST || op == READ_CONTROL_START || op == SET_STATE || op == VERIFY_STATE) {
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
        feedback = CONTROL_NONE;
        status("认证失败，请重新配置 Home Assistant 令牌。");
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
    } else if (op == READ_CONTROL_START) {
        ha_entity entity;
        if (valid && result.status == 200 && ha_read_entity(response, result.bytes, &entity) &&
            same(entity.id, entities[selected].id) && control_allowed(&entity)) {
            memcpy(&entities[selected], &entity, sizeof(entity));
            if (requested_scene) {
                copy(scene_before, entity.state);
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
                refresh_at = now + ha_refresh_delay(0);
                next = VERIFY_STATE;
                status("等待窗帘到达目标位置…");
                wipe(response, sizeof(response));
                return;
            }
            selected = -1;
            refresh_at = now + ha_refresh_delay(0);
            int verified = same(entity.state, requested_on || requested_level || requested_kelvin || requested_color ? "on" : "off");
            int missing_level = climate_change == CLIMATE_TEMPERATURE ? entity.climate_target == HA_TEMP_UNKNOWN :
                climate_change == CLIMATE_FAN ? !entity.climate_fan[0] :
                requested_oscillation >= 0 ? entity.oscillating < 0 :
                requested_kelvin ? !entity.kelvin : requested_color ? entity.rgb < 0 :
                requested_level && (requested_fan ? entity.fan_percentage : entity.brightness) < 0;
            if (climate_change) verified = matches_climate_change(&entity);
            else if (cover_command) verified = cover_target_reached(&entity);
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
            feedback = missing_level || ((cover_command || requested_scene) && !verified) ? CONTROL_UNKNOWN :
                verified ? CONTROL_VERIFIED : CONTROL_DIFFERS;
            control_note_until = now + 20000;
            status(cover_command ? (verified ? "窗帘状态已核对。" : "未确认窗帘到达目标状态。") :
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
    page = DASHBOARD;
    count = first = failures = favorite_count = 0;
    online = 0;
    live_retry_at = 0;
    control_note_until = 0;
    category = 0;
    search_editor = 0;
    feedback = CONTROL_NONE;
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
        } else if (action == CLEAR_FILTERS) {
            favorites_only = 0;
            category = first = 0;
            selected = -1;
            wipe(query, sizeof(query));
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
        } else if ((action == CLIMATE_DOWN || action == CLIMATE_UP) && selected >= 0 && !climate_fan_open &&
                 ha_climate_temperature_available(&entities[selected])) {
            const ha_entity *entity = &entities[selected];
            int target = climate_change == CLIMATE_TEMPERATURE ? climate_value : entity->climate_target;
            int next_value = target + (action == CLIMATE_UP ? entity->climate_step : -entity->climate_step);
            if (next_value >= entity->climate_min && next_value <= entity->climate_max) {
                climate_change = CLIMATE_TEMPERATURE;
                climate_value = next_value;
            }
        } else if (action >= CLIMATE_MODE_BASE && action < CLIMATE_MODE_BASE + HA_CLIMATE_MODE_COUNT &&
                   selected >= 0 && !climate_fan_open && ha_is_climate(&entities[selected])) {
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
                next = requested_scene || cover_command || climate_change || fan_parameter || light_color ?
                    READ_CONTROL_START : SET_STATE;
                status("正在发送控制请求…");
            }
        } else if (action >= ENTITY_BASE && action < ENTITY_BASE + count && state_current() && next == IDLE && active == IDLE) {
            choose_entity(action - ENTITY_BASE);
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
        wipe(control_target, sizeof(control_target));
        wipe(scene_before, sizeof(scene_before));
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
        feedback = CONTROL_NONE;
        category = 0;
        requested_level = 0;
        requested_color = requested_kelvin = 0;
        cover_command = cover_position = 0;
        cover_read_at = cover_deadline = 0;
        climate_change = CLIMATE_NONE;
        climate_mode = 0;
        climate_value = HA_TEMP_UNKNOWN;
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
                    if (now >= control_note_until) status("已连接，实时更新");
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
                offline("实时连接已断开，正在通过 HTTPS 重连…");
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
        status("已连接，实时更新");
    }
    if (dirty) render(host);
    return DAWAN_OK;
}

static void wipe(volatile void *p, unsigned bytes) {
    volatile uint8_t *at = p;
    while (bytes--) *at++ = 0;
}

static char *copy(char *to, const char *source) {
    while (*source) *to++ = *source++;
    *to = 0;
    return to;
}

static unsigned length(const char *text) {
    unsigned n = 0;
    while (text[n]) ++n;
    return n;
}

static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }

static int equal(const uint8_t *bytes, unsigned count, const char *text, int fold) {
    if (count != length(text)) return 0;
    for (unsigned i = 0; i < count; ++i)
        if (fold ? lower((char)bytes[i]) != lower(text[i]) : bytes[i] != (uint8_t)text[i]) return 0;
    return 1;
}

static int spaces(uint8_t c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

static void encode64(char *out, const uint8_t *in, unsigned bytes) {
    static const char letters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    for (unsigned i = 0; i < bytes; i += 3) {
        unsigned remaining = bytes - i;
        uint32_t value = (uint32_t)in[i] << 16;
        if (remaining > 1) value |= (uint32_t)in[i + 1] << 8;
        if (remaining > 2) value |= in[i + 2];
        *out++ = letters[value >> 18];
        *out++ = letters[(value >> 12) & 63];
        *out++ = remaining > 1 ? letters[(value >> 6) & 63] : '=';
        *out++ = remaining > 2 ? letters[value & 63] : '=';
    }
    *out = 0;
}

static uint32_t rotate(uint32_t value, unsigned amount) {
    return (value << amount) | (value >> (32 - amount));
}

/* RFC 6455 response check. SHA-1 is used only for the public upgrade nonce. */
static void accept_for(const char key[24], char accept[29]) {
    uint8_t blocks[128], digest[20];
    uint32_t words[80], hash[5];
    static const char suffix[] = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    wipe(blocks, sizeof(blocks));
    for (unsigned i = 0; i < 24; ++i) blocks[i] = (uint8_t)key[i];
    for (unsigned i = 0; i < 36; ++i) blocks[24+i] = (uint8_t)suffix[i];
    blocks[60] = 128;
    blocks[126] = 1;
    blocks[127] = 224;
    hash[0]=0x67452301; hash[1]=0xefcdab89; hash[2]=0x98badcfe;
    hash[3]=0x10325476; hash[4]=0xc3d2e1f0;
    for (unsigned block = 0; block < 2; ++block) {
        for (unsigned i = 0; i < 16; ++i) {
            const uint8_t *w = blocks + 64*block + 4*i;
            words[i] = (uint32_t)w[0]<<24 | (uint32_t)w[1]<<16 | (uint32_t)w[2]<<8 | w[3];
        }
        for (unsigned i = 16; i < 80; ++i) words[i] = rotate(words[i-3]^words[i-8]^words[i-14]^words[i-16],1);
        uint32_t a=hash[0], b=hash[1], c=hash[2], d=hash[3], e=hash[4];
        for (unsigned i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f=(b&c)|(~b&d); k=0x5a827999; }
            else if (i < 40) { f=b^c^d; k=0x6ed9eba1; }
            else if (i < 60) { f=(b&c)|(b&d)|(c&d); k=0x8f1bbcdc; }
            else { f=b^c^d; k=0xca62c1d6; }
            uint32_t t=rotate(a,5)+f+e+k+words[i];
            e=d; d=c; c=rotate(b,30); b=a; a=t;
        }
        hash[0]+=a; hash[1]+=b; hash[2]+=c; hash[3]+=d; hash[4]+=e;
    }
    for (unsigned i = 0; i < sizeof(digest); ++i) digest[i]=(uint8_t)(hash[i/4] >> (24-8*(i%4)));
    encode64(accept,digest,sizeof(digest));
}

static int has_upgrade_token(const uint8_t *bytes, unsigned size) {
    for (unsigned first = 0; first < size;) {
        while (first < size && (spaces(bytes[first]) || bytes[first] == ',')) ++first;
        unsigned last = first;
        while (last < size && bytes[last] != ',') ++last;
        unsigned end = last;
        while (end > first && spaces(bytes[end-1])) --end;
        if (equal(bytes+first, end-first, "upgrade", 1)) return 1;
        first = last;
    }
    return 0;
}

static int accept_upgrade(unsigned stop) {
    if (stop <= 12 || !equal(incoming, 12, "HTTP/1.1 101", 0) || incoming[12] != ' ') return 0;
    unsigned fields = 0;
    for (unsigned start = 0; start < stop;) {
        unsigned end = start, colon = start;
        while (end + 1 < stop && (incoming[end] != '\r' || incoming[end+1] != '\n')) ++end;
        if (!start) { start = end + 2; continue; }
        if (end == start) break;
        while (colon < end && incoming[colon] != ':') ++colon;
        if (colon == end) return 0;
        unsigned value=colon+1, last=end;
        while (value < end && spaces(incoming[value])) ++value;
        while (last > value && spaces(incoming[last-1])) --last;
        if (equal(incoming+start,colon-start,"sec-websocket-accept",1)) {
            if ((fields&1) || !equal(incoming+value,last-value,expected_accept,0)) return 0;
            fields|=1;
        } else if (equal(incoming+start,colon-start,"upgrade",1)) {
            if (!equal(incoming+value,last-value,"websocket",1)) return 0;
            fields|=2;
        } else if (equal(incoming+start,colon-start,"connection",1)) {
            if (has_upgrade_token(incoming+value,last-value)) fields|=4;
        } else if (equal(incoming+start,colon-start,"sec-websocket-extensions",1) ||
                   equal(incoming+start,colon-start,"sec-websocket-protocol",1)) return 0;
        start = end + 2;
    }
    return fields == 7;
}

struct json_span { const uint8_t *bytes; unsigned length; };

/* Select direct object members only. This keeps nested attributes out of parser decisions. */
static struct json_span member(struct json_span parent, const char *name) {
    const uint8_t *p = parent.bytes;
    unsigned depth = 0;
    for (unsigned i = 0; i < parent.length; ++i) {
        uint8_t c = p[i];
        if (c == '{' || c == '[') { ++depth; continue; }
        if (c == '}' || c == ']') { if (!depth) break; --depth; continue; }
        if (c != '"') continue;
        const unsigned start = ++i;
        while (i < parent.length && p[i] != '"') {
            if (p[i] == '\\') ++i;
            ++i;
        }
        if (i >= parent.length) break;
        if (depth != 1 || !equal(p + start, i - start, name, 0)) continue;
        unsigned value = i + 1;
        while (value < parent.length && spaces(p[value])) ++value;
        if (value == parent.length || p[value++] != ':') continue;
        while (value < parent.length && spaces(p[value])) ++value;
        unsigned end = value, nesting = 0, quoted = 0;
        for (; end < parent.length; ++end) {
            c = p[end];
            if (quoted) {
                if (c == '\\') ++end;
                else if (c == '"') quoted = 0;
            } else if (c == '"') quoted = 1;
            else if (c == '{' || c == '[') ++nesting;
            else if (c == '}' || c == ']') {
                if (!nesting) break;
                --nesting;
            } else if (c == ',' && !nesting) break;
        }
        if (quoted || nesting || end >= parent.length) break;
        while (end > value && spaces(p[end - 1])) --end;
        return (struct json_span){p + value, end - value};
    }
    return (struct json_span){NULL, 0};
}

static int is(struct json_span span, const char *value) {
    return equal(span.bytes, span.length, value, 0);
}

/*
 * Capability list export (Phase C): lets the JS side ask the bundle what
 * radios it supports instead of hardcoding a list, via rig_load_all_backends()
 * + rig_list_foreach() over Hamlib's own struct rig_caps registry.
 */
#include <hamlib/rig.h>
#include <emscripten.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

struct json_buf
{
    char *data;
    size_t len;
    size_t cap;
};

static void json_buf_append(struct json_buf *b, const char *fmt, ...)
{
    char chunk[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(chunk, sizeof(chunk), fmt, ap);
    va_end(ap);

    if (n < 0)
    {
        return;
    }

    while (b->len + (size_t) n + 1 > b->cap)
    {
        b->cap = b->cap ? b->cap * 2 : 4096;
        b->data = realloc(b->data, b->cap);
    }

    memcpy(b->data + b->len, chunk, (size_t) n);
    b->len += (size_t) n;
    b->data[b->len] = '\0';
}

static void json_append_escaped(struct json_buf *b, const char *s)
{
    json_buf_append(b, "\"");

    for (; *s; s++)
    {
        if (*s == '"' || *s == '\\')
        {
            json_buf_append(b, "\\%c", *s);
        }
        else
        {
            json_buf_append(b, "%c", *s);
        }
    }

    json_buf_append(b, "\"");
}

static int append_rig_caps(const struct rig_caps *caps, rig_ptr_t data)
{
    struct json_buf *b = (struct json_buf *) data;

    /* Web Serial can only reach serial-port radios. */
    if (caps->port_type != RIG_PORT_SERIAL)
    {
        return 1; /* continue iterating */
    }

    if (b->len > 1 && b->data[b->len - 1] != '[')
    {
        json_buf_append(b, ",");
    }

    json_buf_append(b, "{\"model\":%d,\"mfg\":", caps->rig_model);
    json_append_escaped(b, caps->mfg_name);
    json_buf_append(b, ",\"name\":");
    json_append_escaped(b, caps->model_name);
    json_buf_append(b,
                     ",\"baudMin\":%d,\"baudMax\":%d,\"dataBits\":%d,"
                     "\"stopBits\":%d,\"parity\":%d,\"handshake\":%d}",
                     caps->serial_rate_min, caps->serial_rate_max,
                     caps->serial_data_bits, caps->serial_stop_bits,
                     (int) caps->serial_parity, (int) caps->serial_handshake);

    return 1;
}

/* Returned pointer is to a heap buffer owned by this function (reused
 * across calls) - use cwrap(..., 'string') on the JS side. */
EMSCRIPTEN_KEEPALIVE
const char *hamlib_list_rigs(void)
{
    static struct json_buf b;

    if (b.data)
    {
        free(b.data);
    }

    memset(&b, 0, sizeof(b));
    json_buf_append(&b, "[");

    rig_load_all_backends();
    rig_list_foreach(append_rig_caps, &b);

    json_buf_append(&b, "]");
    return b.data;
}

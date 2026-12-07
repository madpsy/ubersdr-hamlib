/*
 * Minimal JS-facing API exported from hamlib.wasm. Operates on RIG_VFO_CURR
 * throughout (no VFO selection) to keep the exported surface small; that
 * matches what a frequency/mode sync tool like ubersdr's radio-sync
 * extension actually needs.
 */
#define IN_HAMLIB /* for RIGPORT() - see configure.ac's AM_CPPFLAGS */
#include <hamlib/rig.h>
#include <hamlib/port.h> /* struct hamlib_port moved out of rig.h upstream */
#include <emscripten.h>
#include <stdio.h>
#include <string.h>

#define MAX_OPEN_RIGS 8
static RIG *g_rigs[MAX_OPEN_RIGS];

static RIG *handle_to_rig(int handle)
{
    if (handle < 1 || handle > MAX_OPEN_RIGS)
    {
        return NULL;
    }

    return g_rigs[handle - 1];
}

/* Hamlib defaults rig_debug_level to RIG_DEBUG_TRACE (src/debug.c), which
 * logs every internal function entry/return, cache hit, and VFO fixup via
 * fprintf(stderr, ...) - Emscripten routes that straight to console.log, so
 * a page polling at 10Hz drowns the browser console in thousands of lines.
 * Quiet it down before any rig is opened; hamlib_set_debug_level() below
 * lets JS dial it back up for troubleshooting. */
__attribute__((constructor))
static void hamlib_wasm_init_debug(void)
{
    rig_set_debug(RIG_DEBUG_ERR);
}

EMSCRIPTEN_KEEPALIVE
int hamlib_set_debug_level(int level)
{
    if (level < RIG_DEBUG_NONE || level > RIG_DEBUG_CACHE)
    {
        return -RIG_EINVAL;
    }

    rig_set_debug((enum rig_debug_level_e) level);
    return RIG_OK;
}

EMSCRIPTEN_KEEPALIVE
int hamlib_open(int model, int baud, int data_bits, int stop_bits,
                int parity, int handshake)
{
    int slot = -1;

    for (int i = 0; i < MAX_OPEN_RIGS; i++)
    {
        if (!g_rigs[i])
        {
            slot = i;
            break;
        }
    }

    if (slot < 0)
    {
        return -1;
    }

    RIG *rig = rig_init(model);

    if (!rig)
    {
        return -1;
    }

    /* Web Serial has no addressable path - navigator.serial.requestPort()
     * always shows the browser's device picker, so this is just a label.
     * Must look like a device path (contain '/') or rig_open() misparses
     * it as a network hostname - see src/misc.c's parse_hoststr(). */
    strncpy(RIGPORT(rig)->pathname, "/dev/webserial", HAMLIB_FILPATHLEN - 1);
    RIGPORT(rig)->parm.serial.rate = baud;
    RIGPORT(rig)->parm.serial.data_bits = data_bits;
    RIGPORT(rig)->parm.serial.stop_bits = stop_bits;
    RIGPORT(rig)->parm.serial.parity = parity;
    RIGPORT(rig)->parm.serial.handshake = handshake;

    if (rig_open(rig) != RIG_OK)
    {
        rig_cleanup(rig);
        return -1;
    }

    g_rigs[slot] = rig;
    return slot + 1;
}

EMSCRIPTEN_KEEPALIVE
int hamlib_close(int handle)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -RIG_EINVAL;
    }

    int retval = rig_close(rig);
    rig_cleanup(rig);
    g_rigs[handle - 1] = NULL;
    return retval;
}

EMSCRIPTEN_KEEPALIVE
double hamlib_get_freq(int handle)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -1;
    }

    freq_t freq;
    int retval = rig_get_freq(rig, RIG_VFO_CURR, &freq);
    return retval == RIG_OK ? freq : -1;
}

EMSCRIPTEN_KEEPALIVE
int hamlib_set_freq(int handle, double freq)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -RIG_EINVAL;
    }

    return rig_set_freq(rig, RIG_VFO_CURR, freq);
}

/* Returned pointer is to a static buffer, valid until the next call - use
 * cwrap(..., 'string') on the JS side. */
EMSCRIPTEN_KEEPALIVE
const char *hamlib_get_mode(int handle)
{
    static char buf[32];
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return "";
    }

    rmode_t mode;
    pbwidth_t width;
    int retval = rig_get_mode(rig, RIG_VFO_CURR, &mode, &width);

    if (retval != RIG_OK)
    {
        return "";
    }

    snprintf(buf, sizeof(buf), "%s", rig_strrmode(mode));
    return buf;
}

EMSCRIPTEN_KEEPALIVE
int hamlib_set_mode(int handle, const char *mode_name)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -RIG_EINVAL;
    }

    rmode_t mode = rig_parse_mode(mode_name);
    return rig_set_mode(rig, RIG_VFO_CURR, mode, RIG_PASSBAND_NOCHANGE);
}

EMSCRIPTEN_KEEPALIVE
int hamlib_get_ptt(int handle)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -RIG_EINVAL;
    }

    ptt_t ptt;
    int retval = rig_get_ptt(rig, RIG_VFO_CURR, &ptt);
    return retval == RIG_OK ? (int) ptt : -RIG_EIO;
}

EMSCRIPTEN_KEEPALIVE
int hamlib_set_ptt(int handle, int on)
{
    RIG *rig = handle_to_rig(handle);

    if (!rig)
    {
        return -RIG_EINVAL;
    }

    return rig_set_ptt(rig, RIG_VFO_CURR, on ? RIG_PTT_ON : RIG_PTT_OFF);
}

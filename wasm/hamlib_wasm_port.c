/*
 * JS bridge implementation for hamlib_wasm_port.h. Each function here calls
 * into the host page's `Module.hamlibSerial` object (see
 * wasm/hamlib-serial-bridge.js), which wraps the Web Serial API.
 *
 * Only the open/write/poll/close/set_signals/get_signals JS calls need to be
 * Asyncified (EM_ASYNC_JS) since they await a browser Promise.
 * wasm_serial_read is a synchronous drain of a JS-side buffer that a
 * background read loop keeps filled, so it never has to yield.
 */
#include "hamlib_wasm_port.h"
#include "hamlib/rig.h"
#include <emscripten.h>

EM_ASYNC_JS(int, hamlib_wasm_js_open, (const char *pathname, int baud,
                                       int data_bits, int stop_bits,
                                       int parity, int handshake), {
    const path = UTF8ToString(pathname);
    return await Module.hamlibSerial.open(path, {
        baudRate: baud,
        dataBits: data_bits,
        stopBits: stop_bits,
        parity,
        handshake,
    });
});

EM_ASYNC_JS(int, hamlib_wasm_js_close, (int fd), {
    return await Module.hamlibSerial.close(fd);
});

EM_ASYNC_JS(int, hamlib_wasm_js_write, (int fd, const void *buf, int count), {
    const data = HEAPU8.slice(buf, buf + count);
    return await Module.hamlibSerial.write(fd, data);
});

EM_JS(int, hamlib_wasm_js_read, (int fd, void *buf, int count), {
    const bytes = Module.hamlibSerial.drain(fd, count);

    if (!bytes)
    {
        return bytes === null ? -1 : 0;
    }

    HEAPU8.set(bytes, buf);
    return bytes.length;
});

EM_ASYNC_JS(int, hamlib_wasm_js_poll, (int fd, int timeout_ms), {
    return await Module.hamlibSerial.poll(fd, timeout_ms);
});

EM_JS(int, hamlib_wasm_js_flush, (int fd), {
    Module.hamlibSerial.flush(fd);
    return 0;
});

EM_ASYNC_JS(int, hamlib_wasm_js_set_signals, (int fd, int rts, int dtr), {
    const signals = { };

    if (rts >= 0) { signals.requestToSend = !!rts; }

    if (dtr >= 0) { signals.dataTerminalReady = !!dtr; }

    return await Module.hamlibSerial.setSignals(fd, signals);
});

/* Packed as a single int: bit0=rts bit1=dtr bit2=cts bit3=dsr bit4=car,
 * bit31 set on error, so we can return it through EM_ASYNC_JS's plain int
 * return type without a second JS<->C round trip. */
EM_ASYNC_JS(int, hamlib_wasm_js_get_signals, (int fd), {
    const s = await Module.hamlibSerial.getSignals(fd);

    if (!s) { return (0x80000000 | 0); }

    return (s.rts ? 1 : 0) | (s.dtr ? 2 : 0) | (s.cts ? 4 : 0) |
           (s.dsr ? 8 : 0) | (s.car ? 16 : 0);
});

int wasm_serial_open(const char *pathname, int baud, int data_bits,
                      int stop_bits, int parity, int handshake)
{
    return hamlib_wasm_js_open(pathname, baud, data_bits, stop_bits, parity,
                                handshake);
}

int wasm_serial_close(int fd)
{
    return hamlib_wasm_js_close(fd);
}

long wasm_serial_write(int fd, const void *buf, size_t count)
{
    return hamlib_wasm_js_write(fd, buf, (int) count);
}

long wasm_serial_read(int fd, void *buf, size_t count)
{
    return hamlib_wasm_js_read(fd, buf, (int) count);
}

int wasm_serial_poll(int fd, int timeout_ms)
{
    return hamlib_wasm_js_poll(fd, timeout_ms);
}

int wasm_serial_flush(int fd)
{
    return hamlib_wasm_js_flush(fd);
}

int wasm_serial_set_signals(int fd, int rts, int dtr)
{
    return hamlib_wasm_js_set_signals(fd, rts, dtr);
}

int wasm_serial_get_signals(int fd, int *rts, int *dtr, int *cts, int *dsr,
                             int *car)
{
    int bits = hamlib_wasm_js_get_signals(fd);

    if (bits & 0x80000000)
    {
        return -RIG_EIO;
    }

    if (rts) { *rts = (bits & 1) != 0; }

    if (dtr) { *dtr = (bits & 2) != 0; }

    if (cts) { *cts = (bits & 4) != 0; }

    if (dsr) { *dsr = (bits & 8) != 0; }

    if (car) { *car = (bits & 16) != 0; }

    return RIG_OK;
}

/*
 * Browser (Web Serial) replacement for the POSIX serial I/O that
 * src/serial.c and src/iofunc.c normally do via termios/open/read/write/select.
 * Only built when targeting Emscripten; see wasm/hamlib_wasm_port.c for the
 * JS bridge calls and wasm/hamlib-serial-bridge.js for the browser side.
 */
#ifndef HAMLIB_WASM_PORT_H
#define HAMLIB_WASM_PORT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Opens a Web Serial port (prompts the user via navigator.serial.requestPort()
 * the first time a given pathname is used) and configures it with the given
 * parameters in one step. Returns a virtual fd (>= 0) or -1 on failure.
 * rmode/parity/handshake use the same integer values as Hamlib's
 * enum serial_parity_e / enum serial_handshake_e (see rig.h). */
int wasm_serial_open(const char *pathname, int baud, int data_bits,
                      int stop_bits, int parity, int handshake);

int wasm_serial_close(int fd);

/* Blocking (Asyncified) write of the full buffer. Returns count or -1. */
long wasm_serial_write(int fd, const void *buf, size_t count);

/* Non-blocking drain of up to count bytes already buffered by the bridge's
 * background read pump. Returns bytes copied (0 if none available), or -1
 * on a closed/invalid port. Never waits. */
long wasm_serial_read(int fd, void *buf, size_t count);

/* Waits (Asyncified) up to timeout_ms for at least one byte to become
 * available. Returns 0 if data is ready, -1 on timeout, -2 on error/closed. */
int wasm_serial_poll(int fd, int timeout_ms);

/* Discards any buffered input. */
int wasm_serial_flush(int fd);

/* Sets RTS/DTR. Pass -1 for a line to leave it unchanged. */
int wasm_serial_set_signals(int fd, int rts, int dtr);

/* Reads RTS/DTR/CTS/DSR/CAR. Pass NULL for signals you don't need. */
int wasm_serial_get_signals(int fd, int *rts, int *dtr, int *cts, int *dsr,
                             int *car);

#ifdef __cplusplus
}
#endif

#endif /* HAMLIB_WASM_PORT_H */

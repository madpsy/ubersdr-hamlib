# Hamlib WebAssembly build

Compiles Hamlib's core plus every serial-port rig/rotator/amplifier backend to
WebAssembly, so a browser page can talk directly to a radio over the [Web
Serial API](https://developer.mozilla.org/en-US/docs/Web/API/Web_Serial_API)
instead of a hand-written per-radio protocol parser.

## Files

- `hamlib_wasm_port.h` / `hamlib_wasm_port.c` - replaces the termios/`read()`/
  `write()`/`select()` calls in `src/serial.c` and `src/iofunc.c` with calls
  into a JS bridge, using Emscripten's Asyncify so the normally-blocking
  Hamlib I/O calls can `await` a browser `Promise`.
- `hamlib-serial-bridge.js` - the JS side of that bridge: wraps
  `navigator.serial` and runs a background read loop so the wasm side's
  `read()` can be a synchronous buffer drain instead of another async call.
- `hamlib_wasm_api.c` - the small exported control surface (`hamlib_open`,
  `hamlib_get_freq`, `hamlib_set_freq`, `hamlib_get_mode`, `hamlib_set_mode`,
  `hamlib_get_ptt`, `hamlib_set_ptt`, `hamlib_close`). Always operates on
  `RIG_VFO_CURR` - no VFO selection - to keep the surface small.
- `hamlib_wasm_caps.c` - `hamlib_list_rigs()`, which walks Hamlib's own
  `rig_caps` registry (`rig_load_all_backends()` + `rig_list_foreach()`) and
  returns every serial-capable model as JSON, so a page can build its "pick a
  radio" UI from the bundle itself instead of a hardcoded list.
- `build.sh` - builds everything below into `dist/`.
- `test/index.html` - a standalone page exercising the whole API against
  real hardware. Not part of any larger app - just the proof harness.

## Building

Requires [emsdk](https://emscripten.org/docs/getting_started/downloads.html)
activated on `PATH` (`emcc`/`emconfigure`/`emmake`), plus the usual autotools
(`autoreconf`, `automake`, `libtool`, `pkg-config`) the first time, to
generate Hamlib's `configure` script.

```sh
source /path/to/emsdk/emsdk_env.sh
./wasm/build.sh
```

Produces `wasm/dist/hamlib.wasm`, `hamlib.js`, and a copy of
`hamlib-serial-bridge.js`. `build/` and `dist/` are both gitignored - regenerate
with `build.sh` rather than committing them.

To try the test page:

```sh
python3 -m http.server 8934 --directory wasm
```

then open `http://localhost:8934/test/index.html` in Chrome or Edge (Web
Serial requires one of those, and requires HTTPS or localhost).

## Using it in a page

```html
<script src="hamlib-serial-bridge.js"></script>
<script type="module">
import createHamlibModule from './hamlib.js'; // fetches hamlib.wasm from the same directory

const Module = await createHamlibModule({ hamlibSerial: new HamlibSerialBridge() });

// hamlib_list_rigs() does no I/O, so it's a plain sync cwrap.
const rigs = JSON.parse(Module.cwrap('hamlib_list_rigs', 'string', [])());
// -> [{ model, mfg, name, baudMin, baudMax, dataBits, stopBits, parity, handshake }, ...]

// Anything that can reach the serial port must be called async and awaited -
// Asyncify turns the wasm call into a suspend/resume around the JS Promise.
const hamlibOpen = Module.cwrap('hamlib_open', 'number',
    ['number', 'number', 'number', 'number', 'number', 'number'], { async: true });
const hamlibGetFreq = Module.cwrap('hamlib_get_freq', 'number', ['number'], { async: true });

const rig = rigs.find(r => r.name === 'IC-7300');
const handle = await hamlibOpen(rig.model, rig.baudMax, rig.dataBits, rig.stopBits,
                                 rig.parity, rig.handshake); // prompts navigator.serial.requestPort()
console.log(await hamlibGetFreq(handle));
```

See `test/index.html` for the complete set of calls (`hamlib_set_freq`,
`hamlib_get_mode`/`hamlib_set_mode`, `hamlib_get_ptt`/`hamlib_set_ptt`,
`hamlib_close`) wired to a UI.

## Scope and known limitations

- **Backends**: everything that talks over a plain serial port. Excluded at
  configure time (`--without-libusb --disable-winradio`): `rigs/kit`'s
  raw-libusb dongles, `rigs/flexradio`'s legacy direct-USB/network control,
  `rigs/tuner` (Linux TV-tuner device nodes, not a radio protocol), and
  `rigs/winradio` (proprietary driver needing `linux/types.h`). None of these
  are reachable from Web Serial regardless of engineering effort.
- **No background threads**: Hamlib's transceive/auto-update push thread
  (`async_data_handler`) is already off by default and untouched; the CW
  keyer thread (`morse_data_handler`) is explicitly skipped under
  `__EMSCRIPTEN__` in `src/rig.c` since it unconditionally `pthread_create()`s
  and this build has no pthread support. Frequency/mode/PTT state is read via
  polling from JS instead, same as how a client would drive `rigctld`.
- **One VFO**: the exported API always targets `RIG_VFO_CURR`.
- **Hardware PTT**: `ser_set_rts`/`ser_set_dtr` route through Web Serial's
  `setSignals()`, so RTS/DTR-keyed PTT works; `ser_get_rts`/`ser_get_dtr` echo
  back the last value this bundle set (Web Serial doesn't expose those as
  readable inputs) while CTS/DSR/DCD are real reads via `getSignals()`.
- **Asyncify stack size**: built with `-sASYNCIFY_STACK_SIZE=131072`,
  verified against the Icom CI-V backend's full open/retry/timeout path. If a
  different backend aborts with `RuntimeError: unreachable ... try increasing
  it`, bump this value in `build.sh`.

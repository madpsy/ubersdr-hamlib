/*
 * Browser-side half of the wasm serial shim (see hamlib_wasm_port.c).
 * Wraps the Web Serial API with the same acquisition pattern used by
 * ka9q_ubersdr's radio-sync extension (navigator.serial.requestPort() /
 * port.open() / readable.getReader() / writable.getWriter()), plus a
 * background read pump so the wasm side's read() can be a synchronous
 * drain instead of an async call.
 *
 * Load this before instantiating the Emscripten module and assign the
 * instance to Module.hamlibSerial.
 */

const HAMLIB_PARITY = ['none', 'odd', 'even', 'mark', 'space'];

class HamlibSerialBridge
{
    constructor()
    {
        this.ports = new Map();
        this.nextFd = 1000;
    }

    /* opts: { baudRate, dataBits, stopBits, parity, handshake } using
     * Hamlib's enum serial_parity_e / enum serial_handshake_e integer
     * values. pathname is not a real OS path (Web Serial has none) -
     * requestPort() always shows the browser's device picker. */
    async open(pathname, opts)
    {
        const port = await navigator.serial.requestPort();
        await port.open({
            baudRate: opts.baudRate,
            dataBits: opts.dataBits,
            stopBits: opts.stopBits,
            parity: HAMLIB_PARITY[opts.parity] || 'none',
            flowControl: opts.handshake === 2 /* RIG_HANDSHAKE_HARDWARE */
                ? 'hardware' : 'none',
        });

        const fd = this.nextFd++;
        const entry = {
            port,
            writer: port.writable.getWriter(),
            reader: null,
            queue: [],
            queuedLength: 0,
            waiters: [],
            closed: false,
        };
        this.ports.set(fd, entry);
        this._pump(fd, entry);
        return fd;
    }

    /* Web Serial signals a recoverable read error (parity, framing, buffer
     * overrun) by erroring the current stream and replacing port.readable
     * with a fresh one; it only goes null when the device is really gone.
     * So re-acquire a reader each time round rather than treating the first
     * glitch as end-of-life - marking the entry closed makes every later
     * poll() return -2, which port_wait_for_data() maps to RIG_EIO, and
     * hamlib then retries the same command forever. */
    async _pump(fd, entry)
    {
        let consecutiveErrors = 0;
        let reason = 'close() was called';

        while (!entry.closed)
        {
            /* Goes null only when the device is really gone; a recoverable
             * error instead swaps in a fresh stream, which the loop picks up. */
            if (!entry.port.readable)
            {
                reason = 'port.readable became null (device disconnected?)';
                break;
            }

            entry.reader = entry.port.readable.getReader();
            let endedNormally = false;

            try
            {
                for (;;)
                {
                    const { value, done } = await entry.reader.read();

                    if (done)
                    {
                        endedNormally = true;
                        break;
                    }

                    if (value && value.length)
                    {
                        consecutiveErrors = 0;
                        entry.queue.push(value);
                        entry.queuedLength += value.length;
                        entry.waiters.splice(0).forEach((w) => w());
                    }
                }
            }
            catch (e)
            {
                consecutiveErrors++;
                console.warn(`hamlib serial: read error on fd ${fd} `
                    + `(${consecutiveErrors} in a row), recovering:`, e);

                /* A stream that errors immediately every time would spin this
                 * loop hot, so give up rather than wedge the tab. */
                if (consecutiveErrors > 10)
                {
                    reason = `${consecutiveErrors} consecutive read errors`;
                    break;
                }

                await new Promise((r) => setTimeout(r, 10));
            }
            finally
            {
                try
                {
                    entry.reader.releaseLock();
                }
                catch (e2) { /* already released by cancel() in close() */ }
            }

            /* done:true with no close() of ours means the stream closed under
             * us. Re-reading it would return done forever and spin this loop
             * hot, so stop - but say so, because from here every poll() returns
             * -2 and hamlib turns that into an endless RIG_EIO retry storm. */
            if (endedNormally && !entry.closed)
            {
                reason = 'stream ended (done) without close() being called';
                break;
            }
        }

        if (!entry.closed)
        {
            console.warn(`hamlib serial: fd ${fd} read pump stopped - ${reason}`);
        }

        entry.closed = true;
        entry.waiters.splice(0).forEach((w) => w());
    }

    /* Synchronous drain used by wasm_serial_read: returns a Uint8Array
     * (possibly empty if nothing buffered yet), or null if fd is unknown. */
    drain(fd, maxLen)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return null;
        }

        if (entry.queuedLength === 0)
        {
            return new Uint8Array(0);
        }

        const out = new Uint8Array(Math.min(maxLen, entry.queuedLength));
        let offset = 0;

        while (offset < out.length && entry.queue.length)
        {
            const chunk = entry.queue[0];
            const take = Math.min(chunk.length, out.length - offset);
            out.set(chunk.subarray(0, take), offset);
            offset += take;
            entry.queuedLength -= take;

            if (take === chunk.length)
            {
                entry.queue.shift();
            }
            else
            {
                entry.queue[0] = chunk.subarray(take);
            }
        }

        return out;
    }

    /* Resolves 0 once at least one byte is buffered, -1 on timeout, -2 if
     * the port is closed/unknown. */
    poll(fd, timeoutMs)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return Promise.resolve(-2);
        }

        if (entry.queuedLength > 0)
        {
            return Promise.resolve(0);
        }

        if (entry.closed)
        {
            return Promise.resolve(-2);
        }

        /* POSIX select()/poll() semantics, which the caller in iofunc.c's
         * port_wait_for_data() expects: a zero (or negative) timeout is a
         * non-blocking "is anything ready right now?" check, NOT "wait
         * forever". serial_flush() depends on this - it sets p->timeout = 0
         * and read_string()s in a loop until it gets a timeout back to drain
         * stale bytes. Blocking here instead wedges the first flush of
         * rig_open() (via newcat_get_cmd) with no timer pending to ever wake
         * it, hanging the whole open. */
        if (timeoutMs <= 0)
        {
            return Promise.resolve(-1);
        }

        return new Promise((resolve) => {
            let settled = false;
            const timer = setTimeout(() => {
                if (settled) { return; }

                settled = true;
                resolve(-1);
            }, timeoutMs);

            entry.waiters.push(() => {
                if (settled) { return; }

                settled = true;
                clearTimeout(timer);
                resolve(entry.closed && entry.queuedLength === 0 ? -2 : 0);
            });
        });
    }

    async write(fd, data)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return -1;
        }

        await entry.writer.write(data);
        return data.length;
    }

    flush(fd)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return;
        }

        entry.queue = [];
        entry.queuedLength = 0;
    }

    async setSignals(fd, signals)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return -1;
        }

        if ('requestToSend' in signals) { entry.lastRts = signals.requestToSend; }

        if ('dataTerminalReady' in signals) { entry.lastDtr = signals.dataTerminalReady; }

        await entry.port.setSignals(signals);
        return 0;
    }

    /* Web Serial's getSignals() only reports input lines (CTS/DSR/DCD/RI);
     * RTS/DTR are outputs we set ourselves, so echo back the last
     * requested state for those instead of querying the OS. */
    async getSignals(fd)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return null;
        }

        const s = await entry.port.getSignals();
        return {
            rts: !!entry.lastRts,
            dtr: !!entry.lastDtr,
            cts: !!s.clearToSend,
            dsr: !!s.dataSetReady,
            car: !!s.dataCarrierDetect,
        };
    }

    async close(fd)
    {
        const entry = this.ports.get(fd);

        if (!entry)
        {
            return -1;
        }

        entry.closed = true;

        if (entry.reader)
        {
            try { await entry.reader.cancel(); } catch (e) { /* ignore */ }
        }

        try { entry.writer.releaseLock(); } catch (e) { /* ignore */ }

        try { await entry.port.close(); } catch (e) { /* ignore */ }

        this.ports.delete(fd);
        return 0;
    }
}

if (typeof module !== 'undefined' && module.exports)
{
    module.exports = { HamlibSerialBridge };
}
else if (typeof window !== 'undefined')
{
    window.HamlibSerialBridge = HamlibSerialBridge;
}

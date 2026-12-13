"""RP2040 DAC debug tool.

  python dac_debug.py            -> show live status (Ctrl+C to stop)
  python dac_debug.py once       -> print one status report
  python dac_debug.py bootsel    -> reboot the DAC into BOOTSEL (flash mode)

Needs:  pip install hidapi
"""
import struct
import sys
import time

import hid

VID = 0xCAFE
PIDS = (0x4DAE, 0x4DAD)   # current firmware first, older debug firmware second

FMT = "<IBBBBHHIIIIIIBBBBIIII3hB"
FIFO_SIZE = 12416
FIELDS = ["sample_rate", "alt", "streaming", "prefilled", "bits", "pio_div", "fifo_count",
          "rx_packets", "rx_bytes", "set_itf_count", "ctrl_get", "ctrl_set", "ctrl_fail",
          "fail_entity", "fail_selector", "fail_request", "fail_channel",
          "underruns", "blocks_played", "silence_played", "uptime_ms",
          "vol0", "vol1", "vol2", "mute_bits"]


def open_dev():
    for pid in PIDS:
        for d in hid.enumerate(VID, pid):
            h = hid.device()
            h.open_path(d["path"])
            return h
    sys.exit("DAC not found (VID cafe)")


def read_report(h, timeout_ms=1000):
    size = struct.calcsize(FMT)
    # Drain queued (old) reports, keep the newest (read(64, 0) would block!)
    data = None
    h.set_nonblocking(1)
    try:
        while True:
            d = h.read(64)
            if not d:
                break
            data = d
    finally:
        h.set_nonblocking(0)
    if data is None:
        data = h.read(64, timeout_ms)
    if not data or len(data) < size:
        return None
    return dict(zip(FIELDS, struct.unpack(FMT, bytes(data[:size]))))


def fmt(r):
    div = r['pio_div']
    clk = (f"sys={r['sample_rate']*128*div/1e6:.3f}MHz div={div}" if div else "div=FRACTIONAL")
    r['fifo_size'] = FIFO_SIZE
    return (f"up={r['uptime_ms']/1000:7.1f}s rate={r['sample_rate']} bits={r['bits']} {clk} alt={r['alt']} "
            f"stream={r['streaming']} pre={r['prefilled']} fifo={r['fifo_count']}/{r['fifo_size']} "
            f"rx={r['rx_packets']}pk/{r['rx_bytes']}B itf={r['set_itf_count']} "
            f"get={r['ctrl_get']} set={r['ctrl_set']} fail={r['ctrl_fail']}"
            f"(e{r['fail_entity']} s{r['fail_selector']} r{r['fail_request']} c{r['fail_channel']}) "
            f"under={r['underruns']} played={r['blocks_played']} silence={r['silence_played']} "
            f"vol={r['vol0']/256:.0f}/{r['vol1']/256:.0f}/{r['vol2']/256:.0f}dB "
            f"mute={r['mute_bits']:03b}")


def main():
    cmd = sys.argv[1] if len(sys.argv) > 1 else "live"
    h = open_dev()
    if cmd == "bootsel":
        h.write([0x00] + list(b"BOOTSEL!"))
        print("BOOTSEL command sent")
        return
    if cmd == "once":
        r = read_report(h)
        print(fmt(r) if r else "no report")
        return
    while True:
        r = read_report(h)
        if r:
            print(fmt(r), flush=True)
        time.sleep(0.2)


if __name__ == "__main__":
    main()

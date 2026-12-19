"""Read profile-sleep.sh output. Power savings require battery-only discharge."""
import csv
import sys
from pathlib import Path
from statistics import mean


def summarize(samples, events):
    rows = list(csv.DictReader(samples.splitlines()))
    if len(rows) != 55 or len({r["supply"] for r in rows}) != 1:
        raise ValueError("Need all 55 samples from one test")
    supply = rows[0]["supply"]
    if supply not in ("battery", "usb"):
        raise ValueError("Unknown supply")
    if supply == "battery" and any(int(r["mA"]) >= 0 or int(r["mW"]) >= 0 for r in rows):
        raise ValueError("Battery discharge was interrupted")
    print("Supply", supply)
    print("Window  Radios  Seconds  RX/s  TX/s  Wi-Fi IRQ/s  SDIO IRQ/s  BT UART/s  CPU %  Gauge mW")
    results = []
    for n, state in enumerate(["on", "off", "on", "off", "on"], 1):
        part = rows[(n-1)*11:n*11]
        if (any(r["radios"] != state or int(r["block"]) != n for r in part)
                or f"complete {n} {state} " not in events):
            raise ValueError(f"Window {n} incomplete or radio verification failed")
        dt = float(part[-1]["seconds"]) - float(part[0]["seconds"])
        if dt < 19 or dt > 30:
            raise ValueError("Unexpected timing")
        def change(key):
            diff = int(part[-1][key]) - int(part[0][key])
            if diff < 0:
                raise ValueError(f"Counter reset during window {n}")
            return diff
        rates = [change(k)/dt for k in ("rx", "tx", "xradio", "mmc1", "uart1")]
        cpu = 100*change("busy")/change("total")
        gauge = mean(int(r["mW"]) for r in part)
        print(f"{n:>6}  {state:>6}  {dt:7.2f}  {rates[0]:4.1f}  {rates[1]:4.1f}  "
              f"{rates[2]:11.2f}  {rates[3]:10.2f}  {rates[4]:9.2f}  {cpu:5.2f}  {gauge:+8.1f}")
        results.append(rates + [cpu, gauge])
    # Bracket each off interval with its two neighbors to reduce drift.
    for i, label in enumerate(("RX/s", "TX/s", "Wi-Fi IRQ/s", "SDIO IRQ/s", "BT UART/s", "CPU %")):
        print(f"{label} on {mean(r[i] for r in results[::2]):.3f}  off {mean(r[i] for r in results[1::2]):.3f}")
    if supply == "battery":
        load = [-r[-1] for r in results]
        baseline = [(load[i-1]+load[i+1])/2 for i in (1, 3)]
        delta = [b-o for b, o in zip(baseline, load[1::2])]
        print(f"Battery draw on {mean(baseline):.1f} mW  off {mean(load[1::2]):.1f} mW")
        print(f"Savings {mean(delta):.1f} mW ({100*mean(delta)/mean(baseline):.1f}%)")
        print(f"Individual comparisons {delta[0]:.1f} and {delta[1]:.1f} mW")
    else:
        print("USB power present. Positive gauge power goes into the battery.")
        print("Total system power and battery savings cannot be inferred.")
    for n in ("3", "5"):
        times = {e[2]: float(e[3]) for e in map(str.split, events.splitlines())
                 if e[:2] == ["wake", n]}
        print(f"Wake before window {n}  adapter {times['bluetooth']-times['start']:.2f}s"
              f"  Wi-Fi associated with IP {times['wifi']-times['start']:.2f}s")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("Usage: python3 summarize-sleep.py samples.csv events.log")
    summarize(*(Path(p).read_text() for p in sys.argv[1:]))

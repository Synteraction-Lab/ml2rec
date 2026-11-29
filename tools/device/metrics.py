"""Samples device metrics over adb once a second until killed: CPU per core, the app's CPU and
threads, memory, the sensor service's memory, and temperatures. Writes one CSV row per sample.

usage: python3 tools/device/metrics.py PACKAGE out.csv
"""

import csv
import re
import subprocess
import sys
import time


def adb(cmd: str) -> str:
    """The command's output, or nothing when adb stalls or the headset is gone."""
    try:
        return subprocess.run(
            ["adb", "shell", cmd], capture_output=True, text=True, timeout=10
        ).stdout
    except subprocess.TimeoutExpired:
        return ""


def cpu_times(stat: str) -> dict[str, tuple[int, int]]:
    out = {}
    for line in stat.splitlines():
        if line.startswith("cpu"):
            parts = line.split()
            values = list(map(int, parts[1:]))
            idle = values[3] + values[4]
            out[parts[0]] = (sum(values), idle)
    return out


def service_memory(text: str) -> dict[str, int]:
    """Magic Leap's sensor service can grow until the headset runs out of memory."""
    out = {}
    for name, pattern in (
        ("sensor_service_rss_kb", r"VmRSS:\s+(\d+)"),
        ("mem_available_kb", r"MemAvailable:\s+(\d+)"),
    ):
        m = re.search(pattern, text)
        if m:
            out[name] = int(m.group(1))
    return out


def temperatures(text: str) -> dict[str, float]:
    temps = {}
    for m in re.finditer(r"Temperature\{mValue=([-\d.]+), mType=(\d+), mName=([^,]+),", text):
        temps[m.group(3)] = float(m.group(1))
    return temps


def main() -> None:
    package, path = sys.argv[1], sys.argv[2]
    clk_tck = 100
    previous, prev_proc, prev_t = None, None, None
    fieldnames: list[str] = []
    rows: list[dict] = []
    with open(path, "w", newline="") as f:
        writer = None
        tick = 0
        while True:
            t = time.time()
            pid = adb(f"pidof {package}").strip()
            stat = adb("cat /proc/stat")
            proc = adb(f"cat /proc/{pid}/stat /proc/{pid}/status 2>/dev/null") if pid else ""
            temps = temperatures(adb("dumpsys thermalservice")) if tick % 5 == 0 else {}
            now = cpu_times(stat)
            row = {"wall_s": round(t, 3), "pid": pid}
            row |= service_memory(
                adb(
                    "P=$(pidof magicleap.hardware.sensors@2.0-service); "
                    "grep VmRSS /proc/$P/status; grep MemAvailable /proc/meminfo"
                )
            )
            if previous:
                for name, (total, idle) in now.items():
                    if name not in previous:
                        continue
                    dt = total - previous[name][0]
                    di = idle - previous[name][1]
                    row[f"{name}_busy_pct"] = round(100.0 * (dt - di) / dt, 1) if dt else 0.0
            fields = proc.split()
            if len(fields) > 15:
                ticks = int(fields[13]) + int(fields[14])
                if prev_proc is not None and prev_t:
                    row["app_cpu_cores"] = round((ticks - prev_proc) / clk_tck / (t - prev_t), 3)
                prev_proc = ticks
                rss = re.search(r"VmRSS:\s+(\d+)", proc)
                threads = re.search(r"Threads:\s+(\d+)", proc)
                row["app_rss_kb"] = int(rss.group(1)) if rss else ""
                row["app_threads"] = int(threads.group(1)) if threads else ""
            for name, value in temps.items():
                row[f"temp_{name}"] = value
            previous, prev_t = now or previous, t
            rows.append(row)
            # CPU use and the app's columns need earlier samples, so columns appear over time.
            # A new column rewrites the file under the wider header.
            if writer is None or set(row) - set(fieldnames):
                fieldnames = sorted(set(fieldnames) | set(row))
                f.seek(0)
                f.truncate()
                writer = csv.DictWriter(f, fieldnames=fieldnames, restval="")
                writer.writeheader()
                writer.writerows(rows)
            else:
                writer.writerow(row)
            f.flush()
            tick += 1
            time.sleep(max(0.0, 1.0 - (time.time() - t)))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""
Finboard PC Monitor Agent (Windows / cross-platform background telemetry daemon).

Collects CPU, GPU, RAM, network throughput, and ping every 1 second and pushes JSON
to the ESP32-S3 Finboard endpoint `POST /api/v1/pc` (with optional X-Api-Key header).

Design rules:
  - Missing or unreadable sensors are ALWAYS sent as JSON `null` (displayed as "--" on LCD),
    never fabricated or coerced to 0.
  - Zero secrets in source code: read host/api_key from local config.json or environment vars
    (FINBOARD_HOST, FINBOARD_API_KEY).
  - Non-blocking ping runs in a background thread so telemetry stays locked to ~1 Hz.
"""

from __future__ import annotations

import argparse
import ctypes
import json
import mmap
import os
import re
import socket
import struct
import subprocess
import sys
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path
from typing import Any, Optional

try:
    import psutil
except ImportError:
    print("[Finboard PC] Missing dependency: psutil. Install with: pip install psutil", file=sys.stderr)
    sys.exit(1)

CREATE_NO_WINDOW = 0x08000000 if os.name == "nt" else 0
SCRIPT_DIR = Path(__file__).resolve().parent
DEFAULT_CONFIG_PATH = SCRIPT_DIR / "config.json"


# --------------------------------------------------------------------------- hardware name cleanup

def shorten_cpu_name(raw: str) -> str:
    s = re.sub(r"\(R\)|\(TM\)|Processor|CPU|with Radeon.*|@\s*[\d.]+\s*GHz", "", raw, flags=re.I)
    s = re.sub(r"\b\d+-Core\b", "", s, flags=re.I)
    s = re.sub(r"\s+", " ", s).strip()
    m = re.search(r"AMD\s+Ryzen\s+(\d+)\s+(\S+)", s, flags=re.I)
    if m:
        return f"R{m.group(1)} {m.group(2)}"[:23]
    m = re.search(r"Intel\s+Core\s+Ultra\s+(\d+)\s+(\S+)", s, flags=re.I)
    if m:
        return f"U{m.group(1)} {m.group(2)}"[:23]
    m = re.search(r"(i[3579]-\w+)", s, flags=re.I)
    if m:
        return m.group(1)[:23]
    return s[:23]


def shorten_gpu_name(raw: str) -> str:
    s = re.sub(r"\b(NVIDIA|GeForce|AMD|Radeon|Intel|Arc|Laptop GPU|Graphics)\b", "", raw, flags=re.I)
    s = re.sub(r"\s+", " ", s).strip()
    return (s or raw.strip())[:23]


def detect_cpu_name() -> str:
    if os.name == "nt":
        try:
            import winreg
            with winreg.OpenKey(
                winreg.HKEY_LOCAL_MACHINE,
                r"HARDWARE\DESCRIPTION\System\CentralProcessor\0",
            ) as key:
                val, _ = winreg.QueryValueEx(key, "ProcessorNameString")
                if isinstance(val, str) and val.strip():
                    return shorten_cpu_name(val)
        except Exception:
            pass
    return ""


def is_windows_admin() -> bool:
    if os.name != "nt":
        return False
    try:
        return bool(ctypes.windll.shell32.IsUserAnAdmin())
    except Exception:
        return False


# --------------------------------------------------------------------------- GPU reader (nvidia-smi)

def read_nvidia_gpu() -> Optional[dict[str, Any]]:
    try:
        proc = subprocess.run(
            [
                "nvidia-smi",
                "--query-gpu=name,utilization.gpu,temperature.gpu,memory.used,memory.total",
                "--format=csv,noheader,nounits",
            ],
            capture_output=True,
            text=True,
            timeout=1.5,
            creationflags=CREATE_NO_WINDOW,
        )
        if proc.returncode != 0 or not proc.stdout.strip():
            return None
        line = proc.stdout.strip().splitlines()[0]
        parts = [p.strip() for p in line.split(",")]
        if len(parts) < 5:
            return None

        def pf(v: str) -> Optional[float]:
            try:
                f = float(v)
                return f if f == f else None
            except ValueError:
                return None

        mem_used_mib = pf(parts[3])
        mem_tot_mib = pf(parts[4])
        return {
            "gpu_name": shorten_gpu_name(parts[0]),
            "gpu_load": pf(parts[1]),
            "gpu_temp": pf(parts[2]),
            "vram_used_gb": round(mem_used_mib / 1024.0, 2) if mem_used_mib is not None else None,
            "vram_total_gb": round(mem_tot_mib / 1024.0, 2) if mem_tot_mib is not None else None,
        }
    except Exception:
        return None


# --------------------------------------------------------------------------- LibreHardwareMonitor HTTP (:8085)

def _parse_lhm_float(val: Any) -> Optional[float]:
    if not isinstance(val, str):
        return None
    m = re.search(r"(-?\d+(?:[.,]\d+)?)", val)
    if not m:
        return None
    try:
        return float(m.group(1).replace(",", "."))
    except ValueError:
        return None


def read_lhm_http(url: str) -> Optional[dict[str, Any]]:
    if not url:
        return None
    try:
        req = urllib.request.Request(url, headers={"Accept": "application/json"})
        with urllib.request.urlopen(req, timeout=0.6) as resp:
            if resp.status != 200:
                return None
            tree = json.loads(resp.read().decode("utf-8", errors="ignore"))
    except Exception:
        return None

    out: dict[str, Any] = {}
    cpu_temps: list[tuple[int, float]] = []
    cpu_clocks: list[float] = []

    def walk(node: dict[str, Any], hw_kind: str = "", hw_name: str = "", group: str = "") -> None:
        text = str(node.get("Text", ""))
        img = str(node.get("ImageURL", "")).lower()
        val = node.get("Value", "")

        if "cpu" in img:
            hw_kind = "cpu"
            hw_name = text
        elif "nvidia" in img or "ati" in img or "intel" in img and "gpu" in text.lower():
            hw_kind = "gpu"
            hw_name = text
        elif text in ("Temperatures", "Load", "Clocks", "Small Data", "Data"):
            group = text

        if val:
            num = _parse_lhm_float(val)
            tl = text.lower()
            if hw_kind == "cpu":
                if group == "Temperatures" and num is not None and 10.0 <= num <= 125.0:
                    prio = 0 if ("package" in tl or "tctl" in tl or "tdie" in tl) else (
                        1 if ("core average" in tl or "core max" in tl) else 2
                    )
                    cpu_temps.append((prio, num))
                elif group == "Clocks" and num is not None and "core" in tl and num > 200.0:
                    cpu_clocks.append(num / 1000.0)
            elif hw_kind == "gpu":
                if hw_name and "gpu_name" not in out:
                    out["gpu_name"] = shorten_gpu_name(hw_name)
                if group == "Temperatures" and num is not None and 10.0 <= num <= 125.0:
                    if "core" in tl or "gpu_temp" not in out:
                        out["gpu_temp"] = num
                elif group == "Load" and num is not None and "gpu core" in tl:
                    out["gpu_load"] = num
                elif group in ("Small Data", "Data") and num is not None:
                    if "gpu memory used" in tl:
                        out["vram_used_gb"] = round(num / 1024.0 if "mb" in str(val).lower() else num, 2)
                    elif "gpu memory total" in tl:
                        out["vram_total_gb"] = round(num / 1024.0 if "mb" in str(val).lower() else num, 2)

        for child in node.get("Children", []) or []:
            if isinstance(child, dict):
                walk(child, hw_kind, hw_name, group)

    if isinstance(tree, dict):
        walk(tree)

    if cpu_temps:
        cpu_temps.sort(key=lambda x: x[0])
        out["cpu_temp"] = round(cpu_temps[0][1], 1)
    if cpu_clocks:
        out["cpu_ghz"] = round(max(cpu_clocks), 2)
    return out if out else None


# --------------------------------------------------------------------------- HWiNFO64 Shared Memory

def read_hwinfo_shm_cpu_temp() -> Optional[float]:
    """Reads CPU Package / Tctl/Tdie temperature from HWiNFO64 Shared Memory if running."""
    if os.name != "nt":
        return None
    try:
        # Read 44-byte HWiNFO_SENSORS_SHARED_MEM2 header
        with mmap.mmap(-1, 44, tagname="Global\\HWiNFO_SENS_SM2", access=mmap.ACCESS_READ) as hdr_mm:
            sig, ver, rev, _poll, _s_off, _s_sz, _s_cnt, r_off, r_sz, r_cnt = struct.unpack(
                "<IIIqIIIIII", hdr_mm.read(44)
            )
        if sig != 0x53695748 or r_cnt == 0 or r_sz < 280 or r_cnt > 4096:
            return None
        total_len = r_off + r_sz * r_cnt
        with mmap.mmap(-1, total_len, tagname="Global\\HWiNFO_SENS_SM2", access=mmap.ACCESS_READ) as mm:
            best: Optional[tuple[int, float]] = None
            for i in range(r_cnt):
                pos = r_off + i * r_sz
                mm.seek(pos)
                rec = mm.read(296)
                if len(rec) < 296:
                    break
                r_type = struct.unpack_from("<I", rec, 0)[0]
                if r_type != 1:  # SENSOR_TYPE_TEMP == 1
                    continue
                label = rec[12:140].split(b"\x00", 1)[0].decode("latin-1", errors="ignore").lower()
                val = struct.unpack_from("<d", rec, 284)[0]
                if not (10.0 <= val <= 125.0):
                    continue
                if "cpu package" in label or "tctl/tdie" in label or "cpu (tctl" in label:
                    prio = 0
                elif "cpu" in label and ("die" in label or "ccd" in label or "core max" in label):
                    prio = 1
                else:
                    continue
                if best is None or prio < best[0]:
                    best = (prio, val)
            return round(best[1], 1) if best else None
    except Exception:
        return None


# --------------------------------------------------------------------------- WMI (LHM/OHM or Admin ACPI)

class WmiTempProbe:
    """Probes WMI temperature providers without spamming subprocesses when unavailable."""

    def __init__(self) -> None:
        self._namespace: Optional[str] = None
        self._checked_at: float = 0.0
        self._admin = is_windows_admin()

    def read_cpu_temp(self) -> Optional[float]:
        if os.name != "nt":
            try:
                temps = psutil.sensors_temperatures()
                for key in ("coretemp", "k10temp", "zenpower", "cpu_thermal", "acpitz"):
                    entries = temps.get(key)
                    if entries:
                        for e in entries:
                            if e.current and 10.0 <= e.current <= 125.0:
                                return round(float(e.current), 1)
            except Exception:
                pass
            return None

        now = time.monotonic()
        # Re-check available WMI namespaces only every 30 s if none found
        if self._namespace is None and (now - self._checked_at) < 30.0:
            return None
        if self._namespace is None:
            self._checked_at = now
            self._namespace = self._detect_namespace()
            if self._namespace is None:
                return None

        val = self._query(self._namespace)
        if val is None:
            # Provider may have been closed; back off for 30 s
            self._namespace = None
            self._checked_at = now
        return val

    def _detect_namespace(self) -> Optional[str]:
        for ns in ("root/LibreHardwareMonitor", "root/OpenHardwareMonitor"):
            if self._query(ns) is not None:
                return ns
        if self._admin and self._query("root/WMI") is not None:
            return "root/WMI"
        return None

    def _query(self, ns: str) -> Optional[float]:
        if ns == "root/WMI":
            cmd = (
                "Get-CimInstance -Namespace root/WMI -ClassName MSAcpi_ThermalZoneTemperature "
                "-ErrorAction SilentlyContinue | ForEach-Object { ($_.CurrentTemperature / 10.0) - 273.15 } "
                "| Select-Object -First 1"
            )
        else:
            cmd = (
                f"Get-CimInstance -Namespace {ns} -ClassName Sensor -ErrorAction SilentlyContinue "
                "| Where-Object { $_.SensorType -eq 'Temperature' -and $_.Name -match 'CPU Package|Tctl|Tdie|Core Average|Core Max' } "
                "| Select-Object -First 1 -ExpandProperty Value"
            )
        try:
            proc = subprocess.run(
                ["powershell", "-NoProfile", "-NonInteractive", "-Command", cmd],
                capture_output=True,
                text=True,
                timeout=1.5,
                creationflags=CREATE_NO_WINDOW,
            )
            if proc.returncode != 0 or not proc.stdout.strip():
                return None
            val = float(proc.stdout.strip().splitlines()[0].replace(",", "."))
            if 15.0 <= val <= 115.0:
                return round(val, 1)
        except Exception:
            pass
        return None


# --------------------------------------------------------------------------- Background Ping Worker

class PingWorker:
    def __init__(self, target: str, period_sec: float = 5.0) -> None:
        self.target = target
        self.period_sec = max(2.0, period_sec)
        self._lock = threading.Lock()
        self._ping_ms: Optional[float] = None
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)

    def start(self) -> None:
        if self.target:
            self._thread.start()

    def stop(self) -> None:
        self._stop.set()

    def get(self) -> Optional[float]:
        with self._lock:
            return self._ping_ms

    def measure_once(self) -> Optional[float]:
        if not self.target:
            return None
        ms = self._icmp_ping()
        if ms is None:
            ms = self._tcp_ping()
        with self._lock:
            self._ping_ms = ms
        return ms

    def _icmp_ping(self) -> Optional[float]:
        try:
            args = (
                ["ping", "-n", "1", "-w", "1000", self.target]
                if os.name == "nt"
                else ["ping", "-c", "1", "-W", "1", self.target]
            )
            proc = subprocess.run(
                args,
                capture_output=True,
                text=True,
                timeout=2.0,
                creationflags=CREATE_NO_WINDOW,
            )
            if proc.returncode != 0:
                return None
            # Matches English "time=14ms" / "time<1ms" and Polish "czas=14ms" / "czas<1ms"
            m = re.search(r"(?:time|czas)\s*[=<]\s*([\d.]+)\s*ms", proc.stdout, flags=re.I)
            if m:
                return round(float(m.group(1)), 1)
        except Exception:
            pass
        return None

    def _tcp_ping(self) -> Optional[float]:
        try:
            t0 = time.perf_counter()
            with socket.create_connection((self.target, 443), timeout=1.0):
                return round((time.perf_counter() - t0) * 1000.0, 1)
        except Exception:
            return None

    def _run(self) -> None:
        while not self._stop.is_set():
            self.measure_once()
            self._stop.wait(self.period_sec)


# --------------------------------------------------------------------------- Telemetry Collector & Sender

class TelemetryAgent:
    def __init__(self, cfg: dict[str, Any]) -> None:
        self.host = str(cfg.get("host") or os.environ.get("FINBOARD_HOST") or "finboard.local").strip()
        self.api_key = str(cfg.get("api_key") or os.environ.get("FINBOARD_API_KEY") or "").strip()
        self.pc_name = str(cfg.get("pc_name") or "").strip()[:23] or socket.gethostname().upper()[:23]
        self.interval = max(0.5, float(cfg.get("interval_sec", 1.0)))
        self.lhm_url = str(cfg.get("lhm_url", "http://127.0.0.1:8085/data.json")).strip()
        self.ping_host = str(cfg.get("ping_host", "1.1.1.1")).strip()

        self.cpu_name = detect_cpu_name()
        self.wmi_probe = WmiTempProbe()
        self.ping = PingWorker(self.ping_host, period_sec=5.0)

        # Prime psutil counters
        psutil.cpu_percent(interval=None)
        self._prev_net = psutil.net_io_counters()
        self._prev_net_t = time.monotonic()

    def collect(self) -> dict[str, Any]:
        now = time.monotonic()
        cpu_load = round(float(psutil.cpu_percent(interval=None)), 1)

        cpu_ghz: Optional[float] = None
        try:
            freq = psutil.cpu_freq()
            if freq and freq.current and freq.current > 0:
                cpu_ghz = round(float(freq.current) / 1000.0, 2)
        except Exception:
            pass

        # RAM
        vm = psutil.virtual_memory()
        ram_total_gb = round(vm.total / (1024.0 ** 3), 1)
        ram_used_gb = round(vm.used / (1024.0 ** 3), 1)
        ram_pct = round(float(vm.percent), 1)

        # Network MB/s
        net_now = psutil.net_io_counters()
        dt = max(0.1, now - self._prev_net_t)
        dn_mbs = max(0.0, (net_now.bytes_recv - self._prev_net.bytes_recv) / (1024.0 * 1024.0) / dt)
        up_mbs = max(0.0, (net_now.bytes_sent - self._prev_net.bytes_sent) / (1024.0 * 1024.0) / dt)
        self._prev_net = net_now
        self._prev_net_t = now

        # GPU (NVIDIA CLI first, then LHM fallback)
        gpu = read_nvidia_gpu() or {}

        # Optional LibreHardwareMonitor HTTP (:8085) for CPU temp/boost clock & non-NVIDIA GPUs
        lhm = read_lhm_http(self.lhm_url)
        cpu_temp: Optional[float] = None
        if lhm:
            if "cpu_temp" in lhm:
                cpu_temp = lhm["cpu_temp"]
            if "cpu_ghz" in lhm:
                cpu_ghz = lhm["cpu_ghz"]
            for k in ("gpu_name", "gpu_load", "gpu_temp", "vram_used_gb", "vram_total_gb"):
                if gpu.get(k) is None and k in lhm:
                    gpu[k] = lhm[k]

        if cpu_temp is None:
            cpu_temp = read_hwinfo_shm_cpu_temp()
        if cpu_temp is None:
            cpu_temp = self.wmi_probe.read_cpu_temp()

        return {
            "pc_name": self.pc_name,
            "cpu_name": self.cpu_name,
            "cpu_load": cpu_load,
            "cpu_temp": cpu_temp,
            "cpu_ghz": cpu_ghz,
            "gpu_name": gpu.get("gpu_name", ""),
            "gpu_load": gpu.get("gpu_load"),
            "gpu_temp": gpu.get("gpu_temp"),
            "vram_used_gb": gpu.get("vram_used_gb"),
            "vram_total_gb": gpu.get("vram_total_gb"),
            "ram_used_gb": ram_used_gb,
            "ram_total_gb": ram_total_gb,
            "ram_pct": ram_pct,
            "net_down_mbs": round(dn_mbs, 2),
            "net_up_mbs": round(up_mbs, 2),
            "ping_ms": self.ping.get(),
        }

    def push(self, payload: dict[str, Any]) -> bool:
        base = self.host if self.host.startswith(("http://", "https://")) else f"http://{self.host}"
        url = f"{base.rstrip('/')}/api/v1/pc"
        data = json.dumps(payload).encode("utf-8")
        headers = {"Content-Type": "application/json"}
        if self.api_key:
            headers["X-Api-Key"] = self.api_key
        req = urllib.request.Request(url, data=data, headers=headers, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=1.5) as resp:
                return 200 <= resp.status < 300
        except Exception:
            return False


def load_config(path: Path) -> dict[str, Any]:
    if path.is_file():
        try:
            return json.loads(path.read_text(encoding="utf-8"))
        except Exception as exc:
            print(f"[Finboard PC] Failed to read {path}: {exc}", file=sys.stderr)
    return {}


def main() -> int:
    ap = argparse.ArgumentParser(description="Finboard PC Monitor background telemetry agent")
    ap.add_argument("--config", type=Path, default=DEFAULT_CONFIG_PATH, help="Path to config.json")
    ap.add_argument("--host", type=str, default="", help="Override Finboard host/IP (e.g. 192.168.0.37)")
    ap.add_argument("--api-key", type=str, default="", help="Override X-Api-Key token")
    ap.add_argument("--once", action="store_true", help="Collect one sample, print JSON, and exit")
    ap.add_argument("--dry-run", action="store_true", help="Print samples without sending HTTP requests")
    ap.add_argument("--verbose", action="store_true", help="Log each push status to stdout")
    args = ap.parse_args()

    cfg = load_config(args.config)
    if args.host:
        cfg["host"] = args.host
    if args.api_key:
        cfg["api_key"] = args.api_key

    agent = TelemetryAgent(cfg)

    if args.once:
        agent.ping.measure_once()
        time.sleep(0.5)  # allow meaningful CPU & network delta
        sample = agent.collect()
        print(json.dumps(sample, indent=2))
        if not args.dry_run:
            ok = agent.push(sample)
            print(f"[Finboard PC] POST http://{agent.host}/api/v1/pc -> {'OK' if ok else 'FAILED'}")
            return 0 if ok else 1
        return 0

    agent.ping.start()
    time.sleep(0.3)
    try:
        while True:
            t0 = time.monotonic()
            sample = agent.collect()
            if args.dry_run:
                print(json.dumps(sample))
            else:
                ok = agent.push(sample)
                if args.verbose:
                    print(
                        f"[{time.strftime('%H:%M:%S')}] -> {agent.host} {'OK' if ok else 'ERR'} "
                        f"CPU={sample['cpu_load']}% ({sample['cpu_temp']}C) "
                        f"GPU={sample['gpu_load']}% ({sample['gpu_temp']}C) "
                        f"RAM={sample['ram_pct']}% NET={sample['net_down_mbs']}/{sample['net_up_mbs']} MB/s"
                    )
            sleep_s = agent.interval - (time.monotonic() - t0)
            if sleep_s > 0.05:
                time.sleep(sleep_s)
    except KeyboardInterrupt:
        agent.ping.stop()
        return 0


if __name__ == "__main__":
    raise SystemExit(main())

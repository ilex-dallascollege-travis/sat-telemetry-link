import argparse
import os
import time
from datetime import timedelta
from pathlib import Path

import numpy as np
import requests
from skyfield.api import EarthSatellite, load, wgs84

SPEED_OF_LIGHT_KM_S = 299792.458

# Offline fallback TLE (ISS) used only if CelesTrak is unreachable
FALLBACK_TLE = (
    "ISS (ZARYA) [OFFLINE SAMPLE]",
    "1 25544U 98067A   26341.50000000  .00016717  00000-0  29850-3 0  9995",
    "2 25544  51.6416 247.4627 0006703 130.5360 325.0288 15.49815350481014",
)


def fetch_tle(norad_id: int, cache_dir: Path, max_age_hours: float = 6.0):
    cache_file = cache_dir / f"cache_{norad_id}.tle"
    if cache_file.exists():
        age_sec = time.time() - cache_file.stat().st_mtime
        if age_sec < max_age_hours * 3600:
            lines = [ln.strip() for ln in cache_file.read_text(encoding="ascii").splitlines() if ln.strip()]
            if len(lines) >= 3:
                return lines[0], lines[1], lines[2], "cache"

    url = f"https://celestrak.org/NORAD/elements/gp.php?CATNR={norad_id}&FORMAT=TLE"
    try:
        resp = requests.get(url, timeout=10)
        resp.raise_for_status()
        lines = [ln.strip() for ln in resp.text.splitlines() if ln.strip()]
        if len(lines) >= 3 and lines[1].startswith("1 ") and lines[2].startswith("2 "):
            cache_file.write_text("\n".join(lines[:3]) + "\n", encoding="ascii")
            return lines[0], lines[1], lines[2], "celestrak"
    except requests.RequestException as exc:
        print(f"[WARN] CelesTrak fetch failed ({exc}); using offline fallback TLE.")

    return FALLBACK_TLE[0], FALLBACK_TLE[1], FALLBACK_TLE[2], "offline-fallback"


def compute_look_angles(sat, observer, t, carrier_mhz: float):
    topo = (sat - observer).at(t)
    alt, az, dist = topo.altaz()
    pos_km = topo.position.km
    vel_km_s = topo.velocity.km_per_s
    range_km = float(np.linalg.norm(pos_km))
    range_rate_km_s = float(np.dot(pos_km, vel_km_s) / range_km)
    doppler_khz = -(range_rate_km_s / SPEED_OF_LIGHT_KM_S) * (carrier_mhz * 1000.0)
    return {
        "az_deg": az.degrees,
        "el_deg": alt.degrees,
        "range_km": dist.km,
        "range_rate_km_s": range_rate_km_s,
        "doppler_khz": doppler_khz,
    }


def find_passes(sat, observer, ts, hours: float, min_elev: float):
    t0 = ts.now()
    t1 = ts.from_datetime(t0.utc_datetime() + timedelta(hours=hours))
    t_events, events = sat.find_events(observer, t0, t1, altitude_degrees=min_elev)

    passes = []
    current = {}
    for t, ev in zip(t_events, events):
        if ev == 0:
            current = {"aos": t}
        elif ev == 1 and "aos" in current:
            current["max"] = t
        elif ev == 2 and "aos" in current:
            current["los"] = t
            if "max" in current:
                passes.append(current)
            current = {}
    return passes


def save_skyplot(sat, observer, ts, best_pass, out_path: Path, lat: float, lon: float):
    try:
        import matplotlib.pyplot as plt
    except ImportError:
        print("[WARN] matplotlib not installed; skipping skyplot generation.")
        return

    samples = ts.linspace(best_pass["aos"], best_pass["los"], 120)
    alt, az, _ = (sat - observer).at(samples).altaz()
    r = 90.0 - alt.degrees
    theta = az.radians

    fig = plt.figure(figsize=(6.5, 6.5), facecolor="#0d1117")
    ax = fig.add_subplot(111, projection="polar", facecolor="#161b22")
    ax.set_theta_zero_location("N")
    ax.set_theta_direction(-1)
    ax.set_ylim(0, 90)
    ax.set_yticks([0, 30, 60, 90])
    ax.set_yticklabels(["90 deg", "60 deg", "30 deg", "0 deg"], color="#8b949e", fontsize=8)
    ax.tick_params(axis="x", colors="#c9d1d9")
    ax.grid(color="#30363d", linestyle="--", linewidth=0.8)

    ax.plot(theta, r, color="#58a6ff", linewidth=2.4, label="Ground Track")
    ax.scatter([theta[0]], [r[0]], color="#3fb950", s=60, zorder=5, label="AOS")
    ax.scatter([theta[-1]], [r[-1]], color="#f85149", s=60, zorder=5, label="LOS")

    max_idx = int(np.argmax(alt.degrees))
    ax.scatter([theta[max_idx]], [r[max_idx]], color="#d29922", s=70, zorder=6,
               label=f"Max El ({alt.degrees[max_idx]:.1f} deg)")

    aos_str = best_pass["aos"].utc_strftime("%Y-%m-%d %H:%M UTC")
    ax.set_title(
        f"{sat.name} Pass Skyplot\nStation ({lat:.4f}, {lon:.4f}) | AOS {aos_str}",
        color="#f0f6fc",
        pad=18,
        fontsize=11,
    )
    ax.legend(loc="lower right", bbox_to_anchor=(1.15, -0.05), facecolor="#161b22",
              edgecolor="#30363d", labelcolor="#f0f6fc", fontsize=8)

    out_path.parent.mkdir(parents=True, exist_ok=True)
    fig.savefig(out_path, dpi=150, bbox_inches="tight", facecolor=fig.get_facecolor())
    plt.close(fig)
    print(f"Saved radar skyplot -> {out_path}")


def main():
    parser = argparse.ArgumentParser(description="Ground-Station Satellite Pass & Doppler Tracker")
    parser.add_argument("--norad", type=int, default=25544, help="NORAD Catalog ID (default: 25544 ISS)")
    parser.add_argument("--lat", type=float, default=32.7459, help="Observer latitude (deg)")
    parser.add_argument("--lon", type=float, default=-96.9978, help="Observer longitude (deg)")
    parser.add_argument("--elev", type=float, default=157.0, help="Observer elevation (meters)")
    parser.add_argument("--hours", type=float, default=24.0, help="Lookahead window (hours)")
    parser.add_argument("--min-elev", type=float, default=10.0, help="Minimum pass elevation (deg)")
    parser.add_argument("--freq-mhz", type=float, default=2200.0, help="Downlink carrier frequency (MHz)")
    parser.add_argument("--plot", type=str, default="docs/pass_skyplot.png", help="Skyplot output path")
    args = parser.parse_args()

    ts = load.timescale()
    cache_dir = Path("tracker")
    name, l1, l2, source = fetch_tle(args.norad, cache_dir)
    sat = EarthSatellite(l1, l2, name, ts)
    observer = wgs84.latlon(args.lat, args.lon, elevation_m=args.elev)

    now = ts.now()
    cur = compute_look_angles(sat, observer, now, args.freq_mhz)
    vis = "IN VIEW" if cur["el_deg"] > 0 else "BELOW HORIZON"

    print(f"=== Ground-Station Tracker ({source}) ===")
    print(f"  Target        : {sat.name} (NORAD {args.norad})")
    print(f"  Station       : lat={args.lat:.4f}, lon={args.lon:.4f}, elev={args.elev:.1f} m")
    print(f"  UTC Time      : {now.utc_strftime('%Y-%m-%d %H:%M:%S UTC')}")
    print(f"  Status        : {vis}")
    print(f"  Look Angles   : Az={cur['az_deg']:.2f} deg | El={cur['el_deg']:.2f} deg")
    print(f"  Slant Range   : {cur['range_km']:.2f} km (rate {cur['range_rate_km_s']:+.3f} km/s)")
    print(f"  Doppler Shift : {cur['doppler_khz']:+.3f} kHz @ {args.freq_mhz:.1f} MHz\n")

    passes = find_passes(sat, observer, ts, args.hours, args.min_elev)
    if not passes:
        print(f"No passes above {args.min_elev:.1f} deg in the next {args.hours:.1f} hours.")
        return

    print(f"Upcoming Passes (Next {args.hours:.0f}h, Min El {args.min_elev:.0f} deg):")
    print(f"{'#':<3} {'AOS (UTC)':<20} {'Max El':>8} {'Duration':>10} {'AOS Az':>8} {'LOS Az':>8}")
    print("-" * 63)

    best_pass = None
    best_el = -1.0
    for idx, p in enumerate(passes, 1):
        aos_info = compute_look_angles(sat, observer, p["aos"], args.freq_mhz)
        max_info = compute_look_angles(sat, observer, p["max"], args.freq_mhz)
        los_info = compute_look_angles(sat, observer, p["los"], args.freq_mhz)
        dur_sec = int(round((p["los"] - p["aos"]) * 86400.0))

        if max_info["el_deg"] > best_el:
            best_el = max_info["el_deg"]
            best_pass = p

        print(
            f"{idx:<3} {p['aos'].utc_strftime('%Y-%m-%d %H:%M:%S'):<20} "
            f"{max_info['el_deg']:>7.1f}d {dur_sec:>8} s "
            f"{aos_info['az_deg']:>7.1f}d {los_info['az_deg']:>7.1f}d"
        )

    if best_pass and args.plot:
        print()
        save_skyplot(sat, observer, ts, best_pass, Path(args.plot), args.lat, args.lon)


if __name__ == "__main__":
    main()

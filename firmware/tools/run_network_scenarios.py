"""Run real acquisition/DSP plus virtual Wi-Fi/MQTT at increasing host scale."""
import csv
from pathlib import Path
import subprocess
root = Path(__file__).resolve().parents[1]
for count in (1, 4, 8, 16, 32):
    path = root / "results" / f"wifi_mqtt_{count}_nodes.csv"
    with path.open("w") as stream:
        subprocess.run([str(root / "platforms/host/network_scenario"), str(count)], stdout=stream, check=True, cwd=root)
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    assert len(rows) == count
    assert all(int(row["features_windows"]) >= 1 for row in rows)
    print(f"PASS {count} nodes: real DSP windows={sum(int(r['features_windows']) for r in rows)}; "
          f"broker receipts={sum(int(r['broker_receipts']) for r in rows)}; "
          f"PUBACKs={sum(int(r['pubacks']) for r in rows)}; "
          f"admission overflows={sum(int(r['queue_full']) for r in rows)}; {path.name}")

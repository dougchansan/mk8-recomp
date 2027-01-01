"""Exercise the actual BufferMap path, including retirement/recreation and bounded logs."""
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

flags = getattr(subprocess, "CREATE_NO_WINDOW", 0) | getattr(subprocess, "NORMAL_PRIORITY_CLASS", 0)
cases = {
    "off": {},
    "range": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_FIRST_FRAME": "100", "NX_POOL_LINEAGE_LAST_FRAME": "102"},
    "registers": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_FIRST_FRAME": "100", "NX_POOL_LINEAGE_LAST_FRAME": "102", "NX_POOL_LINEAGE_REGISTERS": "0,19,20,31"},
    "invalid-registers": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_FIRST_FRAME": "100", "NX_POOL_LINEAGE_LAST_FRAME": "102", "NX_POOL_LINEAGE_REGISTERS": "19,19"},
    "partial-window": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_FIRST_FRAME": "100"},
    "state-only": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_REGISTERS": "19"},
    "cap": {"NX_POOL_LINEAGE": "1", "NX_POOL_LINEAGE_FIRST_FRAME": "100", "NX_POOL_LINEAGE_LAST_FRAME": "102", "NX_POOL_LINEAGE_REGISTERS": "0,19,20,31"},
}
hex_fields = {"buffer", "pool", "offset", "bytes", "cpu", "gpu", "lr"}
total_maps = 0
for mode, options in cases.items():
    with tempfile.TemporaryDirectory(prefix="native-buffer-lineage-") as temporary:
        root = Path(temporary).resolve()
        assert root.parent == Path(tempfile.gettempdir()).resolve() and root.name.startswith("native-buffer-lineage-")
        (root / "buffer_lineage_fixture.bin").write_bytes(bytes(64))
        log = root / "native.log"
        env = {key: value for key, value in os.environ.items() if not key.startswith("NX_")}
        env.update(NX_LOG=str(log), NX_LOG_STDERR="0", NX_HEADLESS="1", NX_POWER_PROFILE="0", NX_DATA_ROOT=str(root / "data"))
        env.update(options)
        result = subprocess.run([sys.argv[1], "--buffer-lineage", str(root), "cap" if mode == "cap" else "plain"],
                                env=env, capture_output=True, text=True, timeout=30, check=True, creationflags=flags)
        summary = re.search(r"native_buffer_lineage checks=(\d+) maps=(\d+) title_modules=0 authored_modules=1 GPU_initialized=0 PASS", result.stdout)
        assert summary, result.stdout
        maps = int(summary[2])
        assert maps == (8199 if mode == "cap" else 5)
        total_maps += maps
        expected = []
        for line in result.stdout.splitlines():
            if line.startswith("buffer-lineage-expected: "):
                fields = dict(word.split("=", 1) for word in line.split()[1:])
                expected.append({key: int(value, 16 if key in hex_fields else 10) if key != "label" else value for key, value in fields.items()})
        assert len(expected) == 5
        rows, truncations = [], []
        for line in log.read_text().splitlines():
            if line.startswith("pool-lineage: v=1 truncated "):
                truncations.append(line)
            elif line.startswith("pool-lineage: v=1 "):
                fields = dict(word.split("=", 1) for word in line.split()[1:])
                assert fields.pop("action") == "map-buffer"
                registers = fields.pop("regs")
                row = {key: int(value, 16 if key in hex_fields else 10) for key, value in fields.items()}
                row["registers"] = {} if registers == "-" else {int(index): int(value, 16) for index, value in (item.split(":") for item in registers.split(","))}
                rows.append(row)
        enabled = mode in {"range", "registers", "cap"}
        assert len(rows) == (8192 if mode == "cap" else 3 if enabled else 0), (mode, len(rows))
        assert len(truncations) == (1 if mode == "cap" else 0)
        for index, row in enumerate(rows):
            wanted = expected[index + 1] if index < 3 else expected[-1]
            for key in ["buffer", "pool", "offset", "bytes", "cpu", "gpu", "found"]:
                assert row[key] == wanted[key], (mode, index, key, row, wanted)
            assert row["seq"] == index + 1 and row["frame"] == (100 if index >= 3 else wanted["frame"])
            assert row["host"] > 0 and row["lr"] == 0xa10000000000001e
            if mode in {"registers", "cap"}:
                assert row["registers"] == {0: wanted["buffer"], 19: 0xa100000000000013, 20: 0xa100000000000014, 31: 0xa10000000000001f}
            else:
                assert row["registers"] == {}
        print(f"native buffer lineage mode={mode} maps={maps} records={len(rows)} truncations={len(truncations)} PASS")
print(f"native buffer lineage stream cases={len(cases)} original_maps={total_maps} CPU_state_unchanged=1 PASS")

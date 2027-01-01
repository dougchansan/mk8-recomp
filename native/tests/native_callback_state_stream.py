"""Exercise before/after state observations through the actual native loader."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def fields(line, prefix):
    return dict(word.split("=", 1) for word in line[len(prefix):].split(";", 1)[0].split())


def decode(text):
    assert len(text) == 32
    raw = bytes.fromhex(text)
    return int.from_bytes(raw[:8], "little"), int.from_bytes(raw[8:], "little")


for mode in ["valid", "partial", "oversized", "no-callback"]:
    with tempfile.TemporaryDirectory(prefix="native-callback-state-") as temporary:
        log = Path(temporary) / "native.log"
        env = {key: value for key, value in os.environ.items() if not key.startswith("NX_")}
        env["NX_LOG"] = str(log)
        result = subprocess.run([sys.argv[1], "--callback-state", mode], env=env,
                                capture_output=True, text=True, timeout=15, check=True)
        assert "original_calls=53 dispatches=4 caught=1" in result.stdout, (mode, result.stdout, result.stderr)
        assert f"mode={mode} PASS" in result.stdout
        body = log.read_text()
        rows = [fields(line, "call phase state: ") for line in body.splitlines()
                if line.startswith("call phase state: ")]
        summaries = [fields(line, "call phase state summary: ") for line in body.splitlines()
                     if line.startswith("call phase state summary: ")]
        if mode != "valid":
            assert "call phase: disabled invalid callback state configuration" in body
            assert not rows and not summaries
            print(result.stdout.strip())
            continue
        assert len(rows) == 44 and len(summaries) == 3
        assert [int(row["entries"]) for row in summaries] == [11, 32, 1]
        assert [int(row["dropped_calls"]) for row in summaries] == [0, 8, 0]
        assert len({row["tid"] for row in rows}) == 2
        assert {int(row["frame"]) for row in rows} == {0, 1, 2}
        first = [row for row in rows if row["frame"] == "0"]
        initial, second = 0x1111000000000000, 0x2222000000000000
        for index, (before, after) in enumerate([(0, 1), (1, 2), (2, 4), (3, 4), (4, 5)]):
            row = first[index]
            assert int(row["index"]) == index and int(row["bytes"]) == 16
            assert row["before_readable"] == row["after_readable"] == "1"
            assert decode(row["before"]) == (initial + before, second ^ (before & 1))
            assert decode(row["after"]) == (initial + after, second ^ (after & 1))
        assert first[3]["depth"] == "1" and first[2]["depth"] == "0"
        assert first[4]["threw"] == "1"
        for row in first[5:10]:
            assert row["before_readable"] == row["after_readable"] == "0"
            assert row["before"] == row["after"] == "-"
        assert first[10]["before_readable"] == "1" and first[10]["after_readable"] == "0"
        assert decode(first[10]["before"]) == (initial + 5, second ^ 1)
        assert first[10]["after"] == "-"
        capacity = [row for row in rows if row["frame"] == "1"]
        for index, row in enumerate(capacity):
            assert int(row["index"]) == index
            assert decode(row["before"]) == (initial + 6 + index, second ^ (index & 1))
            assert decode(row["after"]) == (initial + 7 + index, second ^ ((index + 1) & 1))
        worker = next(row for row in rows if row["frame"] == "2")
        assert decode(worker["before"]) == (initial + 46, second)
        assert decode(worker["after"]) == (initial + 47, second ^ 1)
        print(result.stdout.strip())
print("native state stream exact bytes/nesting/exception/range/revocation/cap/thread/config controls passed")

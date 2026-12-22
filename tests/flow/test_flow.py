"""Runs all scenarios (four servers at a time) and compares their records with the golden ones.

    pytest tests/flow                                  the server in this folder
    FLOW_ROOT=/old/version pytest tests/flow           the same scenarios against another version
    FLOW_WRITE=1 pytest tests/flow                     accept the current behaviour as golden (look at the diff!)
"""
import difflib
import json
import os
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
from harness import Kiste  # noqa: E402
from scenarios import SCENARIOS  # noqa: E402

_pool = ThreadPoolExecutor(int(os.environ.get("FLOW_PARALLEL", "4")))


def run(name: str) -> dict:
    fn, env = SCENARIOS[name]
    with Kiste(**env) as k:
        fn(k)
        return k.record()


@pytest.fixture(scope="session")
def records(request):
    names = [i.callspec.params["name"] for i in request.session.items if "records" in getattr(i, "fixturenames", ())]
    return {n: _pool.submit(run, n) for n in names}


@pytest.mark.parametrize("name", list(SCENARIOS))
def test_flow(name, records):
    got = json.loads(json.dumps(records[name].result()))
    golden = HERE / "golden" / f"{name}.json"
    if os.environ.get("FLOW_WRITE"):
        golden.write_text(json.dumps(got, ensure_ascii=False, indent=1, sort_keys=True) + "\n")
    want = json.loads(golden.read_text())
    if got != want:
        a, b = (json.dumps(x, ensure_ascii=False, indent=1, sort_keys=True).splitlines() for x in (want, got))
        pytest.fail(f"{name} differs from its golden record:\n"
                    + "\n".join(difflib.unified_diff(a, b, "golden", "now", n=2, lineterm="")), pytrace=False)


def test_no_forgotten_golden_records():
    assert {p.stem for p in (HERE / "golden").glob("*.json")} == set(SCENARIOS)

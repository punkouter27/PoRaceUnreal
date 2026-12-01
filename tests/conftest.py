import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parent.parent
RACESIM = ROOT / "tools" / "racesim"


@pytest.fixture
def run_racesim():
    """Run a tools/racesim script the way its docstring says (cwd tools/racesim), returning the CompletedProcess."""

    def run(*args, timeout=600):
        return subprocess.run(
            [sys.executable, *args], cwd=RACESIM, capture_output=True, text=True, timeout=timeout, check=False
        )

    return run

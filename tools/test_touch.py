"""Compile/run hardware-independent touch regression tests using the shared runner."""
from pathlib import Path
import sys
import test_filter

if __name__ == "__main__":
    test_filter.SOURCE = Path(__file__).resolve().parents[1] / "tests/touch_hold_test.cpp"
    test_filter.BUILD = test_filter.ROOT / "build/touch-tests"
    sys.exit(test_filter.main())

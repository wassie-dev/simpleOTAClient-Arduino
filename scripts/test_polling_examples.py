import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HARNESS = ROOT / "scripts" / "polling_example_harness.cpp"
EMPTY_HEADERS = ("WiFi.h", "Preferences.h", "esp_log.h")
ESP_ERR = """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
"""


class PollingExamplesTest(unittest.TestCase):
    def run_trial(self, example: str) -> None:
        sketch = ROOT / "examples" / example / f"{example}.ino"
        with tempfile.TemporaryDirectory() as tmp:
            for name in EMPTY_HEADERS:
                Path(tmp, name).touch()
            Path(tmp, "esp_err.h").write_text(ESP_ERR)
            program = Path(tmp, "trial")
            subprocess.run(
                ["g++", "-std=c++17", f"-I{tmp}", f"-I{ROOT / 'src'}",
                 f'-DSKETCH="{sketch}"', str(HARNESS), "-o", str(program)],
                check=True,
            )
            result = subprocess.run([str(program)], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_basic_keeps_a_healthy_update(self):
        self.run_trial("BasicOTA")

    def test_advanced_keeps_a_healthy_update(self):
        self.run_trial("AdvancedOTA")


if __name__ == "__main__":
    unittest.main()

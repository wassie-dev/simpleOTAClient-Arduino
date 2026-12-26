import subprocess
import tempfile
import unittest
from itertools import product
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HARNESS = ROOT / "scripts" / "example_harness.cpp"
EMPTY_HEADERS = ("WiFi.h", "Preferences.h", "esp_log.h")
ESP_ERR = """#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
"""


UNIT_SERIALS = ("", "unit-7")
SERVER_ANSWERS = ("offer", "idle")


class ExamplesTest(unittest.TestCase):
    def build(self, sketch: Path, directory: str) -> str:
        for name in EMPTY_HEADERS:
            Path(directory, name).touch()
        Path(directory, "esp_err.h").write_text(ESP_ERR)
        program = str(Path(directory, "trial"))
        subprocess.run(
            ["g++", "-std=c++17", f"-I{directory}", f"-I{ROOT / 'src'}",
             f'-DSKETCH="{sketch}"', str(HARNESS), "-o", program],
            check=True,
        )
        return program

    def test_every_example_registers_and_keeps_only_a_healthy_update(self):
        sketches = sorted(ROOT.glob("examples/*/*.ino"))
        self.assertTrue(sketches)
        for sketch in sketches:
            with tempfile.TemporaryDirectory() as directory:
                program = self.build(sketch, directory)
                for serial, answer in product(UNIT_SERIALS, SERVER_ANSWERS):
                    with self.subTest(sketch.stem, serial=serial, answer=answer):
                        result = subprocess.run(
                            [program, serial, answer], capture_output=True, text=True, timeout=10
                        )
                        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()

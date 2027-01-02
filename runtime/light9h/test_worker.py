"""Offline checks for the 9H Light single-turn JSON worker."""
from importlib.util import find_spec
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock

from light_model import SHA256, verified
from light_rules import Decision
from worker import MAX_REQUEST, decide, serve


def frame(text, index):
    return json.dumps({"text": text, "index": index}, ensure_ascii=False).encode("utf-8") + b"\n"


def proposal(label, confidence=0.99):
    return Mock(limit=0.8, select=Mock(return_value=(label, confidence)))


class WithCatalog(unittest.TestCase):
    def setUp(self):
        self.index = {
            "devices": [
                {"id": "window", "name": "фрамуга", "room": "r1", "ops": ["open", "close"]},
                {"id": "light", "name": "лампа", "room": "r2", "ops": ["on", "off", "set", "status"],
                 "unit": "%", "min": 0, "max": 100},
                {"id": "motor", "name": "шпиндель", "room": "", "ops": ["inc", "dec"]},
            ],
            "objects": {"фрамугу": [0], "лампу": [1], "лампа": [1], "шпиндель": [2]},
            "locations": {"кабинете": ["r2"]},
        }


class WorkerTests(WithCatalog):
    def test_artifact_pins(self):
        with tempfile.TemporaryDirectory() as directory:
            for name in SHA256:
                path = Path(directory)
                (path / name).write_bytes(b"not the expected model")
                with self.assertRaises(ValueError):
                    verified(path, name)

    def test_malformed_input_and_catalog(self):
        for line in (b"{}", b"\xff", b"[]", b"{", frame("я" * 97, self.index)):
            self.assertEqual(decide(None, line).why, "invalid")
        for indices in ([-1], [True], [], [4], [1, 1]):
            self.index["objects"]["лампу"] = indices
            self.assertEqual(decide(None, frame("Включи лампу", self.index)).why, "invalid")

    def test_truncated_frame(self):
        for line in (b"{}", b"x" * (MAX_REQUEST + 1) + b"\n"):
            output = io.StringIO()
            with self.assertRaises(ValueError):
                serve(None, io.BytesIO(line), output)
            self.assertEqual(output.getvalue(), '{"ready":true}\n')

    def test_model_failure_rejects(self):
        model = proposal("on")
        model.select.side_effect = RuntimeError("no model")
        self.assertEqual(decide(model, frame("Включи лампу", self.index)).why, "inference")
        for low in (0.79, float("nan"), float("inf")):
            self.assertEqual(decide(proposal("on", low), frame("Включи лампу", self.index)).why,
                             "confidence")

    def test_read_only_request(self):
        self.assertEqual(decide(proposal("status"), frame("Как работает лампа?", self.index)),
                         Decision("status", "light"))
        self.assertEqual(decide(proposal("on"), frame("Скажи, включена ли лампа?", self.index)).action,
                         "reject")

    def test_capability_and_veto(self):
        for text in ("Включи фрамугу", "Включи лампу в подвале", "Включи лампу после обеда",
                     "Если похолодает, включи лампу", "Не включай лампу", "Включи лампу по команде"):
            with self.subTest(text=text):
                self.assertEqual(decide(proposal("on"), frame(text, self.index)).action, "reject")

    def test_live_request_catalog_only(self):
        first = frame("Как работает лампа?", self.index)
        self.index["devices"][1]["id"] = "new_light"
        second = frame("Как работает лампа?", self.index)
        output = io.StringIO()
        serve(proposal("status"), io.BytesIO(first + b"x\n" + second), output)
        ready, old, bad, new = map(json.loads, output.getvalue().splitlines())
        self.assertEqual(ready, {"ready": True})
        self.assertEqual(old, {"action": "status", "device": "light", "unit": None,
                               "value": None, "why": "allow"})
        self.assertEqual(bad["action"], "reject")
        self.assertIsNone(bad["device"])
        self.assertEqual(new["device"], "new_light")

    def test_normalized_alias_collision(self):
        self.index["objects"].update({"лампа_у_окна": [1], "Лампа-у-окна": [0]})
        reply = decide(proposal("on"), frame("Включи лампа у окна", self.index))
        self.assertEqual(reply.action, "reject")
        self.index["locations"]["лампа"] = ["r1"]
        self.assertEqual(decide(None, frame("Включи лампу", self.index)).why, "invalid")


@unittest.skipUnless(find_spec("pymorphy3"), "Install requirements.txt")
class MorphologyTests(WithCatalog):
    def test_deferred_events(self):
        for label, text in (("open", "Увидишь поднятую руку садовника — открывай фрамугу."),
                            ("inc", "Со второго моего хлопка ускорь шпиндель.")):
            with self.subTest(text=text):
                self.assertEqual(decide(proposal(label), frame(text, self.index)).action, "reject")
        self.assertEqual(decide(proposal("open"), frame("Откроешь фрамугу?", self.index)),
                         Decision("open", "window"))

    def test_value_and_unit(self):
        self.assertEqual(decide(proposal("set"), frame("Установи лампу на 65%", self.index)),
                         Decision("set", "light", 65, "%"))
        for value in ("-10%", "101%", "19 градусов", "около 50%", "60% или 70%"):
            line = frame("Установи лампу на " + value, self.index)
            self.assertEqual(decide(proposal("set"), line).action, "reject")

    def test_no_pending_question(self):
        self.index["devices"].append({"id": "other", "name": "лампа", "room": "r1", "ops": ["on"]})
        self.index["objects"]["лампу"].append(3)
        model = proposal("on")
        self.assertEqual(decide(model, frame("Включи лампу", self.index)), Decision("ask", why="ask"))
        self.assertEqual(decide(model, frame("В кабинете", self.index)).action, "reject")
        self.assertEqual(decide(model, frame("Включи лампу в кабинете", self.index)), Decision("on", "light"))


if __name__ == "__main__":
    unittest.main()

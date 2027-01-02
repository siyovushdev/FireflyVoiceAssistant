#!/usr/bin/env python3
"""One UTF-8 JSON request and response per line. Decisions only, no device access."""
import argparse
from dataclasses import asdict
import json
from pathlib import Path
import sys

# Keep the ARM64 environment private to this process (wake uses a different Python).
private_packages = Path(__file__).resolve().parent / "deps" / "site"
if private_packages.is_dir():
    sys.path.insert(1, str(private_packages))

from light_model import Classifier
from light_rules import Catalog, morphology, predict, reject


MAX_REQUEST = 2 * 1024 * 1024


def decide(model, line):
    try:
        request = json.loads(line.decode("utf-8"))
        catalog = Catalog(request["index"])
        text = request["text"]
    except (ValueError, KeyError, TypeError, AttributeError, RecursionError):
        return reject("invalid")
    try:
        return predict(catalog, model, text)
    except Exception:
        # Never pass a previous prediction on inference or input failure.
        return reject("inference")


def serve(model, source, output):
    print('{"ready":true}', file=output, flush=True)
    while True:
        line = source.readline(MAX_REQUEST + 1)
        if not line:
            return
        if not line.endswith(b"\n"):
            # A truncated frame must never become two different commands.
            raise ValueError("Invalid 9H Light frame length")
        decision = decide(model, line)
        print(json.dumps(asdict(decision), separators=(",", ":"), allow_nan=False),
              file=output, flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--model-dir", required=True, type=Path)
    args = parser.parse_args()
    if not args.model_dir.is_absolute():
        parser.error("--model-dir must be absolute")
    model = Classifier(args.model_dir)
    morphology()
    model.select("Включи прибор.")
    serve(model, sys.stdin.buffer, sys.stdout)


if __name__ == "__main__":
    main()

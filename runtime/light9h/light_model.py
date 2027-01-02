"""Frozen 9H Light classifier. Only verified local artifacts are loaded."""
import hashlib
import json
import math


LABELS = ("reject", "on", "off", "open", "close", "inc", "dec", "set", "start", "stop", "status")
SHA256 = {
    "model.onnx": "7e33eb904acf563742e01cdd4df74cc53588503d87159afeea2c07e514c5c501",
    "policy.json": "257cecb2a7ec105dc476a3e2b7416a0908e180645d74f774de17a4f42c8b1fbe",
    "tokenizer.json": "45cc9f974145661db6bc020795839d1dc371adc19a9c78b910393209b4fe5efc",
}


def verified(directory, name):
    content = (directory / name).read_bytes()
    if hashlib.sha256(content).hexdigest() != SHA256[name]:
        raise ValueError(f"9H Light {name} SHA256 mismatch")
    return content


class Classifier:
    def __init__(self, directory):
        from tokenizers import Tokenizer
        import onnxruntime as ort

        policy = json.loads(verified(directory, "policy.json"))
        if tuple(policy["labels"]) != LABELS or policy["threshold"] != 0.8:
            raise ValueError("Invalid 9H Light policy")
        self.limit = policy["threshold"]
        self.tokenizer = Tokenizer.from_str(verified(directory, "tokenizer.json").decode("utf-8"))
        self.tokenizer.no_padding()
        self.tokenizer.no_truncation()
        options = ort.SessionOptions()
        options.intra_op_num_threads = options.inter_op_num_threads = 1
        options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        options.graph_optimization_level = ort.GraphOptimizationLevel.ORT_ENABLE_ALL
        self.model = ort.InferenceSession(verified(directory, "model.onnx"), options,
                                          providers=["CPUExecutionProvider"])

    def select(self, text):
        import numpy as np

        tokens = self.tokenizer.encode(text)
        if len(tokens.ids) > 512:
            raise ValueError("RuBERT input too long")
        logits = self.model.run(None, {
            "input_ids": np.array([tokens.ids], np.int64),
            "attention_mask": np.array([tokens.attention_mask], np.int64),
            "token_type_ids": np.array([tokens.type_ids], np.int64),
        })[0]
        if logits.shape != (1, len(LABELS)) or not np.isfinite(logits).all():
            raise ValueError("Invalid RuBERT output")
        values = logits[0].astype("float64")
        best = int(values.argmax())
        confidence = 1 / sum(math.exp(value - values[best]) for value in values)
        return LABELS[best], confidence

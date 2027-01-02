"""IPC fixture only. It never imports inference packages or opens a device."""
import json
import sys

print('{"ready":true}', flush=True)
for line in sys.stdin:
    request = json.loads(line)
    assert set(request) == {"index", "text"}
    assert "bindings" not in request["index"]
    text = request["text"]
    if text == "Остановить процесс":
        break
    action, device, why = {
        "Включи лампу в кабинете": ("reject", None, "unsafe"),
        "Где включить лампу": ("ask", None, "ask"),
        "Лампа в кабинете работает": ("status", "fixture", "allow"),
    }.get(text, ("on", "fixture", "allow"))
    print(json.dumps(dict(action=action, device=device, value=None, unit=None, why=why)), flush=True)

"""Isolated HTTPS fixture. Test executable links a loopback-only curl wrapper."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import ssl
import subprocess
import sys
import tempfile
import threading
from uuid import UUID


GIGA_KEY = 'U1lOVEhFVElDOktFWQ=='
BAD_TOKEN_KEY = 'U1lOVEhFVElDOkJBRA=='
ACCESS_TOKEN = 'synthetic-access-token'
BAIDU_KEY = 'bce-v3/ALTAK-fixture/fixture0123456'


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.seen.append("redirect followed")
        self.send_error(404)

    def oauth(self, data):
        self.server.seen.append('oauth')
        assert self.headers.get_content_type() == 'application/x-www-form-urlencoded'
        assert self.headers['Accept'] == 'application/json'
        assert data == b'scope=GIGACHAT_API_PERS'
        request_id = UUID(self.headers['RqUID'])
        assert request_id.version == 4 and request_id not in self.server.request_ids
        self.server.request_ids.add(request_id)
        auth = self.headers.get_all('Authorization')
        assert auth in (['Basic ' + GIGA_KEY], ['Basic ' + BAD_TOKEN_KEY])
        token = ACCESS_TOKEN if auth == ['Basic ' + GIGA_KEY] else ACCESS_TOKEN + '\r\nX: PRIVATE'
        self.server.checked.append('oauth')
        self.respond(200, json.dumps({'access_token': token}).encode())

    def do_POST(self):
        data = self.rfile.read(int(self.headers['Content-Length']))
        if self.path == '/oauth':
            return self.oauth(data)
        body = json.loads(data)
        system, user = body['messages']
        test = user['content']
        self.server.seen.append(test)
        provider = 'gigachat' if test in ('gigachat-key', 'gigachat-token') else test
        auth = {'gigachat': 'Bearer ' + ACCESS_TOKEN, 'baidu': 'Bearer ' + BAIDU_KEY,
                'yandex': 'Api-Key synthetic-api-key'}.get(provider, 'Bearer synthetic-api-key')
        assert self.headers.get_all('Authorization') == [auth]
        assert self.headers.get_all('OpenAI-Project', []) == (['folder-id'] if provider == 'yandex' else [])
        assert self.headers.get_content_type() == 'application/json'
        assert system == {'role': 'system', 'content': 'Тест'}
        assert user == {'role': 'user', 'content': test}
        serialized = json.dumps(body)
        for secret in ('synthetic-api-key', GIGA_KEY, BAD_TOKEN_KEY, ACCESS_TOKEN, BAIDU_KEY):
            assert secret not in serialized
        assert body['stream'] is False
        if test == 'Зона':
            assert self.path == '/router' and body['model'] == 'org/model:free'
            assert body['max_tokens'] == 768 and body['provider']['allow_fallbacks'] is False
            assert body['provider']['require_parameters'] is True and 'store' not in body
        elif self.path == '/direct':
            assert body['model'] == 'chat-test'
            assert body['store'] is False and body['max_completion_tokens'] == 128
        else:
            assert self.path == f"/{provider}/{body['model']}"
            completion_limit = provider in ('xai', 'groq', 'cerebras', 'kimi', 'minimax', 'mimo')
            expected = {'max_completion_tokens' if completion_limit else 'max_tokens': 128}
            if provider in ('deepseek', 'zai', 'minimax', 'mimo', 'tencent', 'doubao'):
                expected['thinking'] = {'type': 'disabled'}
            if provider in ('qwen', 'qwen-cn', 'siliconflow'):
                expected['enable_thinking'] = False
            if provider in ('gemini', 'kimi'):
                expected['reasoning_effort'] = 'minimal' if provider == 'gemini' else 'low'
            options = {k: v for k, v in body.items() if k not in ('model', 'messages', 'stream')}
            assert options == expected, (provider, options)
        self.server.checked.append(test)
        if test == 'wait':
            self.server.release.wait(15)
            return
        message = {'role': 'assistant', 'content': '{}' if test == 'Зона' else '[25]', 'refusal': None}
        choice = {'finish_reason': 'length' if test == 'cut' else 'stop', 'message': message}
        if test == 'tool':
            message['tool_calls'] = [{'id': 'test'}]
        if test == 'refusal':
            message['refusal'] = 'PRIVATE'
        if test == 'role':
            message['role'] = 'user'
        if test == 'array':
            message['content'] = ['[25]']
        if test == 'empty':
            message['content'] = '  '
        if test == 'large-content':
            message['content'] = 'a' * 40000
        if test == 'key':
            message['content'] = 'synthetic-api-key'
        if test == 'gigachat-key':
            message['content'] = GIGA_KEY
        if test == 'gigachat-token':
            message['content'] = ACCESS_TOKEN
        payload = json.dumps({'choices': [choice, choice] if test == 'extra' else [choice]}).encode()
        code = 200
        if test.isdigit():
            code, payload = int(test), b'PRIVATE synthetic-api-key'
        elif test == 'redirect':
            code = 302
        elif test == 'broken':
            payload = b'{"value":"PRIVATE synthetic-api-key'
        elif test == 'huge':
            payload = b' ' * 160000 + payload
        elif test == 'duplicate':
            payload = b'{"choices":[],' + payload[1:]
        self.respond(code, payload)

    def respond(self, code, payload):
        self.send_response(code)
        if code == 302:
            self.send_header('Location', '/unexpected')
        self.send_header('Content-Type', 'application/json')
        self.send_header('Content-Length', str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)


with tempfile.TemporaryDirectory() as folder:
    key, cert = Path(folder) / 'key.pem', Path(folder) / 'cert.pem'
    subprocess.run(['openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-days', '1',
                    '-subj', '/CN=localhost', '-addext', 'subjectAltName=IP:127.0.0.1',
                    '-keyout', str(key), '-out', str(cert)], check=True, stderr=subprocess.PIPE, timeout=5)
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    context.load_cert_chain(cert, key)
    with ThreadingHTTPServer(('127.0.0.1', 0), Handler) as server:
        server.checked, server.seen = [], []
        server.request_ids = set()
        server.release = threading.Event()
        server.socket = context.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            env = dict(os.environ, HTTPS_PROXY='http://127.0.0.1:1', https_proxy='http://127.0.0.1:1',
                       NO_PROXY='', no_proxy='')
            subprocess.run([sys.argv[1], str(server.server_port), str(cert)], env=env, check=True, timeout=20)
            assert server.checked == server.seen == [
                'Свет', 'Зона', 'anthropic', 'gemini', 'xai', 'mistral', 'groq', 'together', 'cohere',
                'cerebras', 'fireworks', 'deepseek', 'qwen', 'qwen-cn', 'kimi', 'zai', 'minimax',
                'siliconflow', 'mimo', 'tencent', 'doubao', 'baidu', 'yandex', 'oauth', 'gigachat',
                'cloudru', 'timeweb', 'polza', 'oauth', 'gigachat-key', 'oauth', 'gigachat-token', 'oauth',
                '401', '429', '500', 'redirect', 'broken', 'duplicate', 'huge', 'extra',
                'key', 'cut', 'tool', 'refusal', 'role', 'array', 'empty', 'large-content', 'wait']
        finally:
            server.release.set()
            server.shutdown()
            thread.join()

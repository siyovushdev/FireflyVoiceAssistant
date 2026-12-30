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


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.seen.append("redirect followed")
        self.send_error(404)

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers['Content-Length'])))
        system, user = body['messages']
        test = user['content']
        self.server.seen.append(test)
        assert self.headers['Authorization'] == 'Bearer synthetic-api-key'
        assert self.headers.get_content_type() == 'application/json'
        assert system == {'role': 'system', 'content': 'Тест'}
        assert user == {'role': 'user', 'content': test}
        assert 'synthetic-api-key' not in json.dumps(body)
        assert body['stream'] is False
        if test == 'Зона':
            assert self.path == '/router' and body['model'] == 'org/model:free'
            assert body['max_tokens'] == 768 and body['provider']['allow_fallbacks'] is False
        else:
            assert self.path == '/direct' and body['model'] == 'chat-test'
            assert body['store'] is False and body['max_completion_tokens'] == 128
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
        server.release = threading.Event()
        server.socket = context.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever)
        thread.start()
        try:
            env = dict(os.environ, HTTPS_PROXY='http://127.0.0.1:1', https_proxy='http://127.0.0.1:1',
                       NO_PROXY='', no_proxy='')
            subprocess.run([sys.argv[1], str(server.server_port), str(cert)], env=env, check=True, timeout=20)
            assert server.checked == server.seen == [
                'Свет', 'Зона', '401', '429', '500', 'redirect', 'broken', 'duplicate', 'huge', 'extra',
                'key', 'cut', 'tool', 'refusal', 'role', 'array', 'empty', 'large-content', 'wait']
        finally:
            server.release.set()
            server.shutdown()
            thread.join()

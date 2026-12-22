"""Asks GPT-6.3 Astra about audio files, through the Codex CLI's app server.

  uv run tools/codex_listen.py <prompt> <wav...>

Uses the Codex CLI's own login, so it needs no API key, and counts against that
account's usage limits. The files are uploaded to OpenAI.

Every question is a new ephemeral thread: nothing carries over from one to the
next. The shell and the other tools are turned off, since with them the model
could measure a file instead of listening to it, and a reply that used a tool
anyway raises ToolUsed.
"""
import argparse
import json
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

MODEL = 'gpt-6.3-astra'
DISABLED_FEATURES = ['shell_tool', 'unified_exec', 'apps', 'plugins', 'hooks',
                     'multi_agent', 'image_generation', 'view_image']
INSTRUCTIONS = ('You are a careful listener judging audio recordings. Answer only from '
                'what you hear in the attached audio. Do not use any tools.')
# Anything else a turn produces is a tool at work.
PASSIVE_ITEMS = {'userMessage', 'agentMessage', 'reasoning'}


class CodexError(RuntimeError):
    pass


class ToolUsed(CodexError):
    pass


class Listener:
    def __init__(self, model=MODEL, effort='high'):
        self.model = model
        self.effort = effort
        self.next_id = 0
        self.messages = queue.Queue()
        self.directory = tempfile.TemporaryDirectory(prefix='listen')
        command = [shutil.which('codex'), 'app-server']
        for feature in DISABLED_FEATURES:
            command += ['--disable', feature]
        command += ['-c', 'mcp_servers={}', '-c', 'web_search="disabled"']
        self.process = subprocess.Popen(
            command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL, cwd=self.directory.name, text=True, encoding='utf-8')
        threading.Thread(target=self._read, daemon=True).start()
        self.request('initialize', {
            'clientInfo': {'name': 'listening_test', 'title': None, 'version': '1'}})
        self._send({'method': 'initialized'})

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.process.stdin.close()
        try:
            self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
        self.directory.cleanup()

    def _read(self):
        for line in self.process.stdout:
            if line.strip():
                self.messages.put(json.loads(line))
        self.messages.put(None)

    def _send(self, message):
        self.process.stdin.write(json.dumps(message) + '\n')
        self.process.stdin.flush()

    def _receive(self, deadline):
        try:
            message = self.messages.get(timeout=max(0.0, deadline - time.monotonic()))
        except queue.Empty:
            raise CodexError('timed out') from None
        if message is None:
            raise CodexError('the app server exited')
        if 'id' in message and 'method' in message:
            raise ToolUsed(f'the server asked for {message["method"]}')
        return message

    def request(self, method, params=None, timeout=60):
        self.next_id += 1
        self._send({'id': self.next_id, 'method': method, 'params': params})
        deadline = time.monotonic() + timeout
        while True:
            message = self._receive(deadline)
            if message.get('id') == self.next_id:
                if 'error' in message:
                    raise CodexError(message['error'])
                return message['result']

    def limits(self):
        """The account's usage limits, as the server reports them."""
        return self.request('account/rateLimits/read')

    def ask(self, parts, schema=None, timeout=300):
        """parts: strings and Paths, in order. Returns (reply, token usage)."""
        thread = self.request('thread/start', {
            'model': self.model, 'ephemeral': True, 'cwd': self.directory.name,
            'approvalPolicy': 'never', 'sandbox': 'read-only',
            'baseInstructions': INSTRUCTIONS})['thread']['id']
        content = [{'type': 'localAudio', 'path': str(p.resolve())} if isinstance(p, Path)
                   else {'type': 'text', 'text': p} for p in parts]
        params = {'threadId': thread, 'input': content, 'effort': self.effort}
        if schema:
            params['outputSchema'] = schema
        self.request('turn/start', params)
        reply, usage = None, None
        deadline = time.monotonic() + timeout
        while True:
            message = self._receive(deadline)
            method, body = message.get('method'), message.get('params') or {}
            if body.get('threadId') != thread:
                continue
            if method == 'item/completed':
                item = body['item']
                if item['type'] not in PASSIVE_ITEMS:
                    raise ToolUsed(item['type'])
                if item['type'] == 'agentMessage':
                    reply = item['text']
            elif method == 'thread/tokenUsage/updated':
                usage = body['tokenUsage']['total']
            elif method == 'turn/completed':
                turn = body['turn']
                if turn['status'] != 'completed' or reply is None:
                    raise CodexError(turn.get('error') or turn['status'])
                return (json.loads(reply) if schema else reply), usage


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('prompt')
    parser.add_argument('files', type=Path, nargs='+')
    parser.add_argument('--effort', default='high')
    args = parser.parse_args()
    with Listener(effort=args.effort) as listener:
        reply, usage = listener.ask([args.prompt, *args.files])
    print(reply)
    print(usage, file=sys.stderr)


if __name__ == '__main__':
    main()

#!/usr/bin/env python3
"""Phase-2 gate: feeds the same protocol commands to the C# and C++ servers and compares what they answer.

usage: serve_replay.py GAME OUT_DIR CSHARP_DLL CPP_BINARY SCRIPT.jsonl [HOUSE]

The servers run "paused ticks" on wall-clock time while idle, so two runs only agree when both are built with
those ticks switched off; serve_gate.sh does that. Audio messages are not compared (sound scripts run on the
clock and pick variants at random).

SCRIPT holds one request object per line (without "id"); "quit" is sent at the end. A request value of the
form "$person" is replaced by the first household member's object id from the latest state."""
import json, os, queue, shutil, subprocess, sys, threading


class Server:
    def __init__(self, command, game, root, house):
        shutil.rmtree(root, ignore_errors=True)
        self.root, self.session = root, os.path.join(root, "session")
        os.makedirs(self.session)
        self.log = open(os.path.join(root, "stderr.log"), "w")
        sandbox = ["bwrap", "--dev-bind", "/", "/", "--ro-bind", game, game, "--die-with-parent"]
        self.process = subprocess.Popen(sandbox + command + [game, root, "--serve", self.session, str(house)],
                                        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=self.log, text=True)
        self.lines = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self):
        for line in self.process.stdout:
            self.lines.put(line)
        self.lines.put(None)

    def send(self, request, timeout=120):
        """Returns every message up to and including the response, with scene files inlined."""
        self.process.stdin.write(json.dumps(request) + "\n")
        self.process.stdin.flush()
        messages = []
        while True:
            try:
                line = self.lines.get(timeout=timeout)
            except queue.Empty:
                messages.append({"type": "replay", "error": "timed out"})
                return messages
            if line is None:
                messages.append({"type": "replay", "error": "server exited %s" % self.process.wait()})
                return messages
            message = json.loads(line.lstrip("﻿"))
            scene = message.get("scene")
            if isinstance(scene, str) and os.path.isfile(scene):
                with open(scene, encoding="utf-8-sig") as file:
                    message["sceneContent"] = json.load(file)
            messages.append(normalize(message, self.root))
            if message.get("type") == "response" and message.get("id") == request["id"]:
                return messages

    def stop(self):
        if self.process.poll() is None:
            self.process.kill()


def normalize(value, root):
    if isinstance(value, str):
        return value.replace(root, "<root>")
    if isinstance(value, list):
        return [normalize(item, root) for item in value]
    if isinstance(value, dict):
        return {key: normalize(item, root) for key, item in value.items()}
    return value


def differences(a, b, path, found):
    """Appends (path, text) for every value of the two answers that differs."""
    if isinstance(a, dict) and isinstance(b, dict):
        for key in list(a) + [k for k in b if k not in a]:
            if key not in a or key not in b:
                found.append(("%s.%s" % (path, key), "only in %s" % ("C#" if key in a else "C++")))
            else:
                differences(a[key], b[key], path + "." + key, found)
    elif isinstance(a, list) and isinstance(b, list):
        if len(a) != len(b):
            found.append((path, "length %d != %d" % (len(a), len(b))))
        for index, (left, right) in enumerate(zip(a, b)):
            differences(left, right, "%s[%d]" % (path, index), found)
    elif isinstance(a, (int, float)) and isinstance(b, (int, float)) and not isinstance(a, bool):
        if abs(a - b) > 1e-5 * max(1, abs(a), abs(b)):
            found.append((path, "%r != %r" % (a, b)))
    elif a != b:
        found.append((path, "%.120r != %.120r" % (a, b)))


def compare(reference, other):
    found = []
    differences(*[[m for m in answer if m.get("type") != "audio"] for answer in (reference, other)], "$", found)
    return found


def household_person(messages):
    for message in messages:
        state = message.get("state") or (message.get("result") if message.get("operation") == "state" else None)
        if isinstance(state, dict):
            for key in ("sims",):
                members = state.get(key)
                if isinstance(members, list) and members:
                    for name in ("objectID", "id"):
                        if name in members[0]:
                            return members[0][name]
    return None


def main():
    game, out, csharp, cpp, script = sys.argv[1:6]
    house = sys.argv[6] if len(sys.argv) > 6 else "5"
    out = os.path.abspath(out)
    with open(script) as file:
        requests = [json.loads(line) for line in file if line.strip() and not line.startswith("#")]
    servers = [Server(["dotnet", os.path.abspath(csharp)], game, os.path.join(out, "cs"), house),
               Server([os.path.abspath(cpp)], game, os.path.join(out, "cpp"), house)]
    values, failed = {"$person": None, "$bought": None}, 0
    try:
        for number, request in enumerate(requests):
            request = {"id": str(number), **{k: values.get(v, v) if isinstance(v, str) else v for k, v in request.items()}}
            answers = [server.send(request) for server in servers]
            values["$person"] = household_person(answers[0]) or values["$person"]
            result = answers[0][-1].get("result")
            if request["op"] == "buyObject" and isinstance(result, dict):
                values["$bought"] = result.get("objectID", values["$bought"])
            for name, answer in zip(("cs", "cpp"), answers):
                with open(os.path.join(out, "%03d-%s.%s.json" % (number, request["op"], name)), "w") as file:
                    json.dump(answer, file, indent=1)
            found = compare(*answers)
            status = answers[0][-1].get("ok"), answers[1][-1].get("ok")
            print("%3d %-60s ok=%s/%s %s" % (number, json.dumps(request)[:60], *status, "DIFF" if found else "same"))
            for path, text in found[:12]:
                print("      %s %s" % (path, text))
            failed += bool(found)
            if any(answer[-1].get("type") == "replay" for answer in answers):
                break
    finally:
        for server in servers:
            server.stop()
    print("%d of %d requests differ" % (failed, len(requests)))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

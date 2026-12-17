#!/usr/bin/env python3
"""Chatbot for the CrowdCrush layout agent: a local Ollama model using the game's MCP tools.

Terminal chat:   python layout_chatbot.py
For Unreal:      python layout_chatbot.py --serve      (then set the plugin's Base URL to http://127.0.0.1:8000)

In the game first: start Play, open the console, run  LayoutAgent.Start 8765
Needs Python 3.9+ and Ollama. No pip packages.
"""
import argparse
import json
import sys
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import urlsplit

# Tools that can lose work: asked about in the terminal, hidden in --serve mode unless --allow-destructive
DESTRUCTIVE = {"delete_objects", "load_layout", "open_project", "save_layout"}
MAX_TOOL_ROUNDS = 25
MAX_RESULT_CHARS = 20000

SYSTEM_PROMPT = (
    "You operate a running layout editor through tools. Look before you change anything (get_layout, "
    "list_object_types). Use only ids and names that a tool returned. If a tool returns an error, fix the "
    "arguments and try again. Report only what the tool results show."
)


def log(msg):
    """Print timestamped progress/debug output immediately."""
    ts = datetime.now().strftime("%H:%M:%S")
    print(f"[{ts}] {msg}", file=sys.stderr, flush=True)


def post_json(url, payload, timeout):
    request = urllib.request.Request(
        url,
        data=json.dumps(payload).encode(),
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            body = response.read()
    except urllib.error.HTTPError as error:
        body = error.read()
        if not body:
            raise RuntimeError(f"{url} answered HTTP {error.code}") from None
    except (urllib.error.URLError, OSError) as error:
        raise RuntimeError(f"Can't reach {url}: {getattr(error, 'reason', error)}") from None
    return json.loads(body) if body else {}


class Mcp:
    """Just enough MCP for the layout agent: plain JSON over HTTP, no sessions, no event stream."""

    def __init__(self, url):
        self.url = url
        self.next_id = 0
        self.instructions = None

    def request(self, method, params=None, timeout=900):
        self.next_id += 1
        message = {"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params or {}}
        reply = post_json(self.url, message, timeout)  # 900 s: run_simulation answers when the run ends
        if "error" in reply:
            raise RuntimeError(reply["error"].get("message", "MCP error"))
        return reply.get("result", {})

    def connect(self):
        if self.instructions is None:
            log(f"Connecting to MCP at {self.url}...")
            result = self.request("initialize", {
                "protocolVersion": "2025-06-18",
                "capabilities": {},
                "clientInfo": {"name": "layout-chatbot", "version": "1.0"},
            }, timeout=15)
            post_json(self.url, {"jsonrpc": "2.0", "method": "notifications/initialized"}, 15)
            self.instructions = result.get("instructions", "")
            log("MCP initialized.")

    def tools(self):
        self.connect()
        tools = self.request("tools/list", timeout=15).get("tools", [])
        log(f"Loaded {len(tools)} MCP tools.")
        return tools


def fix_schema(node):
    """Ollama keeps anyOf but not oneOf (explain_route and query_navmesh use oneOf)."""
    if isinstance(node, dict):
        return {("anyOf" if key == "oneOf" else key): fix_schema(value) for key, value in node.items()}
    if isinstance(node, list):
        return [fix_schema(value) for value in node]
    return node


class Chatbot:
    def __init__(self, args):
        self.args = args
        self.mcp = Mcp(args.mcp_url)
        self.capabilities = {}

    def can(self, model, capability):
        if model not in self.capabilities:
            log(f"Checking capabilities for model '{model}'...")
            info = post_json(f"{self.args.ollama_url}/api/show", {"model": model}, 30)
            if "error" in info:
                raise RuntimeError(f"Ollama: {info['error']}")
            self.capabilities[model] = info.get("capabilities", [])
            log(f"Model '{model}' capabilities: {self.capabilities[model]}")
        return capability in self.capabilities[model]

    def reply(self, history, model, confirm=None):
        """Runs the model and its tool calls until it answers in words. Appends to history."""
        if not self.can(model, "tools"):
            raise RuntimeError(f"The model '{model}' can't call tools. Try: ollama pull qwen3")
        hidden = set() if confirm or self.args.allow_destructive else DESTRUCTIVE
        tools = [
            {"type": "function", "function": {
                "name": tool["name"],
                "description": tool.get("description", ""),
                "parameters": fix_schema(tool["inputSchema"]),
            }}
            for tool in self.mcp.tools() if tool["name"] not in hidden
        ]
        names = {tool["function"]["name"] for tool in tools}
        system = {"role": "system", "content": f"{SYSTEM_PROMPT}\n\n{self.mcp.instructions}"}

        for round_num in range(1, MAX_TOOL_ROUNDS + 1):
            log(f"Round {round_num}/{MAX_TOOL_ROUNDS}: sending {len(history)} message(s) to Ollama ({model})...")
            t0 = time.monotonic()
            answer = post_json(f"{self.args.ollama_url}/api/chat", {
                "model": model,
                "messages": [system] + history,
                "tools": tools,
                "stream": False,
                # The tool descriptions alone overflow a small context window
                "options": {"num_ctx": self.args.num_ctx},
            }, 900)
            elapsed = time.monotonic() - t0
            if "error" in answer:
                raise RuntimeError(f"Ollama: {answer['error']}")
            message = answer["message"]
            history.append(message)
            calls = message.get("tool_calls")
            if not calls:
                content = message.get("content", "")
                log(f"Round {round_num}: final answer received in {elapsed:.1f}s ({len(content)} chars).")
                return content

            log(f"Round {round_num}: Ollama requested {len(calls)} tool call(s) ({elapsed:.1f}s).")
            images = []
            for idx, call in enumerate(calls, 1):
                name = call["function"]["name"]
                arguments = call["function"].get("arguments") or {}
                log(f"  -> Tool {idx}/{len(calls)}: {name} {json.dumps(arguments)[:200]}")
                t_tool = time.monotonic()
                text = self.call_tool(name, arguments, names, confirm, images)
                log(f"  <- Tool {idx}/{len(calls)}: {name} finished in {time.monotonic() - t_tool:.1f}s ({len(text)} chars)")
                history.append({"role": "tool", "tool_name": name, "content": text})
            # capture_view's picture: only a vision model can look at it
            if images and self.can(model, "vision"):
                log(f"Attaching {len(images)} image(s) from tool calls.")
                history.append({"role": "user", "content": "The picture from the tool call.", "images": images})

        return f"I stopped after {MAX_TOOL_ROUNDS} rounds of tool calls. Ask me to continue if needed."

    def call_tool(self, name, arguments, names, confirm, images):
        if name not in names:
            return f"Error: there is no tool '{name}'."
        if name in DESTRUCTIVE and confirm and not self.args.allow_destructive and not confirm(name, arguments):
            return "Error: the user refused this call. Don't retry it."
        try:
            result = self.mcp.request("tools/call", {"name": name, "arguments": arguments})
        except RuntimeError as error:
            return f"Error: {error}"
        parts = []
        for item in result.get("content", []):
            if item.get("type") == "text":
                parts.append(item["text"])
            elif item.get("type") == "image":
                images.append(item["data"])
        text = "\n".join(parts) or "Done."
        if len(text) > MAX_RESULT_CHARS:
            text = text[:MAX_RESULT_CHARS] + "\n[cut off: ask for less, e.g. with a filter or a limit]"
        return f"Error: {text}" if result.get("isError") else text


def chat_in_terminal(bot):
    def confirm(name, arguments):
        return input(f"Allow {name} {json.dumps(arguments)}? [y/N] ").strip().lower() == "y"

    try:
        print(f"Connected: {len(bot.mcp.tools())} tools. Type 'exit' to quit, 'reset' to start over.")
    except RuntimeError as error:
        sys.exit(f"{error}\nIs the game in Play, and did you run LayoutAgent.Start?")
    history = []
    while True:
        try:
            text = input("\nYou: ").strip()
            if text == "exit":
                return
            if text == "reset":
                history.clear()
                continue
            if not text:
                continue
            start = len(history)
            history.append({"role": "user", "content": text})
            try:
                print(f"\nBot: {bot.reply(history, bot.args.model, confirm)}")
            except RuntimeError as error:
                del history[start:]
                print(f"\n{error}")
        except (EOFError, KeyboardInterrupt):
            print()
            return


def serve(bot):
    """Looks like Ollama to the Unreal plugin, and runs the MCP tools in between."""

    class Handler(BaseHTTPRequestHandler):
        def refused(self):
            # A web page must not be able to drive the editor through this server
            origin = self.headers.get("Origin")
            if origin and urlsplit(origin).hostname not in ("localhost", "127.0.0.1", "::1"):
                log(f"Refused request from Origin: {origin}")
                self.send(403, {"error": "refused"})
                return True
            return False

        def send(self, status, *objects, content_type="application/json"):
            body = "".join(json.dumps(item) + "\n" for item in objects).encode()
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            log(f"GET {self.path} from {self.client_address[0]}")
            if self.refused():
                return
            if self.path != "/api/tags":  # The plugin's model list
                return self.send(404, {"error": "not found"})
            try:
                with urllib.request.urlopen(f"{bot.args.ollama_url}/api/tags", timeout=30) as response:
                    data = json.load(response)
                    log(f"Returning {len(data.get('models', []))} model(s) from Ollama.")
                    self.send(200, data)
            except OSError as error:
                log(f"ERROR fetching /api/tags: {error}")
                self.send(502, {"error": str(error)})

        def do_POST(self):
            log(f"POST {self.path} from {self.client_address[0]}")
            if self.refused():
                return
            if self.path != "/api/chat":
                return self.send(404, {"error": "not found"})
            try:
                length = int(self.headers.get("Content-Length", 0))
                raw_body = self.rfile.read(length)
                log(f"Received {length} bytes: {raw_body.decode(errors='replace')[:500]}")
                request = json.loads(raw_body)
                model = request.get("model") or bot.args.model
                messages = list(request.get("messages", []))
                stream = request.get("stream", True)
                log(f"Parsed request: model='{model}', messages={len(messages)}, stream={stream}")
                t0 = time.monotonic()
                content = bot.reply(messages, model)
                log(f"Request finished in {time.monotonic() - t0:.1f}s.")
            except (RuntimeError, ValueError) as error:
                log(f"ERROR (500): {error}")
                return self.send(500, {"error": str(error)})
            base = {"model": model, "created_at": datetime.now(timezone.utc).isoformat()}
            message = {"role": "assistant", "content": content}
            done = {**base, "done": True, "done_reason": "stop"}
            if stream:
                # The whole answer as one chunk, then the end marker
                self.send(200, {**base, "message": message, "done": False},
                          {**done, "message": {"role": "assistant", "content": ""}},
                          content_type="application/x-ndjson")
            else:
                self.send(200, {**done, "message": message})

    log(f"Listening on http://127.0.0.1:{bot.args.port} (set this as the plugin's Base URL). Ctrl+C stops.")
    try:
        HTTPServer(("127.0.0.1", bot.args.port), Handler).serve_forever()
    except KeyboardInterrupt:
        print()


def main():
    parser = argparse.ArgumentParser(description="Chat with the layout agent through Ollama.")
    parser.add_argument("--model", default="qwen3", help="Ollama model that supports tools")
    parser.add_argument("--mcp-url", default="http://127.0.0.1:8765/mcp")
    parser.add_argument("--ollama-url", default="http://127.0.0.1:11434")
    parser.add_argument("--num-ctx", type=int, default=32768, help="context window in tokens")
    parser.add_argument("--terminal", action="store_true", help="chat in the terminal instead of serving the Unreal plugin")
    parser.add_argument("--port", type=int, default=8000, help="port for the server")
    parser.add_argument("--allow-destructive", action="store_true",
                        help="save, load, open and delete without asking (needed to use them with the server)")
    args = parser.parse_args()
    bot = Chatbot(args)
    chat_in_terminal(bot) if args.terminal else serve(bot)


if __name__ == "__main__":
    main()
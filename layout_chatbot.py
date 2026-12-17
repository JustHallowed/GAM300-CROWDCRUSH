#!/usr/bin/env python3
"""Chatbot for the CrowdCrush layout agent: Ollama (local or cloud) or Gemini using the game's MCP tools.

Terminal chat:   python layout_chatbot.py --terminal
For Unreal:      python layout_chatbot.py              (then set the plugin's Base URL to http://127.0.0.1:8000)
Ollama cloud:    put OLLAMA_API_KEY=... in a .env file next to this script, then add --cloud
Gemini API:      put GEMINI_API_KEY=... in a .env file next to this script, then add --gemini

In the game first: start Play, open the console, run  LayoutAgent.Start 8765
Needs Python 3.9+ and either a local Ollama, an Ollama API key, or a Gemini API key. No pip packages.
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request
from datetime import datetime, timezone
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from urllib.parse import urlsplit

# Tools that can lose work: asked about in the terminal, hidden in --serve mode unless --allow-destructive
DESTRUCTIVE = {"delete_objects", "load_layout", "open_project", "save_layout"}
MAX_TOOL_ROUNDS = 25
MAX_RESULT_CHARS = 20000

LOCAL_URL = "http://127.0.0.1:11434"
LOCAL_MODEL = "qwen3"
CLOUD_URL = "https://ollama.com"
CLOUD_MODEL = "gemma4:31b"
GEMINI_URL = "https://generativelanguage.googleapis.com/v1beta"
GEMINI_MODEL = "gemini-4-hydrogen"
GEMINI_MODELS = [GEMINI_MODEL, "gemini-4-carbon", "gemini-4-neon", "gemini-3.5-flash-lite"]

SYSTEM_PROMPT = (
    "You operate a running layout editor through tools. Look before you change anything (get_layout, "
    "list_object_types). Use only ids and names that a tool returned. If a tool returns an error, fix the "
    "arguments and try again. Report only what the tool results show."
)


def log(msg):
    """Print timestamped progress/debug output immediately."""
    ts = datetime.now().strftime("%H:%M:%S")
    print(f"[{ts}] {msg}", file=sys.stderr, flush=True)


def load_env(path=Path(__file__).with_name(".env")):
    """Reads KEY=value lines into os.environ. Variables that are already set win."""
    try:
        text = path.read_text(encoding="utf-8-sig")  # -sig: Windows editors may add a BOM
    except FileNotFoundError:
        return
    for line in text.splitlines():
        key, found, value = line.strip().partition("=")
        if not found or key.startswith("#"):
            continue
        value = value.strip()
        if len(value) > 1 and value[0] == value[-1] and value[0] in "'\"":
            value = value[1:-1]
        os.environ.setdefault(key.strip(), value)


def is_cloud(url):
    parts = urlsplit(url)
    return parts.scheme == "https" and parts.hostname == "ollama.com"


def authorize(request, api_key, header="Authorization", prefix="Bearer "):
    """Adds the API key, if any. Unredirected, so a redirect can't carry it to another host."""
    if api_key:
        request.add_unredirected_header(header, f"{prefix}{api_key}")
    return request


def post_json(url, payload, timeout, api_key=None, auth_header="Authorization", auth_prefix="Bearer "):
    request = urllib.request.Request(
        url,
        data=json.dumps(payload).encode(),
        headers={"Content-Type": "application/json", "Accept": "application/json, text/event-stream"},
    )
    authorize(request, api_key, header=auth_header, prefix=auth_prefix)
    status = 200
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            body = response.read()
    except urllib.error.HTTPError as error:
        status = error.code
        body = error.read()
        if not body:
            raise RuntimeError(f"{url} answered HTTP {error.code}") from None
    except (urllib.error.URLError, OSError) as error:
        raise RuntimeError(f"Can't reach {url}: {getattr(error, 'reason', error)}") from None
    try:
        return json.loads(body) if body else {}
    except ValueError:  # e.g. an HTML error page from a gateway
        raise RuntimeError(f"{url} answered HTTP {status} with something that isn't JSON") from None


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


def gemini_schema(node):
    """Adapts JSON Schema to the subset accepted by Gemini function declarations."""
    if isinstance(node, dict):
        drop = {
            "$schema", "$id", "$defs", "additionalProperties", "default",
            "examples", "title", "exclusiveMinimum", "exclusiveMaximum",
            "multipleOf", "uniqueItems", "patternProperties", "unevaluatedProperties",
        }
        out = {}
        for key, value in node.items():
            if key in drop:
                continue
            target_key = "anyOf" if key == "oneOf" else key
            out[target_key] = gemini_schema(value)
        return out
    if isinstance(node, list):
        return [gemini_schema(value) for value in node]
    return node


def to_gemini_contents(history):
    """Converts Ollama-style chat history (role/content/images) into Gemini contents."""
    contents = []
    for msg in history:
        role = msg.get("role")
        if role == "system":
            continue
        gemini_role = "model" if role == "assistant" else "user"
        parts = []
        content = msg.get("content")
        if content:
            parts.append({"text": content})
        for img in msg.get("images") or []:
            parts.append({"inlineData": {"mimeType": "image/png", "data": img}})
        if parts:
            contents.append({"role": gemini_role, "parts": parts})
    return contents


class Chatbot:
    def __init__(self, args):
        self.args = args
        self.mcp = Mcp(args.mcp_url)
        self.capabilities = {}
        # Keys are only ever sent to their respective cloud endpoints
        if args.gemini:
            self.api_key = os.getenv("GEMINI_API_KEY")
        else:
            self.api_key = os.getenv("OLLAMA_API_KEY") if is_cloud(args.ollama_url) else None

    def ollama(self, path, payload, timeout):
        return post_json(f"{self.args.ollama_url}{path}", payload, timeout, self.api_key)

    def gemini(self, model, payload, timeout):
        url = f"{GEMINI_URL}/models/{model}:generateContent"
        return post_json(url, payload, timeout, self.api_key, auth_header="x-goog-api-key", auth_prefix="")

    def can(self, model, capability):
        if model not in self.capabilities:
            log(f"Checking capabilities for model '{model}'...")
            info = self.ollama("/api/show", {"model": model}, 30)
            if "error" in info:
                raise RuntimeError(f"Ollama: {info['error']}")
            self.capabilities[model] = info.get("capabilities", [])
            log(f"Model '{model}' capabilities: {self.capabilities[model]}")
        return capability in self.capabilities[model]

    def reply(self, history, model, confirm=None):
        """Runs the model and its tool calls until it answers in words. Appends to history."""
        if self.args.gemini:
            return self.reply_gemini(history, model, confirm)
        return self.reply_ollama(history, model, confirm)

    def reply_gemini(self, history, model, confirm=None):
        hidden = set() if confirm or self.args.allow_destructive else DESTRUCTIVE
        mcp_tools = [tool for tool in self.mcp.tools() if tool["name"] not in hidden]
        declarations = [
            {
                "name": tool["name"],
                "description": tool.get("description", ""),
                "parameters": gemini_schema(tool["inputSchema"]),
            }
            for tool in mcp_tools
        ]
        names = {tool["name"] for tool in declarations}
        contents = to_gemini_contents(history)
        system_text = f"{SYSTEM_PROMPT}\n\n{self.mcp.instructions}"

        for round_num in range(1, MAX_TOOL_ROUNDS + 1):
            log(f"Round {round_num}/{MAX_TOOL_ROUNDS}: sending {len(contents)} content item(s) to Gemini ({model})...")
            t0 = time.monotonic()
            payload = {
                "systemInstruction": {"parts": [{"text": system_text}]},
                "contents": contents,
                "tools": [{"functionDeclarations": declarations}],
            }
            answer = self.gemini(model, payload, 900)
            elapsed = time.monotonic() - t0
            if "error" in answer:
                err = answer["error"]
                raise RuntimeError(f"Gemini: {err.get('message', err) if isinstance(err, dict) else err}")

            candidates = answer.get("candidates") or []
            if not candidates:
                raise RuntimeError(f"Gemini returned no candidates: {answer.get('promptFeedback', answer)}")

            model_content = candidates[0].get("content") or {"role": "model", "parts": []}
            parts = model_content.get("parts") or []
            contents.append(model_content)

            calls = [p["functionCall"] for p in parts if "functionCall" in p]
            if not calls:
                text = "".join(p.get("text", "") for p in parts if not p.get("thought"))
                log(f"Round {round_num}: final answer received in {elapsed:.1f}s ({len(text)} chars).")
                history.append({"role": "assistant", "content": text})
                return text

            log(f"Round {round_num}: Gemini requested {len(calls)} tool call(s) ({elapsed:.1f}s).")
            images = []
            response_parts = []
            for idx, call in enumerate(calls, 1):
                name = call["name"]
                arguments = call.get("args") or {}
                log(f"  -> Tool {idx}/{len(calls)}: {name} {json.dumps(arguments)[:200]}")
                t_tool = time.monotonic()
                result_text = self.call_tool(name, arguments, names, confirm, images)
                log(f"  <- Tool {idx}/{len(calls)}: {name} finished in {time.monotonic() - t_tool:.1f}s ({len(result_text)} chars)")
                response_parts.append({
                    "functionResponse": {
                        "name": name,
                        "response": {"result": result_text},
                    }
                })
            contents.append({"role": "user", "parts": response_parts})

            if images:
                log(f"Attaching {len(images)} image(s) from tool calls.")
                img_parts = [{"text": "The picture from the tool call."}]
                img_parts.extend({"inlineData": {"mimeType": "image/png", "data": img}} for img in images)
                contents.append({"role": "user", "parts": img_parts})

        return f"I stopped after {MAX_TOOL_ROUNDS} rounds of tool calls. Ask me to continue if needed."

    def reply_ollama(self, history, model, confirm=None):
        if not self.can(model, "tools"):
            hint = "Pick another with --model" if is_cloud(self.args.ollama_url) else "Try: ollama pull qwen3"
            raise RuntimeError(f"The model '{model}' can't call tools. {hint}")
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
            answer = self.ollama("/api/chat", {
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
            if bot.args.gemini:
                models = [bot.args.model] + [m for m in GEMINI_MODELS if m != bot.args.model]
                data = {"models": [{"name": m, "model": m} for m in models]}
                log(f"Returning {len(data['models'])} Gemini model(s).")
                return self.send(200, data)
            try:
                tags = authorize(urllib.request.Request(f"{bot.args.ollama_url}/api/tags"), bot.api_key)
                with urllib.request.urlopen(tags, timeout=30) as response:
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
                requested_model = request.get("model") or ""
                if bot.args.gemini and not requested_model.startswith("gemini-"):
                    model = bot.args.model
                else:
                    model = requested_model or bot.args.model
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
    load_env()
    parser = argparse.ArgumentParser(description="Chat with the layout agent through Ollama or Gemini.")
    parser.add_argument(
        "--model",
        help=f"model that supports tools (default: {LOCAL_MODEL}, {CLOUD_MODEL} on Ollama cloud, or {GEMINI_MODEL} on Gemini)",
    )
    parser.add_argument("--mcp-url", default="http://127.0.0.1:8100/mcp")
    where = parser.add_mutually_exclusive_group()
    where.add_argument("--cloud", action="store_true", help="use the Ollama cloud API (needs OLLAMA_API_KEY in .env)")
    where.add_argument("--gemini", action="store_true", help="use the Gemini API (needs GEMINI_API_KEY in .env)")
    where.add_argument("--ollama-url", default=LOCAL_URL)
    parser.add_argument("--num-ctx", type=int, default=32768, help="context window in tokens (Ollama only)")
    parser.add_argument("--terminal", action="store_true", help="chat in the terminal instead of serving the Unreal plugin")
    parser.add_argument("--port", type=int, default=8000, help="port for the server")
    parser.add_argument("--allow-destructive", action="store_true",
                        help="save, load, open and delete without asking (needed to use them with the server)")
    args = parser.parse_args()

    if args.gemini:
        if not os.getenv("GEMINI_API_KEY"):
            parser.error("add GEMINI_API_KEY=your_key to the .env file next to this script")
        args.model = args.model or GEMINI_MODEL
        log(f"Using Gemini API, default model '{args.model}'.")
    else:
        args.ollama_url = CLOUD_URL if args.cloud else args.ollama_url.rstrip("/")
        cloud = is_cloud(args.ollama_url)
        if cloud and not os.getenv("OLLAMA_API_KEY"):
            parser.error("add OLLAMA_API_KEY=your_key to the .env file next to this script")
        args.model = args.model or (CLOUD_MODEL if cloud else LOCAL_MODEL)
        log(f"Using Ollama at {args.ollama_url}, default model '{args.model}'.")

    bot = Chatbot(args)
    chat_in_terminal(bot) if args.terminal else serve(bot)


if __name__ == "__main__":
    main()
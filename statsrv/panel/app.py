#!/usr/bin/env python3
"""statsrvpanel: small panel showing the matches statsrv stores and, on the
statsrv host, what it receives and serves.

- /             the page (index.html next to this file)
- /api/log      statsrv.log parsed into events (incoming POSTs, outgoing GETs)
- /api/matches  matches from statsrv's GET /stats, fetched with a server-side
                token, so the token never reaches the browser
- /api/settings the statsrv address and whether a token is set; POST to change
                them, from this machine only

The panel answers only on its own machine: on the statsrv host it is
reached through an SSH tunnel (open-remote.sh).

The address and token are set on the page and saved in PANEL_CONFIG, unless
STATSRV_URL or STATSRV_TOKEN is set: those win and lock the page's settings.

Configuration (environment):
  LISTEN        address:port to listen on        (default 127.0.0.1:47911)
  STATSRV_URL   statsrv's /stats endpoint         (default none: set on the page)
  STATSRV_TOKEN a GET token from statsrv's get-tokens file
  STATSRV_LOG   statsrv's log file                (default /var/log/statsrv/statsrv.log)
  PANEL_CONFIG  where the page's settings are saved
                (default ~/.config/statsrvpanel/config.json, %APPDATA% on Windows)
  PANEL_READER  the name of STATSRV_TOKEN in get-tokens, so the page can hide
                its own requests                  (default panel)
  ALLOWED_HOSTS comma-separated host names the page may be opened by, besides
                IP addresses and localhost        (default none)
"""

import base64
import hashlib
import ipaddress
import json
import os
import re
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
from datetime import date, timedelta
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

VERSION = "0.0.7"

HERE = os.path.dirname(os.path.abspath(__file__))
LISTEN = os.environ.get("LISTEN", "127.0.0.1:47911")
ENV_URL = os.environ.get("STATSRV_URL", "")
ENV_TOKEN = os.environ.get("STATSRV_TOKEN", "")
STATSRV_LOG = os.environ.get("STATSRV_LOG", "/var/log/statsrv/statsrv.log")
LOG_SET = "STATSRV_LOG" in os.environ
PANEL_READER = os.environ.get("PANEL_READER", "panel")
ALLOWED_HOSTS = {h.strip().lower().rstrip(".") for h in os.environ.get("ALLOWED_HOSTS", "").split(",") if h.strip()}
ALLOWED_HOSTS.add("localhost")

MAX_LOG_BYTES = 512 * 1024
MAX_PAGES = 50  # of up to statsrv's -max (100) matches each
MATCH_CACHE_SECONDS = 10

SCRIPT = re.compile(rb"<script>(.*?)</script>", re.S)
MAX_BODY = 4096


def default_config_path():
    base = os.environ.get("APPDATA") if os.name == "nt" else None
    base = base or os.environ.get("XDG_CONFIG_HOME") or os.path.join(os.path.expanduser("~"), ".config")
    return os.path.join(base, "statsrvpanel", "config.json")


PANEL_CONFIG = os.environ.get("PANEL_CONFIG") or default_config_path()

LINE = re.compile(r"^(\d{4}/\d\d/\d\d \d\d:\d\d:\d\d) (.*)$")
STORED = re.compile(r"^(\S+): stored match (\d+) from (\S+) \((\S+) on (.*), (\d+) players\)$")
SERVED = re.compile(r"^(\S+): GET since (\S+?)(?: by (\S+))?, returned (\d+) matches$")
FAILED = re.compile(r"^(\S+): (GET|POST|\S+) (\S+): (\d{3}) (.*)$")


def strip_port(addr):
    host, sep, port = addr.rpartition(":")
    return host if sep and port.isdigit() else addr


def parse_line(raw):
    m = LINE.match(raw)
    if not m:
        return None
    ts, msg = m.groups()
    ev = {"time": ts.replace("/", "-"), "raw": msg}
    if s := STORED.match(msg):
        ev.update(kind="in", ok=True, peer=strip_port(s[1]), match=int(s[2]),
                  who=s[3], match_time=s[4], map=s[5], players=int(s[6]),
                  text=f"stored match #{s[2]}: {s[5]}, {s[6]} players")
    elif s := SERVED.match(msg):
        ev.update(kind="out", ok=True, peer=strip_port(s[1]), who=s[3] or "",
                  since=s[2], count=int(s[4]),
                  text=f"sent {s[4]} matches (since {s[2]})")
    elif s := FAILED.match(msg):
        kind = "in" if s[2] == "POST" else "out" if s[2] == "GET" else "other"
        ev.update(kind=kind, ok=False, peer=strip_port(s[1]), who="",
                  code=int(s[4]), text=f"{s[4]} {s[5]}  ({s[2]} {s[3]})")
    else:
        ev.update(kind="system", ok=True, peer="", who="", text=msg)
    return ev


def read_log():
    try:
        with open(STATSRV_LOG, "rb") as f:
            f.seek(0, os.SEEK_END)
            size = f.tell()
            f.seek(max(0, size - MAX_LOG_BYTES))
            data = f.read().decode("utf-8", errors="replace")
    except FileNotFoundError as e:
        # Not on the statsrv host: the page shows only the matches.
        if not LOG_SET:
            return {"missing": True, "events": [], "panel_readers": [PANEL_READER], "version": VERSION}
        return {"error": f"cannot read the log: {e}", "events": []}
    except OSError as e:
        return {"error": f"cannot read the log: {e}", "events": []}
    lines = data.splitlines()
    if size > MAX_LOG_BYTES and lines:
        lines = lines[1:]  # first line is probably cut
    events = [ev for ev in map(parse_line, lines) if ev]
    events.reverse()  # newest first
    return {"events": events, "panel_readers": [PANEL_READER], "version": VERSION}


def host_allowed(host):
    """Refuse a Host header with a name we were not told about.

    A page from another site can point its own name at this address (DNS
    rebinding) and then read the panel as same-origin. It can't do that with
    a bare IP address, so those, localhost and ALLOWED_HOSTS are let through.
    """
    if not host:
        return False
    host = host.strip().lower()
    if host.startswith("["):  # [v6]:port
        host = host[1:].partition("]")[0]
    elif host.count(":") == 1:
        host = host.partition(":")[0]
    host = host.rstrip(".")
    try:
        ipaddress.ip_address(host)
        return True
    except ValueError:
        return host in ALLOWED_HOSTS


_config_lock = threading.Lock()


def load_config():
    """The address and token in use: the environment's, else PANEL_CONFIG's."""
    saved = {}
    try:
        with open(PANEL_CONFIG, encoding="utf-8") as f:
            saved = json.load(f)
    except (OSError, ValueError):
        pass
    if not isinstance(saved, dict):
        saved = {}
    return {
        "url": ENV_URL or str(saved.get("url") or ""),
        "token": ENV_TOKEN or str(saved.get("token") or ""),
    }


def save_config(cfg):
    folder = os.path.dirname(PANEL_CONFIG)
    os.makedirs(folder, exist_ok=True)
    fd, tmp = tempfile.mkstemp(dir=folder, prefix=".config-")
    try:
        if os.name != "nt":
            os.fchmod(fd, 0o600)  # the token is a secret
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            json.dump(cfg, f, indent=2)
        os.replace(tmp, PANEL_CONFIG)
    except BaseException:
        os.unlink(tmp)
        raise


def normalize_url(url):
    """http(s)://host[:port][/path], with /stats added when there is no path."""
    u = urllib.parse.urlsplit(url.strip())
    if u.scheme not in ("http", "https") or not u.hostname:
        raise ValueError("the address must start with http:// or https:// and name a host")
    path = u.path if u.path not in ("", "/") else "/stats"
    return urllib.parse.urlunsplit((u.scheme, u.netloc, path, "", ""))


def check_token(token):
    if len(token) > 256 or any(c.isspace() for c in token):
        raise ValueError("that does not look like a token")


config = load_config()


def settings_view(client_ip):
    locked = bool(ENV_TOKEN or ENV_URL)
    return {"url": config["url"], "has_token": bool(config["token"]), "locked": locked,
            "can_edit": not locked and is_loopback(client_ip), "version": VERSION}


def is_loopback(ip):
    try:
        return ipaddress.ip_address(ip).is_loopback
    except ValueError:
        return False


_match_lock = threading.Lock()
# Every match fetched so far, so a refresh asks statsrv only for newer ones:
# a remote statsrv takes seconds per page of 100 matches.
_store = {"key": None, "from": None, "matches": {}, "at": 0.0}


def cached_matches(since):
    """Matches since a date, one fetch at a time and statsrv asked at most once
    per MATCH_CACHE_SECONDS, so the page can't flood statsrv with requests."""
    with _match_lock:
        cfg, st, now = config, _store, time.monotonic()
        if not cfg["url"] or not cfg["token"]:
            return {"error": "Not connected yet: open Settings (⚙️) and enter statsrv's address and your token.",
                    "matches": [], "need_setup": True}
        key, error = (cfg["url"], cfg["token"]), None
        if st["key"] != key or st["from"] is None or since < st["from"]:
            found, error = fetch_matches(cfg, since)
            # Kept even after an error: the next refresh goes on from the newest.
            st.update({"key": key, "from": since, "matches": {m["id"]: m for m in found}, "at": now})
        elif now - st["at"] >= MATCH_CACHE_SECONDS:
            newest = max((m["time"] for m in st["matches"].values()), default=st["from"])
            found, error = fetch_matches(cfg, newest)
            st["matches"].update((m["id"], m) for m in found)
            st["at"] = now
        matches = sorted((m for m in st["matches"].values() if m["time"] >= since),
                         key=lambda m: (m["time"], m["id"]), reverse=True)
        return {"since": since, "matches": matches, **({"error": error} if error else {})}


def page_headers(html):
    """Security headers for the page: only its own inline script may run."""
    hashes = " ".join("'sha256-%s'" % base64.b64encode(hashlib.sha256(m).digest()).decode()
                      for m in SCRIPT.findall(html))
    csp = ("default-src 'none'; script-src %s; style-src 'unsafe-inline'; connect-src 'self'; "
           "img-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'" % hashes)
    return {"Content-Security-Policy": csp, "X-Frame-Options": "DENY"}


LOCAL_ONLY = (b"This panel only answers on the computer it runs on. To open the one on the "
              b"statsrv host from another computer, use open-remote.sh.\n")


def fetch_page(url, token, since):
    """One page of GET /stats, or raises RuntimeError with a message for the page."""
    q = urllib.parse.urlencode({"since": since, "token": token})
    try:
        with urllib.request.urlopen(f"{url}?{q}", timeout=5) as r:
            page = json.load(r)
    except urllib.error.HTTPError as e:
        body = e.read(300).decode(errors="replace").strip()
        if e.code in (401, 403):
            raise RuntimeError(f"statsrv refused the token ({e.code} {body})") from None
        raise RuntimeError(f"statsrv {e.code}: {body}") from None
    except (OSError, ValueError) as e:
        raise RuntimeError(f"cannot reach statsrv at {url}: {e}") from None
    if not isinstance(page, dict) or not isinstance(page.get("matches", []), (list, type(None))):
        raise RuntimeError(f"{url} did not answer like statsrv's /stats")
    return page


def fetch_matches(cfg, since):
    """(matches since a date or time, error message or None), page by page."""
    matches, seen, cursor = [], set(), since
    for _ in range(MAX_PAGES):
        try:
            page = fetch_page(cfg["url"], cfg["token"], cursor)
        except RuntimeError as e:
            return matches, str(e)
        new = [m for m in page.get("matches") or [] if m["id"] not in seen]
        for m in new:
            seen.add(m["id"])
        matches += new
        if not page.get("more") or not new:
            break
        cursor = new[-1]["time"]
    return matches, None


def change_settings(body):
    """Test the new address and token against statsrv, then save them."""
    global config
    if not str(body.get("url") or "").strip():
        raise ValueError("enter statsrv's address")
    url = normalize_url(str(body.get("url") or ""))
    token = str(body.get("token") or "").strip()
    with _config_lock:
        if not token:
            if url != config["url"] or not config["token"]:
                raise ValueError("enter the token for this address")
            token = config["token"]
        check_token(token)
        try:
            fetch_page(url, token, date.today().isoformat())
        except RuntimeError as e:
            raise ValueError(str(e)) from None
        new = {"url": url, "token": token}
        save_config(new)
        config = new
    with _match_lock:
        _store["key"] = None


class Handler(BaseHTTPRequestHandler):
    server_version = "statsrvpanel/" + VERSION

    def send(self, code, body, ctype, headers=None):
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Referrer-Policy", "no-referrer")
        for k, v in (headers or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, obj, code=200):
        self.send(code, json.dumps(obj, ensure_ascii=False).encode(), "application/json; charset=utf-8")

    def authorized(self):
        """Only requests from this machine: on the statsrv host, the SSH tunnel."""
        return is_loopback(self.client_address[0])

    def refuse(self, path):
        if path.startswith("/api/"):
            self.send_json({"error": LOCAL_ONLY.decode().strip()}, 403)
        else:
            self.send(403, LOCAL_ONLY, "text/plain; charset=utf-8")

    def do_POST(self):
        url = urllib.parse.urlsplit(self.path)
        host = self.headers.get("Host", "")
        origin = self.headers.get("Origin")
        if not host_allowed(host):
            return self.send(421, b"unknown host name: add it to ALLOWED_HOSTS\n", "text/plain")
        if url.path != "/api/settings":
            return self.send(404, b"not found\n", "text/plain")
        if not self.authorized():
            return self.refuse(url.path)
        # Only someone at this machine may point the panel elsewhere. A JSON
        # body and a same-origin check keep other web pages from posting here.
        if not settings_view(self.client_address[0])["can_edit"]:
            return self.send_json({"error": "settings can only be changed on the machine running the panel, "
                                            "and not when STATSRV_URL or STATSRV_TOKEN is set"}, 403)
        if origin is not None and origin not in (f"http://{host}", f"https://{host}"):
            return self.send_json({"error": "cross-origin request refused"}, 403)
        if not self.headers.get("Content-Type", "").startswith("application/json"):
            return self.send_json({"error": "expected JSON"}, 415)
        try:
            n = int(self.headers.get("Content-Length", "0"))
        except ValueError:
            n = -1
        if not 0 < n <= MAX_BODY:
            return self.send_json({"error": "bad request body"}, 400)
        try:
            body = json.loads(self.rfile.read(n))
            if not isinstance(body, dict):
                raise ValueError("expected a JSON object")
            change_settings(body)
        except ValueError as e:
            return self.send_json({"error": str(e)}, 400)
        except OSError as e:
            return self.send_json({"error": f"cannot save the settings: {e}"}, 500)
        self.send_json(settings_view(self.client_address[0]))

    def do_GET(self):
        url = urllib.parse.urlsplit(self.path)
        q = urllib.parse.parse_qs(url.query)
        if not host_allowed(self.headers.get("Host", "")):
            self.send(421, b"unknown host name: add it to ALLOWED_HOSTS\n", "text/plain")
        elif not self.authorized():
            self.refuse(url.path)
        elif url.path == "/":
            with open(os.path.join(HERE, "index.html"), "rb") as f:
                html = f.read()
            self.send(200, html, "text/html; charset=utf-8", page_headers(html))
        elif url.path == "/api/log":
            self.send_json(read_log())
        elif url.path == "/api/matches":
            since = q.get("since", [""])[0]
            if not re.fullmatch(r"\d{4}-\d\d-\d\d", since):
                since = (date.today() - timedelta(days=30)).isoformat()
            self.send_json(cached_matches(since))
        elif url.path == "/api/settings":
            self.send_json(settings_view(self.client_address[0]))
        else:
            self.send(404, b"not found\n", "text/plain")

    def log_message(self, fmt, *args):
        pass  # keep the journal quiet; statsrv logs the real traffic


def main():
    host, _, port = LISTEN.rpartition(":")
    srv = ThreadingHTTPServer((host or "0.0.0.0", int(port)), Handler)
    shown = "localhost" if host in ("127.0.0.1", "::1", "") else host
    print(f"statsrvpanel v{VERSION}: open http://{shown}:{port}/", flush=True)
    if host not in ("127.0.0.1", "::1", "localhost"):
        print("Only this computer can open the panel, whatever LISTEN says.", flush=True)
    srv.serve_forever()


if __name__ == "__main__":
    main()

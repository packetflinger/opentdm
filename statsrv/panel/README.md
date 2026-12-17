# statsrvpanel

Version 0.0.7

A small web panel for [statsrv](../README.md), OpenTDM's match stats server.
It shows, in your browser:

- **Matches:** the matches statsrv stores. Click one for its players, and a
  player for their weapon and item stats.
- **Incoming / Outgoing:** match stats POSTed by game servers, stored or
  rejected, and GET requests from readers. statsrv has no API for these:
  they come from its log file, so only a panel on the statsrv host itself
  can show them.

The panel is two files, `app.py` and `index.html`, and needs only Python 3,
no packages. Its version is `VERSION` in `app.py`, shown in the page footer.

There are two ways to use it:

| | Where the panel runs | What you see | What you need |
|-|-|-|-|
| [A. On your computer](#a-on-your-computer) | your computer | matches | a reader token from the statsrv owner |
| [B. On the statsrv host](#b-on-the-statsrv-host) | the statsrv host, only while you are connected | matches and traffic | an SSH login on the host with sudo |

statsrv itself is never installed on your computer: it runs only on its host.

## A. On your computer

Use this to read a statsrv someone else runs.

1. **Get a reader token.** Ask the statsrv owner for one. It is a line in
   their `get-tokens` file.
2. **Start the panel** in this folder, `statsrv/panel`:

   ```sh
   python3 -I app.py
   ```

   It prints `statsrvpanel v0.0.7: open http://localhost:47911/` and keeps
   running. Ctrl-C stops it.
3. **Open <http://localhost:47911/>.** The first time, the settings window
   opens by itself.
4. **Enter statsrv's address and your token**, then *Connect*. The
   address is the computer statsrv runs on and its port, for example
   `http://statsrv-host:47910`: statsrv listens on port 47910 unless its
   owner changed it. `/stats` is added when you leave out the path. The panel tries them against statsrv and, if they
   work, saves them in `~/.config/statsrvpanel/config.json`
   (`%APPDATA%\statsrvpanel` on Windows), readable only by you. The token
   stays there: the page in the browser never receives it.

Next time, steps 2 and 3 are enough. Change the address or token with the
⚙️ button.

The panel answers only on the computer it runs on, whatever `LISTEN` says.

## B. On the statsrv host

Use this if you run statsrv. The panel is installed on the statsrv host once,
but doesn't run there: `open-remote.sh`, on your computer, starts it over SSH
when you connect and stops it when you leave. Even while it runs it listens
only on `127.0.0.1`, so nobody can reach it over the network: your browser
gets to it through the SSH connection.

### What the host needs

- statsrv running as the systemd service `statsrv`, with its log at
  `/var/log/private/statsrv/statsrv.log` and its reader tokens in
  `/etc/statsrv/get-tokens`.
- Python 3 (`python3 --version`).
- Your SSH login there, able to run `sudo`.

### Installing it, once

Copy the three files to the host. On your computer, in this folder:

```sh
scp app.py index.html statsrv-web.service you@statsrv-host:
```

Then log in to the host (`ssh you@statsrv-host`) and run each step there.

1. **Give the panel a reader token.** The panel reads matches from statsrv's
   API like any reader, so it needs its own token. This makes one, adds it
   to statsrv's `get-tokens` under the name `panel`, and tells statsrv to
   read the file again. statsrv keeps running.

   ```sh
   token=$(openssl rand -hex 16)
   echo "panel $token" | sudo tee -a /etc/statsrv/get-tokens >/dev/null
   sudo systemctl reload statsrv
   ```

   The name `panel` lets the page hide its own requests from the Outgoing
   list. If you pick another name, also add `PANEL_READER=<name>` to the file
   in step 3.

2. **Put the panel in place.** The program goes to `/opt/statsrv-web`, the
   service to `/etc/systemd/system`.

   ```sh
   sudo install -d /opt/statsrv-web
   sudo install -m 644 app.py index.html /opt/statsrv-web/
   sudo install -m 644 statsrv-web.service /etc/systemd/system/
   ```

3. **Tell it the token and the log.** This writes `/etc/statsrv-web.env`,
   readable only by root. Run it in the same shell as step 1, which set
   `$token`.

   ```sh
   printf "STATSRV_TOKEN=%s\nSTATSRV_LOG=/run/statsrv-log/statsrv.log\n" "$token" \
       | sudo install -m 600 /dev/stdin /etc/statsrv-web.env
   ```

   `/run/statsrv-log` is not a mistake: the service shows statsrv's log
   folder to the panel at that path, read-only (see
   [How the service is set up](#how-the-service-is-set-up)).

4. **Let systemd know the new service.** Don't enable or start it:
   `open-remote.sh` does that each time.

   ```sh
   sudo systemctl daemon-reload
   ```

5. **Check it works**, then stop it again:

   ```sh
   sudo systemctl start statsrv-web
   curl -s http://127.0.0.1:47911/api/settings; echo
   sudo systemctl stop statsrv-web
   rm app.py index.html statsrv-web.service
   ```

   The answer should have `"has_token": true` and the version. The last line
   removes the copies from your home folder.

### Opening it

1. **On your computer, in this folder:**

   ```sh
   ./open-remote.sh you@statsrv-host
   ```

   It connects with SSH, asks for your sudo password if the host wants one,
   starts the panel there and prints `panel started`. Leave it running.
2. **Open <http://localhost:47919/>** in your browser. The address and
   token are already set on the host, so the settings are locked.
3. **Close it with Ctrl-C** in the terminal. The panel on the host stops
   and the script prints `panel stopped`. If the connection drops, the
   panel stops too.

If port 47919 is taken on your computer, give another one:
`./open-remote.sh you@statsrv-host 48000`, then open
<http://localhost:48000/>.

`open-remote.sh` needs `sh` and `ssh`: Linux and macOS have both. On Windows
run it in WSL or Git Bash.

If two people have it open, the first to close it stops the panel for both.

### Updating it

Copy the new `app.py` and `index.html` to the host as in *Installing it*,
then on the host:

```sh
sudo install -m 644 app.py index.html /opt/statsrv-web/
```

If `statsrv-web.service` changed too, also install it as in step 2 and run
`sudo systemctl daemon-reload`. The next `open-remote.sh` uses the new
version.

### Removing it

On the host:

```sh
sudo systemctl stop statsrv-web
sudo rm -r /opt/statsrv-web /etc/statsrv-web.env /etc/systemd/system/statsrv-web.service
sudo systemctl daemon-reload
sudo sed -i '/^panel /d' /etc/statsrv/get-tokens
sudo systemctl reload statsrv
```

The last two lines remove the panel's reader token from statsrv.

### How the service is set up

`statsrv-web.service`:

- has no `[Install]` section, so it can't be enabled and never starts at
  boot: only `open-remote.sh` starts it;
- listens on `127.0.0.1:47911`, set in `ExecStart` so the env file can't
  change it;
- reads statsrv at `http://127.0.0.1:47910/stats`, which locks the page's
  settings;
- runs as a throwaway user (`DynamicUser=yes`) that can't write anywhere.
  statsrv keeps its log under `/var/log/private`, which that user can't
  open, so the service binds the log folder read-only to `/run/statsrv-log`.

### When something goes wrong

- **`Unit statsrv-web.service not found`:** the panel isn't installed on the
  host: follow *Installing it*.
- **`bind [127.0.0.1]:47919: Address already in use`:** another
  `open-remote.sh` is still open, or something else uses the port. Close it,
  or give another port.
- **The page says statsrv refused the token:** the token in
  `/etc/statsrv-web.env` is not in `/etc/statsrv/get-tokens`, or statsrv
  wasn't reloaded after adding it. Redo step 1 and 3.
- **The page says it cannot read the log:** check that statsrv's log is at
  `/var/log/private/statsrv/statsrv.log`.

## Settings

Environment variables, for running `app.py` by hand. On the statsrv host they
go in `/etc/statsrv-web.env`.

| Variable        | Default                          | Description                                  |
|-----------------|----------------------------------|----------------------------------------------|
| `LISTEN`        | `127.0.0.1:47911`                | Address and port to listen on                |
| `STATSRV_URL`   | *(none)*                         | statsrv's `/stats` endpoint. Set, it overrides and locks the page's setting |
| `STATSRV_TOKEN` | *(none)*                         | A reader token. Set, it overrides and locks the page's setting |
| `STATSRV_LOG`   | `/var/log/statsrv/statsrv.log`   | statsrv's log file. Without it the page shows only matches |
| `PANEL_READER`  | `panel`                          | The token's name in `get-tokens`, so the page can hide its own requests |
| `ALLOWED_HOSTS` | *(none)*                         | Comma-separated host names the page may be opened by. IP addresses and `localhost` always work |
| `PANEL_CONFIG`  | see [A](#a-on-your-computer)     | Where the page's settings are saved          |

## Security

The panel answers only requests from its own machine, so it needs no login:
on the statsrv host, SSH decides who may open it. While it runs, anyone
logged in on that machine can open it too. The page speaks plain HTTP, which
never leaves the machine; through `open-remote.sh` it crosses the network
inside SSH. statsrv's API is plain HTTP too, so a panel reading a statsrv on
another machine (way A) sends its reader token across the network
unencrypted. Don't put the panel behind a reverse proxy: the proxy's
requests come from `localhost`, so everyone who can reach the proxy could
open the panel.

The panel answers only to IP addresses, `localhost` and the names in
`ALLOWED_HOSTS`, so a web page on another site can't read it through DNS
rebinding. If you open it by a name such as `http://stats.lan:47911/`, add
that name: `ALLOWED_HOSTS=stats.lan`. It fetches matches from statsrv at most
once every 10 seconds for each date, however many times the page is asked.

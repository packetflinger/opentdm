# statsrv

A small HTTP server that collects match stats from OpenTDM game servers and
serves them back as JSON.

## Why

When a match ends, OpenTDM can POST a JSON summary of the match: the map,
teams and scores, every player's kills, deaths and damage, per-weapon
accuracy, item pickups, and the spectators. It does this only when
`g_send_stats` is enabled. The game server just sends the document and
forgets about it, so something has to receive it and keep it.

statsrv is that receiver. It stores each match in a SQLite database and lets
websites, bots and scripts fetch recent matches by date, without needing
access to the game server or the database file.

## Building

You need Go (see `go.mod` for the version) and, to create the database ahead
of time, the `sqlite3` command line tool. The SQLite driver is pure Go, so no C
compiler is needed and the result is a single static binary.

```sh
make            # builds ./statsrv and creates ./statsrv.db
make statsrv    # only build the binary
make db         # only create the database from schema.sql
make clean      # remove the binary (the database is left alone)
```

`make db` never touches a database that already exists. To create one
somewhere else:

```sh
make db DB=/var/lib/statsrv/stats.db
```

Creating the database first is optional. statsrv creates any missing tables
from `schema.sql` (built into the binary) every time it starts.

## Running

```sh
./statsrv -post-tokens <file> [flags]
./statsrv -post-token <token> [flags]
```

| Flag       | Default       | Description                                  |
|------------|---------------|----------------------------------------------|
| `-addr`    | `:47910`      | Address and port to listen on                |
| `-db`      | `statsrv.db`  | SQLite database file                         |
| `-log`     | `statsrv.log` | Log file, appended to                        |
| `-max`     | `100`         | Most matches a single GET can return         |
| `-maxbody` | `1048576`     | Largest POST body accepted, in bytes         |
| `-post-tokens` | *(none)* | File of named tokens game servers may POST stats with (their `g_stats_token`), see [Tokens](#tokens). Re-read on `SIGHUP` |
| `-post-token` | *(none)*   | A single token game servers may POST stats with, for when you don't need a file |
| `-get-tokens` | *(none)*  | File of named tokens allowed to GET stats, see [Tokens](#tokens). Re-read on `SIGHUP` |
| `-get-token`  | *(none)*   | A single token allowed to GET stats, for when you don't need a file |

Examples:

```sh
# defaults: port 47910 on every interface, files in the current directory,
# anyone can read the stats. -post-tokens or -post-token is required
./statsrv -post-token s3cret

# each game server has its own token, listed in a file
./statsrv -post-tokens post-tokens

# require a token from the file to read the stats
./statsrv -post-token s3cret -get-tokens get-tokens

# or require a single token
./statsrv -post-token s3cret -get-token readme

# a different port
./statsrv -post-token s3cret -addr :8080

# only listen on one interface, eg a private network shared with game servers
./statsrv -post-token s3cret -addr 10.0.0.5:47910

# keep the database and log somewhere permanent
./statsrv -post-token s3cret -db /var/lib/statsrv/stats.db \
    -log /var/log/statsrv/statsrv.log

# never return more than 25 matches per request
./statsrv -post-token s3cret -max 25

# accept POST bodies up to 4 MB
./statsrv -post-token s3cret -maxbody 4194304
```

## Tokens

A missing or wrong token gets a `401`.

- **POST** needs a game server token in an `Authorization: Bearer <token>`
  header. Every game server sends its `g_stats_token` cvar this way. Set with
  `-post-tokens` or `-post-token`; one of them is required.
- **GET** needs a reader token in the `token` query parameter:
  `/stats?since=2026-10-01&token=9f2c4e...`, when `-get-tokens` or
  `-get-token` is set. Without either, anyone can read the stats.

### Token files

Give each game server, and each person or program that reads the stats, its
own token, so you can revoke one without affecting the others. List them in
files, one name and token per line: game servers' tokens in the file given
with `-post-tokens`, readers' tokens in the one given with `-get-tokens`.

```
# post-tokens: name and g_stats_token of each game server
dallas      5e8a1f2c9b70...
frankfurt   0c3d7b6e41a9...
```

```
# get-tokens: name and token of each reader
website     9f2c4e0b7d1a...
discordbot  71ab03c95e2f...
alice       c4d1e8a6f0b3...
```

- Lines starting with `#` and blank lines are ignored. Names and tokens must
  each be unique within a file.
- The name of the token used is logged with every request, for example
  `stored match 42 from dallas` or `GET since 2026-10-01T00:00:00Z by
  discordbot`.
- To make a token: `openssl rand -hex 16`
- To revoke one, delete or comment out its line.

statsrv re-reads both files when it gets `SIGHUP`, so changes take effect
without a restart: `systemctl reload statsrv`, or `kill -HUP <pid>`. If an
edited file has a mistake, statsrv logs it and keeps the tokens that file had.

An empty file lets nobody in: no game server can send stats with an empty
`-post-tokens` file, and nobody can read them with an empty `-get-tokens`
file. `-post-token` and `-get-token` each add one more token, logged as
`post-token` and `get-token`, and can be used with or without a file.

Because the GET token is part of the URL, it can end up in browser history and in
the logs of any proxy in front of statsrv. statsrv blanks it out in its own
log.

statsrv only speaks plain HTTP, so tokens cross the network unencrypted. If
you need HTTPS, put it behind a reverse proxy such as nginx or Caddy.

### As a systemd service

`statsrv.service` runs statsrv at boot and restarts it if it exits. It runs as
an unprivileged dynamic user. The database goes in `/var/lib/statsrv` and the
log in `/var/log/statsrv`; systemd creates both directories.

```sh
make statsrv
sudo cp statsrv /usr/local/bin/
sudo install -D -m 644 /dev/null /etc/statsrv/post-tokens
sudo install -D -m 644 /dev/null /etc/statsrv/get-tokens
sudo cp statsrv.service /etc/systemd/system/
sudo systemctl daemon-reload
sudo systemctl enable --now statsrv
```

Before starting it, add your game servers' tokens to
`/etc/statsrv/post-tokens` and your readers' tokens to
`/etc/statsrv/get-tokens`. To change the flags later, edit the `ExecStart=`
line, or run `systemctl edit statsrv` to override it. To let anyone read the
stats, remove `-get-tokens` from it.

To add or revoke a game server or reader:

```sh
sudoedit /etc/statsrv/post-tokens   # or get-tokens
sudo systemctl reload statsrv
```

The service runs as a dynamic user that systemd creates when it starts, and
that user can't own a file in `/etc`, so the token files have to be
world-readable (644). On a machine other people can log into, they could read
the tokens, and with a POST token they could add made-up matches.

## Configuring the game server

In the OpenTDM server config:

```
set g_send_stats 1
set g_stats_url "http://stats.example.com:47910/stats"
set g_stats_token "s3cret"
```

`g_stats_token` defaults to `changeme`. It must be one of statsrv's POST
tokens, from `-post-tokens` or `-post-token`, or statsrv rejects the stats.

## API

Both endpoints are at `/stats`.

### POST /stats

Stores one match. The game server sends this automatically when the match
ends, also when it stops early (restart, map change, shutdown) with the
stats so far. statsrv records when it received the match (`received`) and the address
it came from (`source`).

```sh
curl -X POST -H 'Content-Type: application/json' \
    -H 'Authorization: Bearer s3cret' \
    --data-binary @match.json http://localhost:47910/stats
```

```json
{"id":42}
```

A body that isn't valid JSON, or has a bad `time` or player `team`, gets a
`400` with `{"error":"..."}`.

### GET /stats?since=DATE[&limit=N][&token=TOKEN]

Returns the matches that ended at or after `since`, oldest first.

`since` accepts any of these forms. Times without a time zone are taken as UTC.

- `2026-10-01`
- `2026-10-01 18:30:00` (encode the space as `%20` in a URL)
- `2026-10-01T18:30:00`
- `2026-10-01T18:30:00Z` or `2026-10-01T14:30:00-04:00` (RFC 3339)

`limit` asks for fewer matches. It can't go above `-max`.

`token` is required when statsrv runs with `-get-tokens` or `-get-token`, and
must be one of the reader tokens.

```sh
curl 'http://localhost:47910/stats?since=2026-10-01'
curl 'http://localhost:47910/stats?since=2026-10-01T18:30:00Z&limit=10'

# when statsrv runs with -get-token readme, or "readme" is in the token file
curl 'http://localhost:47910/stats?since=2026-10-01&token=readme'
```

```json
{
  "since": "2026-10-01T00:00:00Z",
  "count": 1,
  "more": false,
  "matches": [
    {
      "id": 42,
      "time": "2026-10-05T21:14:02Z",
      "received": "2026-10-05T21:14:02Z",
      "source": "203.0.113.7",
      "map": "q2dm1",
      "demo": "...",
      "demo_hostname": null,
      "home_team": "A",
      "home_score": 10,
      "away_team": "B",
      "away_score": 5,
      "status": "completed",
      "winner": "home",
      "mode": 0,
      "timelimit": 10,
      "home_lineup": 2,
      "away_lineup": 2,
      "players": [
        {
          "name": "player",
          "stats_id": "...",
          "team": "home",
          "ping": 45,
          "kills": 10,
          "started": true,
          "finished": true,
          "played_secs": 600,
          "left_by": null,
          "picked_by": null,
          "quad_kills": 2,
          "...": "...",
          "items": [
            {"name": "Railgun", "classname": "weapon_railgun", "accuracy": 55.5, "...": "..."}
          ]
        }
      ],
      "spectators": [{"name": "watcher", "stats_id": "..."}]
    }
  ]
}
```

If `more` is `true`, there were more matches than the limit allowed. To get
them, ask again with `since` set to the last match's `time`. `since` includes
matches at exactly that time, so skip any `id` you already have.

## Database

`schema.sql` defines four tables:

- `matches`: one row per match. `status` says how it ended: `completed`,
  `forfeit` (a team left), `canceled` (both teams left), `aborted` (a vote
  or an admin ended it, or the map, mode or settings changed during it),
  `restarted` (a vote restarted it) or `shutdown` (the server quit during
  it). `winner` is the team the game announced: `home`, `away`, `tie`, or
  `none` when it announced none (a canceled match, or one stopped by a
  restart, a map, mode or settings change, or a shutdown). A match aborted
  by a vote or an admin still has the team that was ahead as its winner.
  Both are NULL for matches stored before game servers sent them. `mode` is
  `g_gamemode` (0 TDM, 1 ITDM, 2 1v1), `timelimit` is in minutes,
  `home_lineup` and `away_lineup` are the players per team when the match
  started.
- `players`: each player in a match. `ping` is 0 for matches stored before
  game servers sent it. `started`: in the match from its start (0: joined
  later, e.g. an invited sub). `finished`: still on their team at the end.
  `played_secs`: time on their team while the match was played, timeouts
  not counted. `left_by`: how they last left their team during the match,
  NULL if they were on it at the end: `disconnect`, `kick` (kicked off the
  server), `spectate`, `removed` (a captain's or admin's kickplayer) or
  `switched` (accepted an invite to the other team). Someone who comes back with their joincode has it cleared.
  `picked_by`: the `stats_id` of the captain or admin who picked or invited
  them during the match, NULL if nobody did. `quad_*` and `pent_*`: kills, deaths and damage with the quad
  or the pent, as in the game's stats. These are NULL for matches stored
  before game servers sent them, like the four new `matches` columns.
- `player_items`: each player's weapon and item stats.
- `spectators`: who was watching.

[SCENARIOS.md](SCENARIOS.md) goes through every way a match ends and a player
leaves or joins it, what is stored in each case, and how to count wins and
matches played (a player can have two rows in one match).

Times are stored in UTC as `YYYY-MM-DDTHH:MM:SSZ`, so they sort correctly as
text. You can query the database directly with `sqlite3`:

```sh
sqlite3 statsrv.db "SELECT name, SUM(kills) FROM players
                    GROUP BY stats_id ORDER BY 2 DESC LIMIT 10"
```

## Security

Only clients that send one of the POST tokens can add matches. Don't use the
game's default `g_stats_token` of `changeme`, because anyone who knows a POST
token can add made-up matches.

Without `-get-tokens` or `-get-token`, anyone who can reach the port can read
every match, including each player's `stats_id`.

Tokens are sent over plain HTTP, so anyone who can watch the traffic between
a client and statsrv can read them. For more protection, firewall the port so
only your game servers and readers can reach it, listen on a private address
with `-addr`, or put statsrv behind an HTTPS reverse proxy.

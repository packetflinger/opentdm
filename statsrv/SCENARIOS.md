# Match end scenarios

This file lists every way a match can end, every way a player can leave or
join it, and what the game server sends to statsrv in each case. Use it to
check what a stored match means, and to write queries that read the
`status`, `winner` and player fields correctly.

Each scenario was played on a test server with real clients, and the stats
statsrv stored matched what is listed here.

- [How a match ends](#how-a-match-ends): `status` and `winner`
  - [completed](#completed)
  - [forfeit](#forfeit)
  - [canceled](#canceled)
  - [aborted by a vote or an admin](#aborted-by-a-vote-or-an-admin)
  - [aborted by a map, mode or settings change](#aborted-by-a-map-mode-or-settings-change)
  - [restarted](#restarted)
  - [shutdown](#shutdown)
- [Who played and how long](#who-played-and-how-long): `started`,
  `finished`, `played_secs`, the lineups
- [How a player left](#how-a-player-left): `left_by`
  - [disconnect](#disconnect)
  - [kick](#kick)
  - [spectate](#spectate)
  - [removed](#removed)
  - [switched](#switched)
  - [Coming back](#coming-back)
- [Who picked a player](#who-picked-a-player): `picked_by`
  - [A sub for a player who dropped](#a-sub-for-a-player-who-dropped)
- [A player with two rows in one match](#a-player-with-two-rows-in-one-match)
- [Reading the stats](#reading-the-stats)

## How a match ends

| `status` | How | `winner` | Sent |
|---|---|---|---|
| `completed` | The timelimit ran out | `home`, `away` or `tie` | At the end |
| `forfeit` | A team emptied during play | The team left on the server | At once |
| `canceled` | Both teams emptied during a timeout | `none` | At once |
| `aborted` | A vote or an admin ended it | The team ahead, or `tie` | At once |
| `aborted` | The map, mode or settings changed under it | `none` | Before the change |
| `restarted` | A vote restarted it | `none` | Before the restart |
| `shutdown` | The server quit or was stopped | `none` | Before the server exits |

A `winner` of `none` means the game announced no winner. A match that ended
early with a winner (`forfeit`, `aborted` by a vote or an admin) still has
one, so check `status` before counting it as a win.

### completed

The timelimit runs out with the teams still on the server. If the scores are
tied, the game adds overtime (or sudden death, depending on the server's
settings) and the match ends when that does. `winner` is the team with the
higher score, or `tie`.

Overtime counts as played time: a 1 minute match with 1 minute of overtime
has `played_secs` of 120 for the players who played all of it, more than
`timelimit` × 60.

Example: 1v1, `timelimit` 1, tied after a minute, one more suicide in
overtime:

```
status=completed  winner=home  home_score=-1  away_score=-2
bot1  home  started=true  finished=true  played_secs=120
bot2  away  started=true  finished=true  played_secs=120
```

### forfeit

Every player of one team leaves it while the match is being played:
disconnected, kicked, removed, or went to spectate. The match ends at once and
the other team wins.

```
status=forfeit  winner=home
bot1  home  finished=true   left_by=null
bot2  away  finished=false  left_by=spectate
```

A team emptying during a timeout does not end the match, so it can't forfeit
then. See [canceled](#canceled).

### canceled

During a timeout, a team can empty without ending the match: players may
leave and come back before play resumes. If both teams empty during the
timeout, the match ends with no winner.

```
status=canceled  winner=none  home_score=0  away_score=0
bot1  home  finished=false  left_by=spectate
bot2  away  finished=false  left_by=spectate
```

This is the only way to get `canceled`. When the teams empty one after the
other during play, the first empty team makes it a [forfeit](#forfeit).

### aborted by a vote or an admin

`vote abort` passes, or an admin uses `break`. The game ends the match and
announces the team that was ahead as the winner, so `winner` is that team or
`tie`. `status` says the match wasn't played out.

```
status=aborted  winner=home  home_score=0  away_score=-1
```

```
status=aborted  winner=tie  home_score=0  away_score=0
```

### aborted by a map, mode or settings change

The match stops without an end when, during it:

- an admin uses `changemap`
- `map` or `gamemap` is run on the server console or through rcon
- the mode or settings are applied under it: `sv applysettings`, or a passed
  mode or config vote

The stats so far are sent before the change, with `winner` `none` and the
map the match was played on, not the new one.

```
status=aborted  winner=none  map=q2dm1
```

Players can't vote for a new map, mode or config during a match, only during
warmup, so this needs an admin or the server console. Admins can't vote for
them during a match either. During a match the only votes allowed are
`timelimit`, `restart`, `kick` and `abort`. None are allowed during the
countdown or on the scoreboard after the match.

Players who want another map have to do it in two steps: `vote abort`, then
`vote map` in the warmup that follows. That match is stored as
[aborted by a vote](#aborted-by-a-vote-or-an-admin), with the team that was
ahead as its `winner`, not as aborted by a map change.

### restarted

`vote restart` passes during the match. The stats so far are sent, and the
match that follows is a new one with its own stats.

```
status=restarted  winner=none
```

### shutdown

The server stops during the match: `quit` or `killserver` on the console or
through rcon, or the process is stopped (e.g. `systemctl stop` or `restart`).
The stats so far are sent, and the server waits up to 5 seconds for statsrv to
receive them before it exits.

```
status=shutdown  winner=none
```

If statsrv doesn't answer within those 5 seconds, the match is lost. A server
that crashes or is killed (`SIGKILL`) sends nothing.

## Who played and how long

- `home_lineup` and `away_lineup` in the match: how many players each team had
  when the match started. A 2v2 that lost a player and took a sub is still a
  2v2 here.
- `started`: the player was on the team when the match started. `false` for
  anyone who joined later, such as an invited sub.
- `finished`: the player was on the team when the stats were sent.
- `played_secs`: how long the player was on the team while the match was
  played. Timeouts and the time a player was disconnected don't count.
  Overtime does.

Example: a 1v1 called a timeout 10 seconds in, and both players left 15
seconds into the timeout. Both have `played_secs` 10.

## How a player left

`left_by` says how a player last left their team during the match. It is
`null` for players still on their team at the end (`finished` true).

When one way of leaving causes another, the first is kept: a kicked player
also disconnects, and their `left_by` stays `kick`.

### disconnect

The player left the server or lost their connection.

```
bot3  home  started=true  finished=false  played_secs=4  left_by=disconnect
```

### kick

The player was kicked off the server: an admin's `kick` or `kickban`, or a
passed `vote kick`.

```
bot2  away  finished=false  left_by=kick
```

### spectate

The player went to spectate: the `spectate` (`observer`, `chase`, `spec`,
`obs`) command, or the spectator option of the menu.

### removed

A captain or an admin took the player off the team with `kickplayer`
(`removeplayer`, `remove`, `k`). The player stays on the server as a
spectator, so they also show up under the match's spectators.

```
bot4  home  started=true  finished=false  played_secs=10  left_by=removed
```

### switched

The player left their team by accepting an invite to the other team. They get
a second row for the other team, see
[A player with two rows in one match](#a-player-with-two-rows-in-one-match).

### Coming back

A player who gets back on their team during the match has their `left_by`
cleared: they reconnect with their joincode, use `rejoin` (`ghost`,
`restore`, `recover`) with it, or are invited back by their captain.
`started` stays as it was.

A player who went to spectate and was invited back by their captain has
`started` true and `picked_by` set:

```
bot4  away  started=true  finished=true  played_secs=16  left_by=null  picked_by=bot2
```

So `picked_by` alone doesn't mean a sub. `started` false does.

## Who picked a player

`picked_by` is the `stats_id` of the captain or admin who put the player on
their team during the match: with `pick`, or by inviting them with `invite`
and the player typing `accept`. It is `null` for players who joined during
warmup or got back on their own with their joincode.

When the server doesn't allow picking (`g_tdm_allow_pick` 0), `pick` sends an
invite instead.

### A sub for a player who dropped

A 2v2 with five or more players on the server, the rest spectating. A player
disconnects during the match, and their captain invites one of the
spectators, who accepts.

```
status=completed  winner=home  home_lineup=2  away_lineup=2
bot1  home  started=true   finished=true   played_secs=60  left_by=null        picked_by=null
bot3  home  started=true   finished=false  played_secs=11  left_by=disconnect  picked_by=null
bot5  home  started=false  finished=true   played_secs=43  left_by=null        picked_by=bot1
bot2  away  started=true   finished=true   played_secs=60  left_by=null        picked_by=null
bot4  away  started=true   finished=true   played_secs=60  left_by=null        picked_by=null
```

The player who dropped and the sub each have their own row. Their
`played_secs` add up to less than the match, by the time the team was a
player short (here 6 seconds).

## A player with two rows in one match

The game keeps a player's stats for each team they played on during a match,
so a player who changes teams has a row for each, with the same `stats_id`.
The kills, deaths and damage in each row are the ones for that team's score.

Only one sequence gets there, because a player on a team can't be invited and
invites are cleared when the match starts:

1. The player is on a team when the match starts and gets a joincode.
2. They disconnect, and connect again without their joincode, so they come
   back as a spectator.
3. The other team's captain invites them.
4. They use `rejoin` with their joincode and are back on their team.
5. They accept the invite and move to the other team.

```
status=aborted  winner=home  home_lineup=2  away_lineup=1
bot1  home  started=true   finished=true   played_secs=34  left_by=null      picked_by=null
bot4  home  started=true   finished=false  played_secs=5   left_by=switched  picked_by=null
bot2  away  started=true   finished=true   played_secs=34  left_by=null      picked_by=null
bot4  away  started=false  finished=true   played_secs=8   left_by=null      picked_by=bot2
```

The home row is the team bot4 started with and left by switching. The away
row is the team they joined later and finished with.

## Reading the stats

- **Wins and losses**: count only `status` `completed` (and `forfeit` if
  forfeits count for you). `aborted` can have a winner too.
- **Matches played by a player**: count `DISTINCT match_id`, not rows, because
  a player can have two rows in one match.
- **A player's team in a match**: if they have two rows, the one with
  `finished` true is the team they ended with. If neither has it, they left
  before the end.
- **Sums** of kills, deaths, damage and `played_secs` over rows are right as
  they are: two rows in one match are two parts of the player's time.
- **Subs**: `started` false. Who brought them in: `picked_by`.
- **Matches stored before these fields were sent** have `status`, `winner`,
  `mode`, `timelimit`, the lineups and the new player fields set to NULL.

```sh
# wins per player, from matches that were played out
sqlite3 statsrv.db "SELECT p.stats_id, COUNT(DISTINCT m.id)
                    FROM players p JOIN matches m ON m.id = p.match_id
                    WHERE m.status = 'completed' AND p.team = m.winner
                      AND p.finished = 1
                    GROUP BY p.stats_id ORDER BY 2 DESC"
```

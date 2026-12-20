-- Match stats POSTed by OpenTDM servers (g_send_stats / g_stats_url).
-- All times are UTC, stored as "YYYY-MM-DDTHH:MM:SSZ" so they sort as text.

CREATE TABLE IF NOT EXISTS matches (
    id            INTEGER PRIMARY KEY,
    time          TEXT    NOT NULL,  -- when the match ended, from the game server
    received      TEXT    NOT NULL,  -- when statsrv got it
    source        TEXT    NOT NULL,  -- address the POST came from
    map           TEXT,
    demo          TEXT,
    demo_hostname TEXT,
    home_team     TEXT,
    home_score    INTEGER NOT NULL,
    away_team     TEXT,
    away_score    INTEGER NOT NULL,
    status        TEXT,  -- completed, forfeit, canceled, aborted, restarted or
                         -- shutdown; NULL if not sent
    winner        TEXT,  -- home, away, tie or none; NULL if not sent
    -- NULL in the columns below if not sent
    mode          INTEGER,  -- g_gamemode: 0 TDM, 1 ITDM, 2 1v1
    timelimit     INTEGER,  -- minutes
    home_lineup   INTEGER,  -- players per team when the match started
    away_lineup   INTEGER
);

CREATE INDEX IF NOT EXISTS matches_time ON matches (time, id);

CREATE TABLE IF NOT EXISTS players (
    id                   INTEGER PRIMARY KEY,
    match_id             INTEGER NOT NULL REFERENCES matches (id) ON DELETE CASCADE,
    name                 TEXT,
    stats_id             TEXT,
    team                 TEXT    NOT NULL,  -- "home" or "away"
    ping                 INTEGER NOT NULL DEFAULT 0,  -- 0 for matches stored before ping was sent
    kills                INTEGER NOT NULL,
    deaths               INTEGER NOT NULL,
    suicides             INTEGER NOT NULL,
    team_kills           INTEGER NOT NULL,
    telefrags            INTEGER NOT NULL,
    damage_dealt         INTEGER NOT NULL,
    damage_received      INTEGER NOT NULL,
    team_damage_dealt    INTEGER NOT NULL,
    team_damage_received INTEGER NOT NULL,
    -- NULL in the columns below if not sent
    started              INTEGER,  -- 1: in the match from its start
    finished             INTEGER,  -- 1: still on their team at the end
    played_secs          INTEGER,  -- on their team while the match was played
    left_by              TEXT,     -- how they left their team, see README
    picked_by            TEXT,     -- stats_id of who picked or invited them
    quad_kills           INTEGER,
    quad_deaths          INTEGER,
    quad_damage_dealt    INTEGER,
    quad_damage_received INTEGER,
    pent_kills           INTEGER,
    pent_deaths          INTEGER,
    pent_damage_dealt    INTEGER,
    pent_damage_received INTEGER
);

CREATE INDEX IF NOT EXISTS players_match ON players (match_id);
CREATE INDEX IF NOT EXISTS players_stats_id ON players (stats_id);

-- per player weapon and item stats, the "items" array of each player
CREATE TABLE IF NOT EXISTS player_items (
    id              INTEGER PRIMARY KEY,
    player_id       INTEGER NOT NULL REFERENCES players (id) ON DELETE CASCADE,
    name            TEXT,
    classname       TEXT,
    accuracy        REAL,  -- NULL for non-weapons and weapons never fired
    shots           INTEGER NOT NULL,
    hits            INTEGER NOT NULL,
    kills           INTEGER NOT NULL,
    deaths          INTEGER NOT NULL,
    damage_dealt    INTEGER NOT NULL,
    damage_received INTEGER NOT NULL,
    pickups         INTEGER NOT NULL,
    missed          INTEGER NOT NULL
);

CREATE INDEX IF NOT EXISTS player_items_player ON player_items (player_id);

CREATE TABLE IF NOT EXISTS spectators (
    id       INTEGER PRIMARY KEY,
    match_id INTEGER NOT NULL REFERENCES matches (id) ON DELETE CASCADE,
    name     TEXT,
    stats_id TEXT
);

CREATE INDEX IF NOT EXISTS spectators_match ON spectators (match_id);

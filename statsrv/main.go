// statsrv collects the match stats OpenTDM servers POST at the end of each
// match (g_send_stats 1, g_stats_url http://host:47910/stats), stores them in
// SQLite and serves them back as JSON:
//
//	GET /stats?since=2026-10-01[&limit=N][&token=T]
//
// POST requires "Authorization: Bearer <token>" with the game server's
// g_stats_token, one of the -post-tokens or -post-token. GET requires one of
// the reader tokens in the query string when -get-tokens or -get-token is
// set. Both token files are re-read on SIGHUP (systemctl reload statsrv).
package main

import (
	"database/sql"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"log"
	"net"
	"net/http"
	"os"
	"os/signal"
	"strconv"
	"strings"
	"syscall"
	"time"
)

const timeFormat = "2006-01-02T15:04:05Z"

// accepted forms of the "since" parameter, zoneless ones are taken as UTC
var sinceFormats = []string{
	time.RFC3339,
	"2006-01-02T15:04:05",
	"2006-01-02 15:04:05",
	"2006-01-02",
}

type server struct {
	db         *sql.DB
	maxLimit   int
	maxBody    int64
	postTokens *tokenSet
	getTokens  *tokenSet
}

func main() {
	addr := flag.String("addr", ":47910", "address and port to listen on")
	dbPath := flag.String("db", "statsrv.db", "SQLite database file")
	logPath := flag.String("log", "statsrv.log", "log file")
	maxLimit := flag.Int("max", 100, "most matches returned by one GET")
	maxBody := flag.Int64("maxbody", 1<<20, "largest POST body accepted, in bytes")
	postToken := flag.String("post-token", "", "a token game servers may send to POST stats (their g_stats_token), logged as \"post-token\"")
	postTokensPath := flag.String("post-tokens", "", "file of \"name token\" lines game servers may POST stats with, re-read on SIGHUP")
	getToken := flag.String("get-token", "", "a token allowed to GET stats, logged as \"get-token\"")
	getTokensPath := flag.String("get-tokens", "", "file of \"name token\" lines allowed to GET stats, re-read on SIGHUP")
	flag.Parse()

	// checked before logging moves to the file so it shows on the console
	if *postToken == "" && *postTokensPath == "" {
		log.Fatalf("-post-tokens or -post-token is required")
	}

	logFile, err := os.OpenFile(*logPath, os.O_CREATE|os.O_WRONLY|os.O_APPEND, 0644)
	if err != nil {
		log.Fatalf("opening log file: %v", err)
	}
	log.SetOutput(logFile)

	if *maxLimit < 1 {
		log.Fatalf("-max must be at least 1")
	}

	postTokens, err := newTokenSet("POST", *postTokensPath, "post-token", *postToken)
	if err != nil {
		log.Fatalf("reading POST tokens: %v", err)
	}
	getTokens, err := newTokenSet("GET", *getTokensPath, "get-token", *getToken)
	if err != nil {
		log.Fatalf("reading GET tokens: %v", err)
	}
	go reloadOnHangup(postTokens, getTokens)

	db, err := openDB(*dbPath)
	if err != nil {
		log.Fatalf("opening database %s: %v", *dbPath, err)
	}
	defer db.Close()

	s := &server{
		db:         db,
		maxLimit:   *maxLimit,
		maxBody:    *maxBody,
		postTokens: postTokens,
		getTokens:  getTokens,
	}
	mux := http.NewServeMux()
	mux.HandleFunc("POST /stats", s.postStats)
	mux.HandleFunc("GET /stats", s.getStats)

	srv := &http.Server{
		Addr:              *addr,
		Handler:           mux,
		ReadHeaderTimeout: 10 * time.Second,
		ReadTimeout:       30 * time.Second,
		WriteTimeout:      60 * time.Second,
		IdleTimeout:       120 * time.Second,
	}
	log.Printf("listening on %s, database %s", *addr, *dbPath)
	log.Printf("%d POST tokens loaded", postTokens.count())
	if postTokens.count() == 0 {
		log.Printf("the POST token file is empty, no game server can send stats")
	}
	if getTokens.required {
		log.Printf("%d GET tokens loaded", getTokens.count())
	} else {
		log.Printf("no -get-tokens or -get-token, anyone can GET stats")
	}
	log.Fatal(srv.ListenAndServe())
}

// postStats stores one match document from a game server.
func (s *server) postStats(w http.ResponseWriter, r *http.Request) {
	source, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		source = r.RemoteAddr
	}

	got, _ := strings.CutPrefix(r.Header.Get("Authorization"), "Bearer ")
	sender, ok := s.postTokens.match(got)
	if !ok {
		w.Header().Set("WWW-Authenticate", "Bearer")
		s.fail(w, r, http.StatusUnauthorized, "missing or wrong token")
		return
	}

	var m Match
	dec := json.NewDecoder(http.MaxBytesReader(w, r.Body, s.maxBody))
	if err := dec.Decode(&m); err != nil {
		s.fail(w, r, http.StatusBadRequest, fmt.Sprintf("bad JSON: %v", err))
		return
	}

	t, err := time.Parse(time.RFC3339, m.Time)
	if err != nil {
		s.fail(w, r, http.StatusBadRequest, fmt.Sprintf("bad time %q", m.Time))
		return
	}
	for _, p := range m.Players {
		if p.Team != "home" && p.Team != "away" {
			s.fail(w, r, http.StatusBadRequest, fmt.Sprintf("bad team %q", p.Team))
			return
		}
	}

	m.Time = t.UTC().Format(timeFormat)
	m.Received = time.Now().UTC().Format(timeFormat)
	m.Source = source

	id, err := insertMatch(s.db, &m)
	if err != nil {
		s.fail(w, r, http.StatusInternalServerError, fmt.Sprintf("storing match: %v", err))
		return
	}

	log.Printf("%s: stored match %d from %s (%s on %s, %d players)", source, id, sender, m.Time,
		deref(m.Map), len(m.Players))
	writeJSON(w, http.StatusCreated, map[string]int64{"id": id})
}

// getStats returns matches that ended at or after the "since" parameter,
// oldest first. "more" tells the caller to ask again from the last match's
// time to get the rest; since is inclusive, so skip the ids already seen.
func (s *server) getStats(w http.ResponseWriter, r *http.Request) {
	q := r.URL.Query()

	reader, ok := s.getTokens.match(q.Get("token"))
	if !ok {
		s.fail(w, r, http.StatusUnauthorized, "missing or wrong token")
		return
	}

	sinceParam := q.Get("since")
	if sinceParam == "" {
		s.fail(w, r, http.StatusBadRequest, "missing since parameter")
		return
	}
	since, err := parseSince(sinceParam)
	if err != nil {
		s.fail(w, r, http.StatusBadRequest, err.Error())
		return
	}

	limit := s.maxLimit
	if l := q.Get("limit"); l != "" {
		n, err := strconv.Atoi(l)
		if err != nil || n < 1 {
			s.fail(w, r, http.StatusBadRequest, fmt.Sprintf("bad limit %q", l))
			return
		}
		limit = min(n, s.maxLimit)
	}

	// fetch one extra to know whether there are more
	matches, err := matchesSince(s.db, since.Format(timeFormat), limit+1)
	if err != nil {
		s.fail(w, r, http.StatusInternalServerError, fmt.Sprintf("reading matches: %v", err))
		return
	}
	more := len(matches) > limit
	if more {
		matches = matches[:limit]
	}

	by := ""
	if reader != "" {
		by = " by " + reader
	}
	log.Printf("%s: GET since %s%s, returned %d matches", r.RemoteAddr,
		since.Format(timeFormat), by, len(matches))
	writeJSON(w, http.StatusOK, map[string]any{
		"since":   since.Format(timeFormat),
		"count":   len(matches),
		"more":    more,
		"matches": matches,
	})
}

// reloadOnHangup re-reads the token files each time statsrv gets SIGHUP. A
// file with a mistake keeps its old tokens without stopping the others from
// reloading.
func reloadOnHangup(sets ...*tokenSet) {
	hup := make(chan os.Signal, 1)
	signal.Notify(hup, syscall.SIGHUP)
	for range hup {
		reloaded := false
		for _, t := range sets {
			if t.path == "" {
				continue
			}
			reloaded = true
			if err := t.reload(); err != nil {
				log.Printf("SIGHUP: keeping the old %s tokens, %v", t.kind, err)
				continue
			}
			log.Printf("SIGHUP: reloaded %s, %d %s tokens", t.path, t.count(), t.kind)
		}
		if !reloaded {
			log.Printf("SIGHUP: no token files to reload")
		}
	}
}

func parseSince(v string) (time.Time, error) {
	for _, f := range sinceFormats {
		if t, err := time.Parse(f, v); err == nil {
			return t.UTC(), nil
		}
	}
	return time.Time{}, errors.New("bad since parameter, use YYYY-MM-DD, " +
		"YYYY-MM-DD HH:MM:SS (UTC) or RFC 3339")
}

func (s *server) fail(w http.ResponseWriter, r *http.Request, code int, msg string) {
	log.Printf("%s: %s %s: %d %s", r.RemoteAddr, r.Method, redactedURL(r), code, msg)
	writeJSON(w, code, map[string]string{"error": msg})
}

func writeJSON(w http.ResponseWriter, code int, v any) {
	w.Header().Set("Content-Type", "application/json")
	w.WriteHeader(code)
	if err := json.NewEncoder(w).Encode(v); err != nil {
		log.Printf("writing response: %v", err)
	}
}

// redactedURL is r's URL with any token parameter blanked, for logging.
func redactedURL(r *http.Request) string {
	q := r.URL.Query()
	if !q.Has("token") {
		return r.URL.String()
	}
	q.Set("token", "REDACTED")
	u := *r.URL
	u.RawQuery = q.Encode()
	return u.String()
}

func deref(s *string) string {
	if s == nil {
		return ""
	}
	return *s
}

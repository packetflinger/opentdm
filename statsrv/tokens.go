package main

import (
	"bufio"
	"crypto/subtle"
	"fmt"
	"os"
	"strings"
	"sync"
)

// namedToken is one client's token, named so the log can say who used it
// and so one can be revoked without touching the others.
type namedToken struct {
	name  string
	token string
}

// tokenSet is the set of tokens allowed to GET or to POST stats: the lines
// of a token file plus an optional single token from a flag. The list is
// replaced as a whole when the file is reloaded, so requests never see half
// a file.
type tokenSet struct {
	kind     string // "GET" or "POST", for log messages
	mu       sync.RWMutex
	path     string       // token file, "" if none
	flag     *namedToken  // single token from the flag, nil if none
	tokens   []namedToken // from the file, then the flag
	required bool         // false only when neither a file nor a flag token is set
}

// newTokenSet loads the token file at path, if any, plus flagToken, which is
// logged under flagName.
func newTokenSet(kind, path, flagName, flagToken string) (*tokenSet, error) {
	t := &tokenSet{kind: kind, path: path, required: path != "" || flagToken != ""}
	if flagToken != "" {
		t.flag = &namedToken{name: flagName, token: flagToken}
	}
	if err := t.reload(); err != nil {
		return nil, err
	}
	return t, nil
}

// reload re-reads the token file. On any error the current tokens are kept,
// so a typo in the file doesn't lock every client out.
func (t *tokenSet) reload() error {
	var tokens []namedToken
	if t.path != "" {
		var err error
		if tokens, err = readTokenFile(t.path); err != nil {
			return err
		}
	}
	if t.flag != nil {
		tokens = append(tokens, *t.flag)
	}

	t.mu.Lock()
	t.tokens = tokens
	t.mu.Unlock()
	return nil
}

// match returns the name of the token got matches, and whether it matched.
// When no tokens are configured at all, everyone matches with an empty name.
// Every token is compared in constant time, so timing doesn't reveal which
// one came close.
func (t *tokenSet) match(got string) (string, bool) {
	if !t.required {
		return "", true
	}
	if got == "" {
		return "", false
	}

	t.mu.RLock()
	defer t.mu.RUnlock()
	name, found := "", false
	for _, nt := range t.tokens {
		if subtle.ConstantTimeCompare([]byte(got), []byte(nt.token)) == 1 {
			name, found = nt.name, true
		}
	}
	return name, found
}

func (t *tokenSet) count() int {
	t.mu.RLock()
	defer t.mu.RUnlock()
	return len(t.tokens)
}

// readTokenFile parses a token file: one "name token" pair per line, blank
// lines and lines starting with # ignored. Names and tokens must be unique.
func readTokenFile(path string) ([]namedToken, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()

	var tokens []namedToken
	names := map[string]bool{}
	seen := map[string]string{}
	sc := bufio.NewScanner(f)
	for n := 1; sc.Scan(); n++ {
		line := strings.TrimSpace(sc.Text())
		if line == "" || strings.HasPrefix(line, "#") {
			continue
		}
		fields := strings.Fields(line)
		if len(fields) != 2 {
			return nil, fmt.Errorf("%s:%d: want \"name token\", got %d fields", path, n, len(fields))
		}
		name, token := fields[0], fields[1]
		if names[name] {
			return nil, fmt.Errorf("%s:%d: name %q used twice", path, n, name)
		}
		if other, dup := seen[token]; dup {
			return nil, fmt.Errorf("%s:%d: %s has the same token as %s", path, n, name, other)
		}
		names[name] = true
		seen[token] = name
		tokens = append(tokens, namedToken{name, token})
	}
	if err := sc.Err(); err != nil {
		return nil, fmt.Errorf("%s: %w", path, err)
	}
	return tokens, nil
}

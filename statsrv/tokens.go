package main

import (
	"bufio"
	"crypto/subtle"
	"fmt"
	"os"
	"strings"
	"sync"
)

// namedToken is one reader's GET token, named so the log can say who read
// the stats and so one can be revoked without touching the others.
type namedToken struct {
	name  string
	token string
}

// getTokens is the set of tokens allowed to GET stats. It's replaced as a
// whole when the token file is reloaded, so readers never see half a file.
type getTokens struct {
	mu       sync.RWMutex
	path     string       // -get-tokens file, "" if none
	flag     *namedToken  // -get-token, nil if none
	tokens   []namedToken // from the file, then the flag
	required bool         // false only when neither -get-token nor -get-tokens is set
}

func newGetTokens(path, flagToken string) (*getTokens, error) {
	t := &getTokens{path: path, required: path != "" || flagToken != ""}
	if flagToken != "" {
		t.flag = &namedToken{name: "get-token", token: flagToken}
	}
	if err := t.reload(); err != nil {
		return nil, err
	}
	return t, nil
}

// reload re-reads the token file. On any error the current tokens are kept,
// so a typo in the file doesn't lock every reader out.
func (t *getTokens) reload() error {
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
func (t *getTokens) match(got string) (string, bool) {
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

func (t *getTokens) count() int {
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

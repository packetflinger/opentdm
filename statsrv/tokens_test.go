package main

import (
	"os"
	"path/filepath"
	"testing"
)

func writeTokens(t *testing.T, content string) string {
	t.Helper()
	path := filepath.Join(t.TempDir(), "get-tokens")
	if err := os.WriteFile(path, []byte(content), 0600); err != nil {
		t.Fatal(err)
	}
	return path
}

func TestGetTokensMatch(t *testing.T) {
	path := writeTokens(t, "# name token\n\nwebsite aaa\n  alice   bbb  \n")
	gt, err := newTokenSet("GET", path, "get-token", "ccc")
	if err != nil {
		t.Fatal(err)
	}

	for _, tc := range []struct {
		got, name string
		ok        bool
	}{
		{"aaa", "website", true},
		{"bbb", "alice", true},
		{"ccc", "get-token", true},
		{"zzz", "", false},
		{"", "", false},
		{"# name", "", false},
	} {
		name, ok := gt.match(tc.got)
		if name != tc.name || ok != tc.ok {
			t.Errorf("match(%q) = %q, %v; want %q, %v", tc.got, name, ok, tc.name, tc.ok)
		}
	}
}

func TestGetTokensNoneConfigured(t *testing.T) {
	gt, err := newTokenSet("GET", "", "get-token", "")
	if err != nil {
		t.Fatal(err)
	}
	if _, ok := gt.match(""); !ok {
		t.Error("with no tokens configured, anyone should be allowed")
	}
}

func TestGetTokensEmptyFileAllowsNobody(t *testing.T) {
	gt, err := newTokenSet("GET", writeTokens(t, "# everyone revoked\n"), "get-token", "")
	if err != nil {
		t.Fatal(err)
	}
	if _, ok := gt.match(""); ok {
		t.Error("an empty token file must not open reads to everyone")
	}
}

func TestGetTokensReload(t *testing.T) {
	path := writeTokens(t, "website aaa\nalice bbb\n")
	gt, err := newTokenSet("GET", path, "get-token", "")
	if err != nil {
		t.Fatal(err)
	}

	// revoke alice
	os.WriteFile(path, []byte("website aaa\n"), 0600)
	if err := gt.reload(); err != nil {
		t.Fatal(err)
	}
	if _, ok := gt.match("bbb"); ok {
		t.Error("revoked token still matches")
	}
	if _, ok := gt.match("aaa"); !ok {
		t.Error("untouched token stopped matching")
	}

	// a broken file keeps the current tokens
	os.WriteFile(path, []byte("website\n"), 0600)
	if err := gt.reload(); err == nil {
		t.Error("broken file reloaded without error")
	}
	if _, ok := gt.match("aaa"); !ok {
		t.Error("broken reload dropped the existing tokens")
	}
}

func TestReadTokenFileErrors(t *testing.T) {
	for name, content := range map[string]string{
		"one field":       "website\n",
		"three fields":    "website aaa extra\n",
		"duplicate name":  "website aaa\nwebsite bbb\n",
		"duplicate token": "website aaa\nalice aaa\n",
	} {
		if _, err := readTokenFile(writeTokens(t, content)); err == nil {
			t.Errorf("%s: no error", name)
		}
	}
	if _, err := readTokenFile(filepath.Join(t.TempDir(), "missing")); err == nil {
		t.Error("missing file: no error")
	}
}

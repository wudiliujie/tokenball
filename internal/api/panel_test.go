package api

import (
	"encoding/json"
	"net/http"
	"strings"
	"testing"
)

func TestPanel_RootReturnsHTML(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "GET", "/", nil)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET / got %d, want 200; body=%s", rec.Code, rec.Body.String())
	}
	ct := rec.Header().Get("Content-Type")
	if !strings.HasPrefix(ct, "text/html") {
		t.Errorf("Content-Type = %q, want text/html prefix", ct)
	}
	if rec.Header().Get("Cache-Control") != "no-store" {
		t.Errorf("Cache-Control = %q, want no-store", rec.Header().Get("Cache-Control"))
	}
	body := rec.Body.String()
	if !strings.Contains(body, "<title>TokenBall Panel</title>") {
		t.Errorf("HTML missing title; first 200 bytes: %.200s", body)
	}
	if !strings.Contains(body, "fetch(") {
		t.Errorf("HTML missing fetch() call")
	}
	if !strings.Contains(body, "X-TokenBall-Auth") {
		t.Errorf("HTML missing X-TokenBall-Auth reference")
	}
}

func TestPanel_PanelPath(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "GET", "/panel", nil)
	if rec.Code != http.StatusOK {
		t.Fatalf("GET /panel got %d, want 200", rec.Code)
	}
	if !strings.HasPrefix(rec.Header().Get("Content-Type"), "text/html") {
		t.Errorf("/panel Content-Type = %q", rec.Header().Get("Content-Type"))
	}
}

func TestPanel_UnknownPath404JSON(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "GET", "/api/wrong-path", nil)
	if rec.Code != http.StatusNotFound {
		t.Fatalf("/api/wrong-path got %d, want 404; body=%s", rec.Code, rec.Body.String())
	}
	ct := rec.Header().Get("Content-Type")
	if !strings.HasPrefix(ct, "application/json") {
		t.Errorf("404 Content-Type = %q, want application/json", ct)
	}
	var body errorBody
	if err := json.Unmarshal(rec.Body.Bytes(), &body); err != nil {
		t.Fatalf("404 body not JSON: %v; raw=%s", err, rec.Body.String())
	}
	if body.Error != "not_found" {
		t.Errorf("error = %q, want not_found", body.Error)
	}
}

func TestPanel_BypassesAuthEvenWhenEnabled(t *testing.T) {
	s := newTestServer(t, "secret-xyz")
	h := s.Routes()
	for _, path := range []string{"/", "/panel"} {
		rec := do(t, h, "GET", path, nil)
		if rec.Code != http.StatusOK {
			t.Errorf("%s with auth on but no header: got %d, want 200", path, rec.Code)
		}
	}
}

func TestPanel_HEAD(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "HEAD", "/", nil)
	if rec.Code != http.StatusOK {
		t.Fatalf("HEAD / got %d, want 200", rec.Code)
	}
	if rec.Body.Len() != 0 {
		t.Errorf("HEAD / wrote body of %d bytes, want 0", rec.Body.Len())
	}
}

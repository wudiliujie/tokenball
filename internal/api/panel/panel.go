// Package panel embeds a single self-contained HTML page (no CDN, no external
// fonts) and serves it on `/` and `/panel`. Anything else routed here returns
// the same JSON 404 shape as the rest of the API so a stray /api/wrong-path
// does not silently get the panel HTML.
package panel

import (
	_ "embed"
	"encoding/json"
	"net/http"
)

//go:embed panel.html
var indexHTML []byte

type errorBody struct {
	Error   string `json:"error"`
	Message string `json:"message"`
}

// Handler returns an http.Handler that serves the embedded HTML on "/" and
// "/panel" and writes a 404 JSON for any other path. The panel deliberately
// bypasses auth (same as /metrics) — its in-page fetch calls carry the token
// from localStorage when needed.
func Handler() http.Handler {
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		if r.Method != http.MethodGet && r.Method != http.MethodHead {
			writeJSON(w, http.StatusMethodNotAllowed, errorBody{Error: "method_not_allowed", Message: "GET only"})
			return
		}
		switch r.URL.Path {
		case "/", "/panel":
			w.Header().Set("Content-Type", "text/html; charset=utf-8")
			w.Header().Set("Cache-Control", "no-store")
			w.WriteHeader(http.StatusOK)
			if r.Method == http.MethodGet {
				_, _ = w.Write(indexHTML)
			}
		default:
			writeJSON(w, http.StatusNotFound, errorBody{Error: "not_found", Message: "no such route: " + r.URL.Path})
		}
	})
}

func writeJSON(w http.ResponseWriter, code int, body any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(body)
}

// Package api wires HTTP handlers over the aggregator + scanner.
// Endpoints (snake_case JSON, UTF-8):
//   GET /api/usage/today
//   GET /api/usage/summary?date=YYYY-MM-DD
//   GET /api/usage/models?date=YYYY-MM-DD
//   GET /metrics                         (Prometheus text, no auth)
//   GET /health                          (no auth)
//
// When the server is configured with a non-empty auth token, only /api/*
// requires the X-TokenBall-Auth header. /health and /metrics stay open so
// liveness checks and Prometheus scrapes don't need to carry secrets.
package api

import (
	"crypto/subtle"
	"encoding/json"
	"net/http"
	"regexp"
	"sync"
	"time"

	"tokenball-server/internal/aggregator"
	"tokenball-server/internal/api/panel"
	"tokenball-server/internal/metrics"
	"tokenball-server/internal/scanner"
)

const Version = "0.2.0"

type Server struct {
	agg       *aggregator.Aggregator
	tz        *time.Location
	started   time.Time
	authToken string
	metrics   *metrics.Registry

	mu       sync.RWMutex
	lastScan time.Time
	events   []scanEvent
}

type scanEvent struct {
	at     time.Time
	errors int
}

// NewServer wires the API. authToken="" disables auth; pass nil for metrics
// to disable the /metrics endpoint and per-request observation.
func NewServer(agg *aggregator.Aggregator, tz *time.Location, authToken string, reg *metrics.Registry) *Server {
	return &Server{
		agg:       agg,
		tz:        tz,
		started:   time.Now(),
		authToken: authToken,
		metrics:   reg,
	}
}

// RecordScan is invoked by the scan loop after every scan tick so /health
// can surface "last_scan_at" and a rolling 1h error count.
func (s *Server) RecordScan(at time.Time, errors int) {
	cutoff := time.Now().Add(-time.Hour)
	s.mu.Lock()
	defer s.mu.Unlock()
	s.lastScan = at
	s.events = append(s.events, scanEvent{at: at, errors: errors})
	i := 0
	for i < len(s.events) && s.events[i].at.Before(cutoff) {
		i++
	}
	if i > 0 {
		s.events = append(s.events[:0], s.events[i:]...)
	}
}

func (s *Server) Routes() http.Handler {
	mux := http.NewServeMux()
	// /api/* is the only namespace that gets auth-wrapped.
	mux.Handle("/api/usage/today", s.withAuth(s.withMetrics("/api/usage/today", s.handleToday)))
	mux.Handle("/api/usage/summary", s.withAuth(s.withMetrics("/api/usage/summary", s.handleSummary)))
	mux.Handle("/api/usage/models", s.withAuth(s.withMetrics("/api/usage/models", s.handleModels)))
	// /health and /metrics deliberately bypass auth.
	mux.HandleFunc("/health", s.handleHealth)
	if s.metrics != nil {
		mux.HandleFunc("/metrics", s.handleMetrics)
	}
	// Panel HTML at "/" (catchall) and "/panel". The handler itself returns
	// 404 JSON for any path other than those two so /api/wrong-path stays a
	// proper 404 instead of leaking the panel HTML. Bypasses auth like
	// /metrics — the in-page fetch carries the token from localStorage.
	panelHandler := panel.Handler()
	wrappedPanel := s.withMetrics("panel", func(w http.ResponseWriter, r *http.Request) {
		panelHandler.ServeHTTP(w, r)
	})
	mux.Handle("/", wrappedPanel)
	mux.Handle("/panel", wrappedPanel)
	return mux
}

// withAuth enforces the X-TokenBall-Auth header when an auth token is
// configured. ConstantTimeCompare prevents timing attacks against short-lived
// tokens. With empty authToken the middleware is a no-op.
func (s *Server) withAuth(next http.Handler) http.Handler {
	if s.authToken == "" {
		return next
	}
	expected := []byte(s.authToken)
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		got := r.Header.Get("X-TokenBall-Auth")
		if len(got) != len(expected) ||
			subtle.ConstantTimeCompare([]byte(got), expected) != 1 {
			writeError(w, http.StatusUnauthorized, "unauthorized", "missing or invalid auth token")
			return
		}
		next.ServeHTTP(w, r)
	})
}

// withMetrics wraps a handler and records request count + duration for the
// metrics registry. statusCapture grabs the WriteHeader code so we can bucket
// 2xx/4xx/5xx without parsing the response body.
func (s *Server) withMetrics(route string, h http.HandlerFunc) http.Handler {
	if s.metrics == nil {
		return h
	}
	return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		start := time.Now()
		sc := &statusCapture{ResponseWriter: w, code: http.StatusOK}
		h.ServeHTTP(sc, r)
		s.metrics.IncRequest(route, statusClass(sc.code))
		s.metrics.ObserveDuration(route, time.Since(start).Seconds())
	})
}

type statusCapture struct {
	http.ResponseWriter
	code        int
	wroteHeader bool
}

func (s *statusCapture) WriteHeader(code int) {
	if !s.wroteHeader {
		s.code = code
		s.wroteHeader = true
	}
	s.ResponseWriter.WriteHeader(code)
}

func (s *statusCapture) Write(p []byte) (int, error) {
	if !s.wroteHeader {
		s.wroteHeader = true
	}
	return s.ResponseWriter.Write(p)
}

func statusClass(code int) string {
	switch {
	case code >= 500:
		return "5xx"
	case code >= 400:
		return "4xx"
	case code >= 300:
		return "3xx"
	case code >= 200:
		return "2xx"
	default:
		return "1xx"
	}
}

var dateRE = regexp.MustCompile(`^\d{4}-\d{2}-\d{2}$`)

func (s *Server) handleToday(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		writeError(w, http.StatusMethodNotAllowed, "method_not_allowed", "GET only")
		return
	}
	writeJSON(w, http.StatusOK, s.agg.Today())
}

func (s *Server) handleSummary(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		writeError(w, http.StatusMethodNotAllowed, "method_not_allowed", "GET only")
		return
	}
	date, ok := s.parseDateParam(w, r)
	if !ok {
		return
	}
	writeJSON(w, http.StatusOK, s.agg.DailyUsage(date))
}

// modelsResponse is a narrower view of DailyUsage for clients that only care
// about the per-model breakdown — no totals.
type modelsResponse struct {
	Date       string                          `json:"date"`
	ByModel    map[string]scanner.ModelUsage   `json:"by_model"`
	ModelCount int                             `json:"model_count"`
	UpdatedAt  time.Time                       `json:"updated_at"`
}

func (s *Server) handleModels(w http.ResponseWriter, r *http.Request) {
	if r.Method != http.MethodGet {
		writeError(w, http.StatusMethodNotAllowed, "method_not_allowed", "GET only")
		return
	}
	date, ok := s.parseDateParam(w, r)
	if !ok {
		return
	}
	u := s.agg.DailyUsage(date)
	writeJSON(w, http.StatusOK, modelsResponse{
		Date:       u.Date,
		ByModel:    u.ByModel,
		ModelCount: len(u.ByModel),
		UpdatedAt:  u.UpdatedAt,
	})
}

// parseDateParam returns the validated date string and writes a 400 + false
// when the date is missing or malformed.
func (s *Server) parseDateParam(w http.ResponseWriter, r *http.Request) (string, bool) {
	date := r.URL.Query().Get("date")
	if date == "" {
		writeError(w, http.StatusBadRequest, "missing_date", "date query param required (YYYY-MM-DD)")
		return "", false
	}
	if !dateRE.MatchString(date) {
		writeError(w, http.StatusBadRequest, "invalid_date_format", "date must be YYYY-MM-DD")
		return "", false
	}
	if _, err := time.ParseInLocation("2006-01-02", date, s.tz); err != nil {
		writeError(w, http.StatusBadRequest, "invalid_date_format", "date must be YYYY-MM-DD")
		return "", false
	}
	return date, true
}

type healthResponse struct {
	Status             string    `json:"status"`
	Version            string    `json:"version"`
	LastScanAt         time.Time `json:"last_scan_at"`
	ScanErrorsLastHour int       `json:"scan_errors_last_hour"`
}

func (s *Server) handleHealth(w http.ResponseWriter, r *http.Request) {
	cutoff := time.Now().Add(-time.Hour)
	s.mu.RLock()
	last := s.lastScan
	var errs int
	for _, e := range s.events {
		if !e.at.Before(cutoff) {
			errs += e.errors
		}
	}
	s.mu.RUnlock()
	writeJSON(w, http.StatusOK, healthResponse{
		Status:             "ok",
		Version:            Version,
		LastScanAt:         last,
		ScanErrorsLastHour: errs,
	})
}

func (s *Server) handleMetrics(w http.ResponseWriter, r *http.Request) {
	w.Header().Set("Content-Type", metrics.ContentType)
	w.WriteHeader(http.StatusOK)
	_ = s.metrics.Encode(w)
}

func writeJSON(w http.ResponseWriter, code int, body any) {
	w.Header().Set("Content-Type", "application/json; charset=utf-8")
	w.WriteHeader(code)
	_ = json.NewEncoder(w).Encode(body)
}

type errorBody struct {
	Error   string `json:"error"`
	Message string `json:"message"`
}

func writeError(w http.ResponseWriter, code int, kind, msg string) {
	writeJSON(w, code, errorBody{Error: kind, Message: msg})
}

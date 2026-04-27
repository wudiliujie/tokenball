package api

import (
	"encoding/json"
	"io"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"

	"tokenball-server/internal/aggregator"
	"tokenball-server/internal/metrics"
	"tokenball-server/internal/pricing"
)

// pricingYAML is the smallest table that satisfies pricing.NewLoader.
const pricingYAML = `
default_model: claude-sonnet-4-6
models:
  claude-sonnet-4-6:
    input_per_mtok: 3.00
    output_per_mtok: 15.00
`

func newTestServer(t *testing.T, authToken string) *Server {
	t.Helper()
	dir := t.TempDir()
	pricePath := filepath.Join(dir, "pricing.yaml")
	if err := os.WriteFile(pricePath, []byte(pricingYAML), 0o644); err != nil {
		t.Fatal(err)
	}
	loader, err := pricing.NewLoader(pricePath, nil)
	if err != nil {
		t.Fatal(err)
	}
	tz, _ := time.LoadLocation("Asia/Shanghai")
	agg := aggregator.New(loader, tz)
	reg := metrics.New("test")
	return NewServer(agg, tz, authToken, reg)
}

func do(t *testing.T, h http.Handler, method, target string, headers map[string]string) *httptest.ResponseRecorder {
	t.Helper()
	req := httptest.NewRequest(method, target, nil)
	for k, v := range headers {
		req.Header.Set(k, v)
	}
	rec := httptest.NewRecorder()
	h.ServeHTTP(rec, req)
	return rec
}

func TestAuth_Disabled_AllowsAll(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	for _, path := range []string{"/api/usage/today", "/health"} {
		rec := do(t, h, "GET", path, nil)
		if rec.Code != http.StatusOK {
			t.Errorf("path %s without auth got %d, want 200", path, rec.Code)
		}
	}
}

func TestAuth_Enabled_BlocksAPIWithoutHeader(t *testing.T) {
	s := newTestServer(t, "secret-xyz")
	h := s.Routes()

	rec := do(t, h, "GET", "/api/usage/today", nil)
	if rec.Code != http.StatusUnauthorized {
		t.Fatalf("missing header got %d, want 401", rec.Code)
	}
	var body errorBody
	if err := json.Unmarshal(rec.Body.Bytes(), &body); err != nil {
		t.Fatal(err)
	}
	if body.Error != "unauthorized" {
		t.Errorf("error = %q, want unauthorized", body.Error)
	}

	rec = do(t, h, "GET", "/api/usage/today", map[string]string{"X-TokenBall-Auth": "wrong"})
	if rec.Code != http.StatusUnauthorized {
		t.Fatalf("wrong header got %d, want 401", rec.Code)
	}

	rec = do(t, h, "GET", "/api/usage/today", map[string]string{"X-TokenBall-Auth": "secret-xyz"})
	if rec.Code != http.StatusOK {
		t.Fatalf("correct header got %d, want 200", rec.Code)
	}
}

func TestAuth_HealthAndMetricsBypassAuth(t *testing.T) {
	s := newTestServer(t, "secret-xyz")
	h := s.Routes()

	for _, path := range []string{"/health", "/metrics"} {
		rec := do(t, h, "GET", path, nil)
		if rec.Code != http.StatusOK {
			t.Errorf("%s without auth got %d, want 200", path, rec.Code)
		}
	}
}

func TestModels_Success(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	tz, _ := time.LoadLocation("Asia/Shanghai")
	today := time.Now().In(tz).Format("2006-01-02")

	rec := do(t, h, "GET", "/api/usage/models?date="+today, nil)
	if rec.Code != http.StatusOK {
		t.Fatalf("got %d, want 200; body=%s", rec.Code, rec.Body.String())
	}
	var resp modelsResponse
	if err := json.Unmarshal(rec.Body.Bytes(), &resp); err != nil {
		t.Fatal(err)
	}
	if resp.Date != today {
		t.Errorf("date = %q, want %q", resp.Date, today)
	}
	if resp.ByModel == nil {
		t.Error("by_model should be non-nil (even if empty)")
	}
	// Confirm the narrow shape: total_tokens / total_cost_usd are absent.
	raw := rec.Body.String()
	if strings.Contains(raw, "total_tokens") || strings.Contains(raw, "total_cost_usd") {
		t.Errorf("/api/usage/models leaked totals fields: %s", raw)
	}
	if !strings.Contains(raw, "model_count") {
		t.Errorf("missing model_count: %s", raw)
	}
}

func TestModels_BadDate(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "GET", "/api/usage/models?date=invalid", nil)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("got %d, want 400", rec.Code)
	}
	var body errorBody
	if err := json.Unmarshal(rec.Body.Bytes(), &body); err != nil {
		t.Fatal(err)
	}
	if body.Error != "invalid_date_format" {
		t.Errorf("error = %q, want invalid_date_format", body.Error)
	}
}

func TestModels_MissingDate(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	rec := do(t, h, "GET", "/api/usage/models", nil)
	if rec.Code != http.StatusBadRequest {
		t.Fatalf("got %d, want 400", rec.Code)
	}
}

func TestMetrics_RecordsAPIRequests(t *testing.T) {
	s := newTestServer(t, "")
	h := s.Routes()
	tz, _ := time.LoadLocation("Asia/Shanghai")
	today := time.Now().In(tz).Format("2006-01-02")

	// Issue a few API calls to populate the registry.
	_ = do(t, h, "GET", "/api/usage/today", nil)
	_ = do(t, h, "GET", "/api/usage/summary?date="+today, nil)
	_ = do(t, h, "GET", "/api/usage/models?date=invalid", nil)

	rec := do(t, h, "GET", "/metrics", nil)
	if rec.Code != http.StatusOK {
		t.Fatalf("/metrics got %d", rec.Code)
	}
	body, _ := io.ReadAll(rec.Body)
	out := string(body)

	for _, want := range []string{
		"tokenball_api_requests_total",
		`route="/api/usage/today",status_class="2xx"`,
		`route="/api/usage/models",status_class="4xx"`,
		"tokenball_api_request_duration_seconds_bucket",
		"tokenball_build_info",
	} {
		if !strings.Contains(out, want) {
			t.Errorf("missing %q in /metrics output:\n%s", want, out)
		}
	}
}

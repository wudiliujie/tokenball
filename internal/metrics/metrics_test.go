package metrics

import (
	"bytes"
	"strings"
	"testing"
	"time"
)

func encodeToString(t *testing.T, r *Registry) string {
	t.Helper()
	var buf bytes.Buffer
	if err := r.Encode(&buf); err != nil {
		t.Fatal(err)
	}
	return buf.String()
}

func TestEncode_IncludesAllCoreSeries(t *testing.T) {
	r := New("9.9.9")
	r.SetScanStats(150*time.Millisecond, 42, 100, 2, time.Unix(1_700_000_000, 0))
	r.SetTodayUsage(12.3456, 987654)

	r.IncRequest("/api/usage/today", "2xx")
	r.IncRequest("/api/usage/today", "2xx")
	r.IncRequest("/api/usage/today", "4xx")
	r.ObserveDuration("/api/usage/today", 0.003)
	r.ObserveDuration("/api/usage/today", 0.04)

	out := encodeToString(t, r)

	for _, want := range []string{
		`# TYPE tokenball_scan_duration_seconds gauge`,
		`tokenball_scan_duration_seconds 0.15`,
		`tokenball_scan_records_total 100`,
		`tokenball_scan_errors_total 2`,
		`tokenball_scan_files 42`,
		`tokenball_last_scan_timestamp_seconds 1700000000`,
		`tokenball_today_cost_usd 12.3456`,
		`tokenball_today_tokens 987654`,
		`tokenball_api_requests_total{route="/api/usage/today",status_class="2xx"} 2`,
		`tokenball_api_requests_total{route="/api/usage/today",status_class="4xx"} 1`,
		`tokenball_api_request_duration_seconds_bucket{route="/api/usage/today",le="0.005"} 1`,
		`tokenball_api_request_duration_seconds_bucket{route="/api/usage/today",le="+Inf"} 2`,
		`tokenball_api_request_duration_seconds_count{route="/api/usage/today"} 2`,
		`tokenball_build_info{version="9.9.9"} 1`,
	} {
		if !strings.Contains(out, want) {
			t.Errorf("missing %q in:\n%s", want, out)
		}
	}
}

func TestEncode_NoAPISeriesWhenEmpty(t *testing.T) {
	r := New("t")
	out := encodeToString(t, r)
	// Build info always present
	if !strings.Contains(out, "tokenball_build_info") {
		t.Error("build_info missing")
	}
	// But API counters / histogram should NOT emit HELP/TYPE when empty.
	if strings.Contains(out, "tokenball_api_requests_total") {
		t.Errorf("api_requests_total should be omitted when empty, got:\n%s", out)
	}
	if strings.Contains(out, "tokenball_api_request_duration_seconds") {
		t.Errorf("api_request_duration_seconds should be omitted when empty, got:\n%s", out)
	}
}

func TestAPIKey_RoundTrip(t *testing.T) {
	cases := []struct{ route, status string }{
		{"/api/usage/today", "2xx"},
		{"/a", ""},
		{"", "5xx"},
		{"/multi/segment/path", "4xx"},
	}
	for _, c := range cases {
		k := apiKey(c.route, c.status)
		gotR, gotS := splitAPIKey(k)
		if gotR != c.route || gotS != c.status {
			t.Errorf("roundtrip (%q,%q) -> (%q,%q)", c.route, c.status, gotR, gotS)
		}
	}
}

func TestIncScanError(t *testing.T) {
	r := New("t")
	r.IncScanError()
	r.IncScanError()
	r.IncScanError()
	out := encodeToString(t, r)
	if !strings.Contains(out, "tokenball_scan_errors_total 3") {
		t.Errorf("expected scan_errors_total 3, got:\n%s", out)
	}
}

func TestFmtFloat(t *testing.T) {
	cases := []struct {
		in   float64
		want string
	}{
		{0, "0"},
		{1, "1"},
		{42, "42"},
		{1.5, "1.5"},
		{0.005, "0.005"},
	}
	for _, c := range cases {
		if got := fmtFloat(c.in); got != c.want {
			t.Errorf("fmtFloat(%v) = %q, want %q", c.in, got, c.want)
		}
	}
}

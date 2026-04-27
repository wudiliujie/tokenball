// Package metrics implements a minimal Prometheus text-format exposition
// (text/plain; version=0.0.4) without pulling in prometheus/client_golang.
// We only need a handful of counters / gauges / one histogram, so a 200-line
// hand-rolled registry keeps the binary single-dependency (yaml only).
package metrics

import (
	"fmt"
	"io"
	"math"
	"sort"
	"strconv"
	"sync"
	"sync/atomic"
	"time"
)

// ContentType is what handlers should return on /metrics.
const ContentType = "text/plain; version=0.0.4; charset=utf-8"

// Histogram buckets (seconds). Matches the spec from the dev plan.
var defaultBuckets = []float64{0.005, 0.01, 0.025, 0.05, 0.1, 0.25, 0.5, 1, 2.5, 5}

type Registry struct {
	version string

	// scan stats — single-writer (the scan loop), readable by Encode.
	scanDuration  atomicFloat64
	scanFiles     atomic.Int64
	scanRecords   atomic.Uint64 // counter (cumulative)
	scanErrors    atomic.Uint64 // counter (cumulative)
	lastScanUnix  atomicFloat64
	todayCostUSD  atomicFloat64
	todayTokens   atomic.Uint64

	// API request counters keyed by route+statusClass.
	apiCounters sync.Map // key string -> *atomic.Uint64

	// API latency histogram per route.
	apiHistMu sync.RWMutex
	apiHist   map[string]*histogram
}

// New constructs a registry. version becomes the label on tokenball_build_info.
func New(version string) *Registry {
	return &Registry{
		version: version,
		apiHist: make(map[string]*histogram),
	}
}

// SetScanStats is called by the scan loop after each Scan() completes.
// records / errs are deltas for this scan and are added to the cumulative
// counters; the rest are gauges.
func (r *Registry) SetScanStats(duration time.Duration, files int, recordsDelta int, errsDelta int, ts time.Time) {
	r.scanDuration.Store(duration.Seconds())
	r.scanFiles.Store(int64(files))
	if recordsDelta > 0 {
		r.scanRecords.Add(uint64(recordsDelta))
	}
	if errsDelta > 0 {
		r.scanErrors.Add(uint64(errsDelta))
	}
	if !ts.IsZero() {
		r.lastScanUnix.Store(float64(ts.Unix()))
	}
}

// IncScanError bumps the error counter without touching scan stats — used when
// Scan() itself returns an error and never produced records.
func (r *Registry) IncScanError() {
	r.scanErrors.Add(1)
}

// SetTodayUsage updates the today-snapshot gauges. Called after each scan.
func (r *Registry) SetTodayUsage(costUSD float64, tokens uint64) {
	r.todayCostUSD.Store(costUSD)
	r.todayTokens.Store(tokens)
}

// IncRequest records an API request count.
func (r *Registry) IncRequest(route, statusClass string) {
	k := apiKey(route, statusClass)
	v, _ := r.apiCounters.LoadOrStore(k, new(atomic.Uint64))
	v.(*atomic.Uint64).Add(1)
}

// ObserveDuration records an API request latency in seconds.
func (r *Registry) ObserveDuration(route string, sec float64) {
	r.apiHistMu.RLock()
	h, ok := r.apiHist[route]
	r.apiHistMu.RUnlock()
	if !ok {
		r.apiHistMu.Lock()
		if h, ok = r.apiHist[route]; !ok {
			h = newHistogram(defaultBuckets)
			r.apiHist[route] = h
		}
		r.apiHistMu.Unlock()
	}
	h.observe(sec)
}

// Encode writes the full registry snapshot in Prometheus text format.
func (r *Registry) Encode(w io.Writer) error {
	bw := &bufErr{w: w}

	// Scan-related metrics.
	writeGauge(bw, "tokenball_scan_duration_seconds",
		"Duration of the most recent JSONL scan in seconds.",
		r.scanDuration.Load())
	writeCounter(bw, "tokenball_scan_records_total",
		"Cumulative count of successfully parsed JSONL records.",
		float64(r.scanRecords.Load()))
	writeCounter(bw, "tokenball_scan_errors_total",
		"Cumulative count of scan errors (bad lines + scan failures).",
		float64(r.scanErrors.Load()))
	writeGauge(bw, "tokenball_scan_files",
		"Number of JSONL files seen by the most recent scan.",
		float64(r.scanFiles.Load()))
	writeGauge(bw, "tokenball_last_scan_timestamp_seconds",
		"Unix timestamp of the most recent completed scan.",
		r.lastScanUnix.Load())

	// API counters (one HELP/TYPE block, multiple labelled lines).
	apiKeys := r.collectAPIKeys()
	if len(apiKeys) > 0 {
		fmt.Fprintln(bw, "# HELP tokenball_api_requests_total HTTP API request count by route and status class.")
		fmt.Fprintln(bw, "# TYPE tokenball_api_requests_total counter")
		for _, k := range apiKeys {
			route, status := splitAPIKey(k)
			v, _ := r.apiCounters.Load(k)
			n := v.(*atomic.Uint64).Load()
			fmt.Fprintf(bw, "tokenball_api_requests_total{route=%q,status_class=%q} %d\n", route, status, n)
		}
	}

	// API latency histogram.
	r.apiHistMu.RLock()
	histRoutes := make([]string, 0, len(r.apiHist))
	for k := range r.apiHist {
		histRoutes = append(histRoutes, k)
	}
	sort.Strings(histRoutes)
	if len(histRoutes) > 0 {
		fmt.Fprintln(bw, "# HELP tokenball_api_request_duration_seconds API request latency distribution.")
		fmt.Fprintln(bw, "# TYPE tokenball_api_request_duration_seconds histogram")
		for _, route := range histRoutes {
			r.apiHist[route].encode(bw, "tokenball_api_request_duration_seconds", route)
		}
	}
	r.apiHistMu.RUnlock()

	// Snapshot gauges.
	writeGauge(bw, "tokenball_today_cost_usd",
		"Cached today total cost in USD (from the most recent scan).",
		r.todayCostUSD.Load())
	writeGauge(bw, "tokenball_today_tokens",
		"Cached today total token count (from the most recent scan).",
		float64(r.todayTokens.Load()))

	// Build info.
	fmt.Fprintln(bw, "# HELP tokenball_build_info Build/version info, value is constant 1.")
	fmt.Fprintln(bw, "# TYPE tokenball_build_info gauge")
	fmt.Fprintf(bw, "tokenball_build_info{version=%q} 1\n", r.version)

	return bw.err
}

func (r *Registry) collectAPIKeys() []string {
	var keys []string
	r.apiCounters.Range(func(k, _ any) bool {
		keys = append(keys, k.(string))
		return true
	})
	sort.Strings(keys)
	return keys
}

// apiKey is a deterministic encoding of (route, status_class) so it works as
// a sync.Map key. We split it back when emitting label sets.
func apiKey(route, status string) string {
	return route + "\x1f" + status
}

func splitAPIKey(k string) (string, string) {
	for i := 0; i < len(k); i++ {
		if k[i] == 0x1f {
			return k[:i], k[i+1:]
		}
	}
	return k, ""
}

// ---------- helpers ----------

func writeGauge(w io.Writer, name, help string, v float64) {
	fmt.Fprintf(w, "# HELP %s %s\n", name, help)
	fmt.Fprintf(w, "# TYPE %s gauge\n", name)
	fmt.Fprintf(w, "%s %s\n", name, fmtFloat(v))
}

func writeCounter(w io.Writer, name, help string, v float64) {
	fmt.Fprintf(w, "# HELP %s %s\n", name, help)
	fmt.Fprintf(w, "# TYPE %s counter\n", name)
	fmt.Fprintf(w, "%s %s\n", name, fmtFloat(v))
}

func fmtFloat(v float64) string {
	if math.IsNaN(v) {
		return "NaN"
	}
	if math.IsInf(v, 1) {
		return "+Inf"
	}
	if math.IsInf(v, -1) {
		return "-Inf"
	}
	// Integer-valued counters/gauges look cleaner without ".0".
	if v == math.Trunc(v) && math.Abs(v) < 1e15 {
		return strconv.FormatInt(int64(v), 10)
	}
	return strconv.FormatFloat(v, 'g', -1, 64)
}

// ---------- atomic float64 ----------

type atomicFloat64 struct{ v atomic.Uint64 }

func (a *atomicFloat64) Store(f float64) { a.v.Store(math.Float64bits(f)) }
func (a *atomicFloat64) Load() float64   { return math.Float64frombits(a.v.Load()) }

// ---------- histogram ----------

type histogram struct {
	mu      sync.Mutex
	buckets []float64
	counts  []uint64
	sum     float64
	count   uint64
}

func newHistogram(buckets []float64) *histogram {
	cp := make([]float64, len(buckets))
	copy(cp, buckets)
	return &histogram{
		buckets: cp,
		counts:  make([]uint64, len(cp)),
	}
}

func (h *histogram) observe(v float64) {
	h.mu.Lock()
	defer h.mu.Unlock()
	for i, b := range h.buckets {
		if v <= b {
			h.counts[i]++
		}
	}
	h.sum += v
	h.count++
}

func (h *histogram) encode(w io.Writer, name, route string) {
	h.mu.Lock()
	defer h.mu.Unlock()
	for i, b := range h.buckets {
		fmt.Fprintf(w, "%s_bucket{route=%q,le=%q} %d\n",
			name, route, formatBucket(b), h.counts[i])
	}
	fmt.Fprintf(w, "%s_bucket{route=%q,le=\"+Inf\"} %d\n", name, route, h.count)
	fmt.Fprintf(w, "%s_sum{route=%q} %s\n", name, route, fmtFloat(h.sum))
	fmt.Fprintf(w, "%s_count{route=%q} %d\n", name, route, h.count)
}

func formatBucket(b float64) string {
	// Prometheus convention: bucket label uses the literal go float repr.
	return strconv.FormatFloat(b, 'g', -1, 64)
}

// bufErr swallows the io.Writer error contract for fmt.Fprintf calls; we keep
// the first error and ignore later writes' returns.
type bufErr struct {
	w   io.Writer
	err error
}

func (b *bufErr) Write(p []byte) (int, error) {
	if b.err != nil {
		return 0, b.err
	}
	n, err := b.w.Write(p)
	if err != nil {
		b.err = err
	}
	return n, err
}

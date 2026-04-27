package aggregator

import (
	"os"
	"path/filepath"
	"sort"
	"testing"
	"time"

	"tokenball-server/internal/pricing"
	"tokenball-server/internal/scanner"
)

const pricingYAML = `
default_model: claude-sonnet-4-6
models:
  claude-sonnet-4-6:
    input_per_mtok: 3.00
    output_per_mtok: 15.00
  claude-opus-4-7:
    input_per_mtok: 15.00
    output_per_mtok: 75.00
`

func newTestAgg(t *testing.T) *Aggregator {
	t.Helper()
	dir := t.TempDir()
	p := filepath.Join(dir, "pricing.yaml")
	if err := os.WriteFile(p, []byte(pricingYAML), 0o644); err != nil {
		t.Fatal(err)
	}
	loader, err := pricing.NewLoader(p, nil)
	if err != nil {
		t.Fatal(err)
	}
	tz, _ := time.LoadLocation("Asia/Shanghai")
	return New(loader, tz)
}

func mkRecord(ts time.Time, model string, in, out uint64) scanner.Record {
	return scanner.Record{
		Timestamp: ts,
		Model:     model,
		Counts:    scanner.TokenCounts{Input: in, Output: out},
		MessageID: "m-" + ts.Format("150405.000000000"),
		RequestID: "r-" + model,
	}
}

// Multi-day records should land in independent buckets, each priced correctly.
func TestIngest_MultiDayBuckets(t *testing.T) {
	a := newTestAgg(t)
	tz, _ := time.LoadLocation("Asia/Shanghai")

	day1 := time.Date(2026, 4, 21, 10, 0, 0, 0, tz)
	day2 := time.Date(2026, 4, 22, 11, 0, 0, 0, tz)
	day3 := time.Date(2026, 4, 23, 12, 0, 0, 0, tz)

	a.Ingest([]scanner.Record{
		mkRecord(day1, "claude-sonnet-4-6", 1_000_000, 1_000_000), // $18
		mkRecord(day2, "claude-opus-4-7", 1_000_000, 1_000_000),   // $90
		mkRecord(day3, "claude-sonnet-4-6", 500_000, 500_000),     // $9
	})

	got := a.Days()
	sort.Strings(got)
	want := []string{"2026-04-21", "2026-04-22", "2026-04-23"}
	if len(got) != len(want) {
		t.Fatalf("days = %v, want %v", got, want)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Fatalf("days[%d] = %q, want %q", i, got[i], want[i])
		}
	}

	if u := a.DailyUsage("2026-04-21"); u.TotalCostUSD != 18.0 {
		t.Errorf("day1 cost = %v, want 18", u.TotalCostUSD)
	}
	if u := a.DailyUsage("2026-04-22"); u.TotalCostUSD != 90.0 {
		t.Errorf("day2 cost = %v, want 90", u.TotalCostUSD)
	}
	if u := a.DailyUsage("2026-04-23"); u.TotalCostUSD != 9.0 {
		t.Errorf("day3 cost = %v, want 9", u.TotalCostUSD)
	}
}

func TestEvictOlderThan(t *testing.T) {
	a := newTestAgg(t)
	tz, _ := time.LoadLocation("Asia/Shanghai")
	for _, d := range []string{"2026-04-18", "2026-04-19", "2026-04-20", "2026-04-21", "2026-04-22"} {
		ts, _ := time.ParseInLocation("2006-01-02", d, tz)
		a.Ingest([]scanner.Record{mkRecord(ts.Add(time.Hour), "claude-sonnet-4-6", 1, 1)})
	}
	if got := len(a.Days()); got != 5 {
		t.Fatalf("days before evict = %d, want 5", got)
	}

	dropped := a.EvictOlderThan("2026-04-20")
	if dropped != 2 {
		t.Errorf("dropped = %d, want 2", dropped)
	}
	got := a.Days()
	sort.Strings(got)
	want := []string{"2026-04-20", "2026-04-21", "2026-04-22"}
	if len(got) != len(want) {
		t.Fatalf("days after evict = %v, want %v", got, want)
	}
	for i := range want {
		if got[i] != want[i] {
			t.Errorf("days[%d] = %q, want %q", i, got[i], want[i])
		}
	}
}

func TestEvictOlderThan_NoOpWhenAllNewer(t *testing.T) {
	a := newTestAgg(t)
	tz, _ := time.LoadLocation("Asia/Shanghai")
	ts, _ := time.ParseInLocation("2006-01-02", "2026-04-22", tz)
	a.Ingest([]scanner.Record{mkRecord(ts.Add(time.Hour), "claude-sonnet-4-6", 1, 1)})

	if dropped := a.EvictOlderThan("2026-04-22"); dropped != 0 {
		t.Errorf("dropped = %d, want 0 (cutoff equals only day)", dropped)
	}
	if got := len(a.Days()); got != 1 {
		t.Errorf("days = %d, want 1", got)
	}
}

func TestIngest_DedupAcrossSameDay(t *testing.T) {
	a := newTestAgg(t)
	tz, _ := time.LoadLocation("Asia/Shanghai")
	ts := time.Date(2026, 4, 23, 9, 0, 0, 0, tz)

	r := scanner.Record{
		Timestamp: ts,
		Model:     "claude-sonnet-4-6",
		Counts:    scanner.TokenCounts{Input: 1_000_000, Output: 1_000_000},
		MessageID: "m-1",
		RequestID: "r-1",
	}
	a.Ingest([]scanner.Record{r, r, r})

	u := a.DailyUsage("2026-04-23")
	if u.TotalCostUSD != 18.0 {
		t.Errorf("dedup failed: cost = %v, want 18", u.TotalCostUSD)
	}
}

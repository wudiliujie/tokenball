package aggregator

import (
	"sync"
	"time"

	"tokenball-server/internal/pricing"
	"tokenball-server/internal/scanner"
)

type dayBucket struct {
	seen    map[string]struct{} // dedup keys
	byModel map[string]scanner.TokenCounts
}

func newDayBucket() *dayBucket {
	return &dayBucket{
		seen:    make(map[string]struct{}),
		byModel: make(map[string]scanner.TokenCounts),
	}
}

type Aggregator struct {
	tz      *time.Location
	pricer  *pricing.Loader
	mu      sync.RWMutex
	days    map[string]*dayBucket // date (YYYY-MM-DD) → bucket
	updated time.Time
}

func New(pricer *pricing.Loader, tz *time.Location) *Aggregator {
	return &Aggregator{
		tz:     tz,
		pricer: pricer,
		days:   make(map[string]*dayBucket),
	}
}

// Reset drops all state. Called on cross-midnight when the scanner also
// resets its cursors.
func (a *Aggregator) Reset() {
	a.mu.Lock()
	a.days = make(map[string]*dayBucket)
	a.updated = time.Time{}
	a.mu.Unlock()
}

// EvictOlderThan drops day buckets strictly older than the given date
// (YYYY-MM-DD, in the aggregator's tz). Used on day rollover so we keep a
// rolling N-day history instead of nuking everything.
//
// String comparison works because YYYY-MM-DD sorts lexicographically.
func (a *Aggregator) EvictOlderThan(date string) int {
	a.mu.Lock()
	defer a.mu.Unlock()
	dropped := 0
	for d := range a.days {
		if d < date {
			delete(a.days, d)
			dropped++
		}
	}
	return dropped
}

// Days returns the sorted list of dates currently held in the aggregator.
// Mainly for diagnostics / tests.
func (a *Aggregator) Days() []string {
	a.mu.RLock()
	defer a.mu.RUnlock()
	out := make([]string, 0, len(a.days))
	for d := range a.days {
		out = append(out, d)
	}
	return out
}

// Ingest adds records into their respective day buckets, deduping by
// message+request ID.
func (a *Aggregator) Ingest(records []scanner.Record) {
	if len(records) == 0 {
		return
	}
	a.mu.Lock()
	defer a.mu.Unlock()
	for _, r := range records {
		date := r.Timestamp.In(a.tz).Format("2006-01-02")
		bucket, ok := a.days[date]
		if !ok {
			bucket = newDayBucket()
			a.days[date] = bucket
		}
		if key := r.DedupKey(); key != "" {
			if _, dup := bucket.seen[key]; dup {
				continue
			}
			bucket.seen[key] = struct{}{}
		}
		bucket.byModel[r.Model] = bucket.byModel[r.Model].Add(r.Counts)
	}
	a.updated = time.Now()
}

// DailyUsage returns the aggregated view for the given date (in configured tz).
// Returns an empty DailyUsage if the day has no records.
func (a *Aggregator) DailyUsage(date string) scanner.DailyUsage {
	a.mu.RLock()
	defer a.mu.RUnlock()

	out := scanner.DailyUsage{
		Date:      date,
		ByModel:   make(map[string]scanner.ModelUsage),
		UpdatedAt: a.updated,
	}
	bucket, ok := a.days[date]
	if !ok {
		return out
	}
	for model, counts := range bucket.byModel {
		cost, _ := a.pricer.Calc(model, pricing.Counts{
			Input:         counts.Input,
			Output:        counts.Output,
			CacheRead:     counts.CacheRead,
			CacheCreation: counts.CacheCreation,
		})
		out.ByModel[model] = scanner.ModelUsage{
			Model:   model,
			Counts:  counts,
			CostUSD: round4(cost),
		}
		out.TotalTokens += counts.Total()
		out.TotalCostUSD += cost
	}
	out.TotalCostUSD = round4(out.TotalCostUSD)
	return out
}

// Today returns the aggregated view for the current date in configured tz.
func (a *Aggregator) Today() scanner.DailyUsage {
	return a.DailyUsage(time.Now().In(a.tz).Format("2006-01-02"))
}

func round4(v float64) float64 {
	// Round to 4 decimal places (API contract).
	const n = 10000.0
	if v >= 0 {
		return float64(int64(v*n+0.5)) / n
	}
	return float64(int64(v*n-0.5)) / n
}

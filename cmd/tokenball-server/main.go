// tokenball-server: long-running process that scans JSONL on a ticker and
// exposes usage via HTTP.
package main

import (
	"context"
	"errors"
	"flag"
	"fmt"
	"log"
	"net/http"
	"os"
	"os/signal"
	"syscall"
	"time"

	"tokenball-server/internal/aggregator"
	"tokenball-server/internal/api"
	"tokenball-server/internal/config"
	"tokenball-server/internal/metrics"
	"tokenball-server/internal/pricing"
	"tokenball-server/internal/scanner"
)

func main() {
	configPath := flag.String("config", "config/config.yaml", "path to config yaml")
	healthCheck := flag.Bool("health-check", false, "probe the server at --health-url and exit (0 ok, 1 fail); used by docker HEALTHCHECK")
	healthURL := flag.String("health-url", "http://127.0.0.1:8787/health", "target URL for --health-check")
	flag.Parse()

	if *healthCheck {
		os.Exit(api.HealthCheck(*healthURL, 3*time.Second))
	}

	cfg, err := config.Load(*configPath)
	if err != nil {
		log.Fatalf("config: %v", err)
	}

	tz, err := time.LoadLocation(cfg.Timezone)
	if err != nil {
		log.Fatalf("timezone %q: %v", cfg.Timezone, err)
	}

	pricer, err := pricing.NewLoader(cfg.PricingPath, logPrintf)
	if err != nil {
		log.Fatalf("pricing: %v", err)
	}
	pricer.WatchMtime(10 * time.Second)

	agg := aggregator.New(pricer, tz)
	scn := scanner.New(cfg.DataDir, logPrintf)
	mreg := metrics.New(api.Version)
	apiSrv := api.NewServer(agg, tz, cfg.AuthToken, mreg)

	// Cold start: do a full scan up front so /api/usage/summary?date=<recent>
	// can answer from cache without re-scanning. We cap retention to
	// cold_start_days (incl. today) by evicting older buckets after ingest.
	coldStart(scn, agg, mreg, apiSrv, tz, cfg.ColdStartDays)

	ctx, cancel := signalContext()
	defer cancel()

	go runScanLoop(ctx, scn, agg, apiSrv, mreg, tz, time.Duration(cfg.ScanIntervalSec)*time.Second, cfg.ColdStartDays)

	httpSrv := &http.Server{
		Addr:              cfg.ListenAddr,
		Handler:           apiSrv.Routes(),
		ReadHeaderTimeout: 5 * time.Second,
	}

	go func() {
		<-ctx.Done()
		shutdownCtx, cancelShutdown := context.WithTimeout(context.Background(), 5*time.Second)
		defer cancelShutdown()
		_ = httpSrv.Shutdown(shutdownCtx)
	}()

	authState := "disabled"
	if cfg.AuthToken != "" {
		authState = "enabled"
	}
	logPrintf("tokenball-server v%s started; data_dir=%s listen=%s tz=%s auth=%s cold_start_days=%d",
		api.Version, cfg.DataDir, cfg.ListenAddr, cfg.Timezone, authState, cfg.ColdStartDays)

	if err := httpSrv.ListenAndServe(); err != nil && !errors.Is(err, http.ErrServerClosed) {
		log.Fatalf("http: %v", err)
	}

	logPrintf("shutting down")
	pricer.Stop()
}

// coldStart runs a single full scan and feeds everything into the aggregator,
// then trims days older than cutoff. The scanner has empty cursors at startup
// so this is naturally a full read of every JSONL file.
func coldStart(scn *scanner.Scanner, agg *aggregator.Aggregator, mreg *metrics.Registry, apiSrv *api.Server, tz *time.Location, days int) {
	start := time.Now()
	recs, stats, err := scn.Scan()
	if err != nil {
		logPrintf("cold start scan error: %v", err)
		mreg.IncScanError()
		return
	}
	agg.Ingest(recs)
	if days > 0 {
		cutoff := time.Now().In(tz).AddDate(0, 0, -(days - 1)).Format("2006-01-02")
		dropped := agg.EvictOlderThan(cutoff)
		if dropped > 0 {
			logPrintf("cold start evicted %d days older than %s", dropped, cutoff)
		}
	}
	mreg.SetScanStats(stats.Duration, stats.FileCount, stats.RecordCnt, stats.ErrorCount, stats.ScanAt)
	apiSrv.RecordScan(stats.ScanAt, stats.ErrorCount)
	today := agg.Today()
	mreg.SetTodayUsage(today.TotalCostUSD, today.TotalTokens)
	logPrintf("cold start scanned %d days, %d records, %d files, took %s; today=$%.4f",
		len(agg.Days()), stats.RecordCnt, stats.FileCount, time.Since(start), today.TotalCostUSD)
}

// runScanLoop drives the scanner on a ticker and feeds the aggregator.
// On cross-midnight (by configured tz), resets cursors + evicts buckets
// older than the rolling N-day window, then does a full rescan so records
// straddling 00:00 are not missed.
func runScanLoop(ctx context.Context, scn *scanner.Scanner, agg *aggregator.Aggregator, apiSrv *api.Server, mreg *metrics.Registry, tz *time.Location, interval time.Duration, coldDays int) {
	doScan := func(label string) {
		recs, stats, err := scn.Scan()
		if err != nil {
			logPrintf("scan error: %v", err)
			apiSrv.RecordScan(time.Now(), 1)
			mreg.IncScanError()
			return
		}
		agg.Ingest(recs)
		mreg.SetScanStats(stats.Duration, stats.FileCount, stats.RecordCnt, stats.ErrorCount, stats.ScanAt)
		apiSrv.RecordScan(stats.ScanAt, stats.ErrorCount)
		today := agg.Today()
		mreg.SetTodayUsage(today.TotalCostUSD, today.TotalTokens)
		logPrintf("%s: %d files, %d new records, %d errors in %s; today total=$%.4f",
			label, stats.FileCount, stats.RecordCnt, stats.ErrorCount, stats.Duration, today.TotalCostUSD)
	}

	ticker := time.NewTicker(interval)
	defer ticker.Stop()

	currentDay := today(tz)

	for {
		select {
		case <-ctx.Done():
			return
		case <-ticker.C:
			if d := today(tz); d != currentDay {
				logPrintf("day rolled over: %s -> %s; full rescan", currentDay, d)
				scn.ResetCursors()
				if coldDays > 0 {
					// Keep last (coldDays-1) historical days plus today.
					cutoff := time.Now().In(tz).AddDate(0, 0, -(coldDays - 1)).Format("2006-01-02")
					if dropped := agg.EvictOlderThan(cutoff); dropped > 0 {
						logPrintf("rollover evicted %d days older than %s", dropped, cutoff)
					}
				} else {
					agg.Reset()
				}
				currentDay = d
				doScan("rollover")
				continue
			}
			doScan("tick")
		}
	}
}

func today(tz *time.Location) string {
	return time.Now().In(tz).Format("2006-01-02")
}

func signalContext() (context.Context, context.CancelFunc) {
	ctx, cancel := context.WithCancel(context.Background())
	ch := make(chan os.Signal, 1)
	signal.Notify(ch, syscall.SIGINT, syscall.SIGTERM)
	go func() {
		<-ch
		cancel()
	}()
	return ctx, cancel
}

func logPrintf(format string, args ...any) {
	fmt.Fprintf(os.Stderr, "[tokenball] "+format+"\n", args...)
}

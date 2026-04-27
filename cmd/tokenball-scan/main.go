// tokenball-scan: one-shot CLI for Phase A validation.
// Runs a single scan against the data dir and prints today's aggregated usage
// in a human-readable form. Compare against `ccusage today` to verify.
package main

import (
	"encoding/json"
	"flag"
	"fmt"
	"log"
	"os"
	"sort"
	"time"

	"tokenball-server/internal/aggregator"
	"tokenball-server/internal/config"
	"tokenball-server/internal/pricing"
	"tokenball-server/internal/scanner"
)

func main() {
	configPath := flag.String("config", "config/config.yaml", "path to config yaml")
	jsonOut := flag.Bool("json", false, "emit JSON instead of table")
	date := flag.String("date", "", "date to report (YYYY-MM-DD); empty = today")
	flag.Parse()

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

	agg := aggregator.New(pricer, tz)
	scn := scanner.New(cfg.DataDir, logPrintf)

	recs, stats, err := scn.Scan()
	if err != nil {
		log.Fatalf("scan: %v", err)
	}
	agg.Ingest(recs)

	target := *date
	if target == "" {
		target = time.Now().In(tz).Format("2006-01-02")
	}
	usage := agg.DailyUsage(target)

	fmt.Fprintf(os.Stderr, "scanned %d files, %d records, %d errors in %s\n",
		stats.FileCount, stats.RecordCnt, stats.ErrorCount, stats.Duration)

	if *jsonOut {
		enc := json.NewEncoder(os.Stdout)
		enc.SetIndent("", "  ")
		if err := enc.Encode(usage); err != nil {
			log.Fatal(err)
		}
		return
	}

	printTable(usage)
}

func printTable(u scanner.DailyUsage) {
	fmt.Printf("Date:          %s\n", u.Date)
	fmt.Printf("Total tokens:  %d\n", u.TotalTokens)
	fmt.Printf("Total cost:    $%.4f\n", u.TotalCostUSD)
	fmt.Println()

	if len(u.ByModel) == 0 {
		fmt.Println("(no records)")
		return
	}

	models := make([]string, 0, len(u.ByModel))
	for m := range u.ByModel {
		models = append(models, m)
	}
	sort.Strings(models)

	fmt.Printf("%-26s %12s %12s %14s %14s %12s\n",
		"model", "input", "output", "cache_create", "cache_read", "cost_usd")
	fmt.Println("----------------------------------------------------------------------------------------------")
	for _, m := range models {
		mu := u.ByModel[m]
		fmt.Printf("%-26s %12d %12d %14d %14d $%10.4f\n",
			m, mu.Counts.Input, mu.Counts.Output,
			mu.Counts.CacheCreation, mu.Counts.CacheRead, mu.CostUSD)
	}
}

func logPrintf(format string, args ...any) {
	fmt.Fprintf(os.Stderr, "[tokenball] "+format+"\n", args...)
}

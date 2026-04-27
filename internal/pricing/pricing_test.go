package pricing

import (
	"math"
	"os"
	"path/filepath"
	"testing"
)

func writeTable(t *testing.T, body string) string {
	t.Helper()
	dir := t.TempDir()
	p := filepath.Join(dir, "pricing.yaml")
	if err := os.WriteFile(p, []byte(body), 0o644); err != nil {
		t.Fatal(err)
	}
	return p
}

const sampleYAML = `
default_model: claude-sonnet-4-6
models:
  claude-opus-4-7:
    input_per_mtok:  15.00
    output_per_mtok: 75.00
  claude-sonnet-4-6:
    input_per_mtok:  3.00
    output_per_mtok: 15.00
  claude-haiku-4-5:
    input_per_mtok:  0.80
    output_per_mtok: 4.00
`

func approxEq(a, b float64) bool {
	return math.Abs(a-b) < 1e-9
}

func TestCalc_Opus_Basic(t *testing.T) {
	l, err := NewLoader(writeTable(t, sampleYAML), nil)
	if err != nil {
		t.Fatal(err)
	}
	// 1M input + 1M output = 15 + 75 = 90
	cost, resolved := l.Calc("claude-opus-4-7", Counts{Input: 1_000_000, Output: 1_000_000})
	if resolved != "claude-opus-4-7" {
		t.Errorf("resolved = %q", resolved)
	}
	if !approxEq(cost, 90.0) {
		t.Errorf("cost = %v, want 90.0", cost)
	}
}

func TestCalc_CacheCoefficients(t *testing.T) {
	l, _ := NewLoader(writeTable(t, sampleYAML), nil)
	// Opus: input_per_mtok = 15
	// cache_creation 1M: 15 * 1.25 = 18.75
	// cache_read     1M: 15 * 0.1  = 1.50
	cost, _ := l.Calc("claude-opus-4-7", Counts{
		CacheCreation: 1_000_000,
		CacheRead:     1_000_000,
	})
	want := 18.75 + 1.50
	if !approxEq(cost, want) {
		t.Errorf("cost = %v, want %v", cost, want)
	}
}

func TestCalc_UnknownModelFallback(t *testing.T) {
	l, _ := NewLoader(writeTable(t, sampleYAML), nil)
	// Unknown model falls back to default (sonnet-4-6, input=3, output=15)
	// 1M input + 1M output = 3 + 15 = 18
	cost, resolved := l.Calc("claude-gpt-7", Counts{Input: 1_000_000, Output: 1_000_000})
	if resolved != "claude-sonnet-4-6" {
		t.Errorf("resolved = %q, want claude-sonnet-4-6", resolved)
	}
	if !approxEq(cost, 18.0) {
		t.Errorf("cost = %v, want 18.0", cost)
	}
}

func TestCalc_ZeroCounts(t *testing.T) {
	l, _ := NewLoader(writeTable(t, sampleYAML), nil)
	cost, _ := l.Calc("claude-haiku-4-5", Counts{})
	if cost != 0 {
		t.Errorf("cost = %v, want 0", cost)
	}
}

func TestCalc_HaikuMix(t *testing.T) {
	l, _ := NewLoader(writeTable(t, sampleYAML), nil)
	// Haiku: input 0.80 / output 4.00
	// 500K input + 200K output + 100K cache_read + 50K cache_creation
	// = 0.5 * 0.8 + 0.2 * 4.0 + 0.1 * 0.8 * 0.1 + 0.05 * 0.8 * 1.25
	// = 0.4 + 0.8 + 0.008 + 0.05 = 1.258
	cost, _ := l.Calc("claude-haiku-4-5", Counts{
		Input:         500_000,
		Output:        200_000,
		CacheRead:     100_000,
		CacheCreation: 50_000,
	})
	if !approxEq(cost, 1.258) {
		t.Errorf("cost = %v, want 1.258", cost)
	}
}

func TestCalc_DateSuffixStripping(t *testing.T) {
	l, _ := NewLoader(writeTable(t, sampleYAML), nil)
	// "claude-haiku-4-5-20251001" should resolve to "claude-haiku-4-5",
	// NOT fall back to the default model.
	cost, resolved := l.Calc("claude-haiku-4-5-20251001", Counts{Input: 1_000_000, Output: 1_000_000})
	if resolved != "claude-haiku-4-5" {
		t.Errorf("resolved = %q, want claude-haiku-4-5", resolved)
	}
	// Haiku prices in sample: 0.80/4.00 → 1M in + 1M out = 4.80
	if !approxEq(cost, 4.80) {
		t.Errorf("cost = %v, want 4.80", cost)
	}
}

func TestLoad_MissingDefaultInModels(t *testing.T) {
	_, err := NewLoader(writeTable(t, `
default_model: claude-xyz
models:
  claude-opus-4-7:
    input_per_mtok:  15.00
    output_per_mtok: 75.00
`), nil)
	if err == nil {
		t.Fatal("expected error for missing default in models")
	}
}

func TestLoad_NoDefaultModel(t *testing.T) {
	_, err := NewLoader(writeTable(t, `
models:
  claude-opus-4-7:
    input_per_mtok:  15.00
    output_per_mtok: 75.00
`), nil)
	if err == nil {
		t.Fatal("expected error for missing default_model")
	}
}

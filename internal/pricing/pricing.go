package pricing

import (
	"fmt"
	"os"
	"regexp"
	"sync"
	"time"

	"gopkg.in/yaml.v3"
)

// dateSuffix matches a trailing -YYYYMMDD token attached by Anthropic to model
// names (e.g. "claude-haiku-4-5-20251001"). ccusage/LiteLLM ships both the
// bare and suffixed entries; we normalize on lookup to avoid shipping every
// dated variant in our YAML.
var dateSuffix = regexp.MustCompile(`-\d{8}$`)

const (
	CacheReadCoef     = 0.1
	CacheCreationCoef = 1.25
	perMTok           = 1_000_000.0
)

type ModelPrice struct {
	InputPerMTok  float64 `yaml:"input_per_mtok"`
	OutputPerMTok float64 `yaml:"output_per_mtok"`
}

type Table struct {
	DefaultModel string                `yaml:"default_model"`
	Models       map[string]ModelPrice `yaml:"models"`
}

type Counts struct {
	Input         uint64
	Output        uint64
	CacheRead     uint64
	CacheCreation uint64
}

type Loader struct {
	path   string
	mu     sync.RWMutex
	table  *Table
	mtime  time.Time
	stopCh chan struct{}
	logger func(string, ...any)
}

func NewLoader(path string, logger func(string, ...any)) (*Loader, error) {
	l := &Loader{path: path, stopCh: make(chan struct{}), logger: logger}
	if err := l.load(); err != nil {
		return nil, err
	}
	return l, nil
}

func (l *Loader) load() error {
	st, err := os.Stat(l.path)
	if err != nil {
		return fmt.Errorf("stat pricing: %w", err)
	}
	data, err := os.ReadFile(l.path)
	if err != nil {
		return fmt.Errorf("read pricing: %w", err)
	}
	var t Table
	if err := yaml.Unmarshal(data, &t); err != nil {
		return fmt.Errorf("parse pricing: %w", err)
	}
	if t.DefaultModel == "" {
		return fmt.Errorf("pricing: default_model required")
	}
	if _, ok := t.Models[t.DefaultModel]; !ok {
		return fmt.Errorf("pricing: default_model %q missing in models", t.DefaultModel)
	}
	l.mu.Lock()
	l.table = &t
	l.mtime = st.ModTime()
	l.mu.Unlock()
	return nil
}

func (l *Loader) WatchMtime(interval time.Duration) {
	go func() {
		tk := time.NewTicker(interval)
		defer tk.Stop()
		for {
			select {
			case <-l.stopCh:
				return
			case <-tk.C:
				st, err := os.Stat(l.path)
				if err != nil {
					l.log("pricing stat failed: %v", err)
					continue
				}
				l.mu.RLock()
				prev := l.mtime
				l.mu.RUnlock()
				if !st.ModTime().Equal(prev) {
					if err := l.load(); err != nil {
						l.log("pricing reload failed: %v", err)
					} else {
						l.log("pricing reloaded from %s", l.path)
					}
				}
			}
		}
	}()
}

func (l *Loader) Stop() { close(l.stopCh) }

func (l *Loader) log(f string, a ...any) {
	if l.logger != nil {
		l.logger(f, a...)
	}
}

func (l *Loader) Table() *Table {
	l.mu.RLock()
	defer l.mu.RUnlock()
	return l.table
}

// Calc returns cost in USD and the resolved model name (falls back to default).
func (l *Loader) Calc(model string, c Counts) (float64, string) {
	l.mu.RLock()
	t := l.table
	l.mu.RUnlock()
	p, resolved, ok := lookup(t, model)
	if !ok {
		p = t.Models[t.DefaultModel]
		resolved = t.DefaultModel
	}
	cost := float64(c.Input)/perMTok*p.InputPerMTok +
		float64(c.Output)/perMTok*p.OutputPerMTok +
		float64(c.CacheCreation)/perMTok*p.InputPerMTok*CacheCreationCoef +
		float64(c.CacheRead)/perMTok*p.InputPerMTok*CacheReadCoef
	return cost, resolved
}

// lookup resolves a model name against the table, trying the exact name first
// and then falling back to the date-stripped form.
func lookup(t *Table, model string) (ModelPrice, string, bool) {
	if p, ok := t.Models[model]; ok {
		return p, model, true
	}
	if stripped := dateSuffix.ReplaceAllString(model, ""); stripped != model {
		if p, ok := t.Models[stripped]; ok {
			return p, stripped, true
		}
	}
	return ModelPrice{}, "", false
}

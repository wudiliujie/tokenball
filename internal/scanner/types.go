package scanner

import "time"

type TokenCounts struct {
	Input         uint64 `json:"input_tokens"`
	Output        uint64 `json:"output_tokens"`
	CacheRead     uint64 `json:"cache_read_input_tokens"`
	CacheCreation uint64 `json:"cache_creation_input_tokens"`
}

func (c TokenCounts) Add(o TokenCounts) TokenCounts {
	return TokenCounts{
		Input:         c.Input + o.Input,
		Output:        c.Output + o.Output,
		CacheRead:     c.CacheRead + o.CacheRead,
		CacheCreation: c.CacheCreation + o.CacheCreation,
	}
}

func (c TokenCounts) Total() uint64 {
	return c.Input + c.Output + c.CacheRead + c.CacheCreation
}

type ModelUsage struct {
	Model   string      `json:"model"`
	Counts  TokenCounts `json:"counts"`
	CostUSD float64     `json:"cost_usd"`
}

type DailyUsage struct {
	Date         string                `json:"date"`
	TotalTokens  uint64                `json:"total_tokens"`
	TotalCostUSD float64               `json:"total_cost_usd"`
	ByModel      map[string]ModelUsage `json:"by_model"`
	UpdatedAt    time.Time             `json:"updated_at"`
}

type Record struct {
	Timestamp time.Time
	Model     string
	Counts    TokenCounts
	MessageID string
	RequestID string
}

func (r Record) DedupKey() string {
	if r.MessageID == "" && r.RequestID == "" {
		return ""
	}
	return r.MessageID + ":" + r.RequestID
}

type FileCursor struct {
	Path   string `json:"path"`
	Offset int64  `json:"offset"`
	Inode  uint64 `json:"inode"`
}
